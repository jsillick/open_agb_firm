/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 Jake Sillick
 *
 *   Based on arm9/source/wifi_firmware.c and crypto.c of Luma3DS, changed in 2026
 *   Copyright (C) 2016-2021 Aurora Wright, TuxSH
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 *   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
 *       * Requiring preservation of specified reasonable legal notices or
 *         author attributions in that material or in the Appropriate Legal
 *         Notices displayed by works containing it.
 *       * Prohibiting misrepresentation of the origin of that material,
 *         or requiring that modified versions of such material be marked in
 *         reasonable ways as different from the original version.
 */

#include <string.h>
#include "types.h"
#include "drivers/sha.h"
#include "drivers/cache.h"
#include "arm9/crypto.h"
#include "arm9/ctrnand.h"
#include "arm9/wifi_firmware.h"
#include "gen3_firmware.h"


#define CONTENT_PATH     "title/00040130/00002d02/content"
#define MAX_FILE_SIZE    (0x200000u)
#define MAX_CODE_SIZE    (0x400000u) // Gets decompressed in place.
#define MEDIA_UNIT       (0x200u)
#define SLOT_NCCH        (0x2Cu)

// Where the parts of the firmware belong in the memory of the chip.
#define MAIN_ADDR        (0x524C00u)
#define DATA_ADDR        (0x53FE18u)
#define STUB_ADDR        (0x527000u)

// Offsets in the NCCH. https://www.3dbrew.org/wiki/NCCH
#define NCCH_MAGIC            (0x100u)
#define NCCH_PARTITION_ID     (0x108u)
#define NCCH_EXHEADER_HASH    (0x160u)
#define NCCH_EXHEADER_SIZE    (0x180u)
#define NCCH_FLAGS            (0x188u)
#define NCCH_EXEFS_OFFSET     (0x1A0u)
#define NCCH_EXEFS_SIZE       (0x1A4u)
#define NCCH_EXHEADER         (0x200u)
#define NCCH_EXHEADER_END     (0xA00u)
#define EXHEADER_HASHED_SIZE  (0x400u)
#define EXHEADER_FLAG         (0x0Du)
#define EXHEADER_TEXT_ADDR    (0x10u)
#define EXEFS_HEADER_SIZE     (0x200u)
#define EXEFS_FIRST_HASH      (0x1E0u) // They are in reverse order.

// What source/wifi/ar6k_boot.c in pokemon-gen3-3ds-link expects.
typedef struct
{
	char magic[4]; // "A6FW"
	struct
	{
		u32 addr, size;
	} parts[4];    // Main firmware (compressed), data, boot stub and arguments for the stub.
	u8 data[];     // In the same order.
} WifiFirmware;



static u32 get32(const u8 *const p)
{
	return *(const u32*)p; // All of them are aligned.
}

// Not an .app: The list of contents and the folder "cmd".
static bool isApp(const char *const name, const void *const arg)
{
	(void)arg;
	return strlen(name) == 12 && memcmp(name + 8, ".app", 4) == 0;
}

static bool checkHash(const void *const data, const u32 size, const u8 *const expected)
{
	u32 hash[8];
	sha(data, size, hash, SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);
	return memcmp(hash, expected, sizeof(hash)) == 0;
}

// type: 1: extended header, 2: ExeFS.
static void decryptSection(const u8 *const ncch, const u8 type, void *const data, const u32 size)
{
	u8 ctr[AES_BLOCK_SIZE] = {0};
	for(u32 i = 0; i < 8; i++) ctr[7 - i] = ncch[NCCH_PARTITION_ID + i];
	ctr[8] = type;

	aesSetKeyY(SLOT_NCCH, ncch); // The start of the signature.
	aesCtr(SLOT_NCCH, ctr, 0, data, size);
}

// Goes from the end to the start. Returns the new size or 0.
static u32 decompress(u8 *const code, const u32 size, const u32 maxSize)
{
	const u32 info = get32(code + size - 8), newSize = size + get32(code + size - 4);
	const u32 footer = info>>24, compressed = info & 0xFFFFFFu;
	if(newSize < size || newSize > maxSize || footer < 8 || footer > compressed || compressed > size) return 0;

	const u32 stop = size - compressed;
	u32 in = size - footer, out = newSize;
	while(in > stop)
	{
		u32 flags = code[--in];
		for(u32 i = 0; i < 8 && in > stop; i++, flags <<= 1)
		{
			if((flags & 0x80) == 0)
			{
				if(out < in) return 0;
				code[--out] = code[--in];
				continue;
			}

			if(in - stop < 2) return 0;
			in -= 2;
			const u32 val = (u32)code[in + 1]<<8 | code[in];
			const u32 distance = (val & 0xFFF) + 3;
			u32 length = (val>>12) + 3;
			if(out < in + length || distance > newSize - out) return 0; // Would overwrite what we still need.
			for(; length != 0; length--)
			{
				out--;
				code[out] = code[out + distance];
			}
		}
	}

	return (out == stop ? newSize : 0);
}

// Returns the decrypted and decompressed code of the module or NULL.
static const u8* loadCode(u8 *const ncch, u32 *const codeSize, u32 *const baseAddr, u32 *const error)
{
	static FatVolume volume;
	FatEntry dir, file;
	if((*error = ctrNandMount(&volume)) != GEN3_FW_OK) return NULL;
	*error = GEN3_FW_ERR_NO_FILE;
	if(!fatOpen(&volume, CONTENT_PATH, &dir) || !fatFind(&volume, &dir, isApp, NULL, &file)) return NULL;
	*error = GEN3_FW_ERR_READ;
	const u32 fileSize = fatRead(&volume, &file, ncch, MAX_FILE_SIZE);
	if(fileSize == 0) return NULL;

	// Only the original encryption, without newer keys, fixed keys and seeds.
	*error = GEN3_FW_ERR_NCCH;
	if(fileSize < NCCH_EXHEADER_END || memcmp(ncch + NCCH_MAGIC, "NCCH", 4) != 0) return NULL;
	const u8 *const flags = ncch + NCCH_FLAGS;
	const bool encrypted = (flags[7] & 4) == 0;
	if(encrypted && (flags[3] != 0 || (flags[7] & 0x21) != 0)) return NULL;
	if(flags[6] != 0 || get32(ncch + NCCH_EXHEADER_SIZE) != EXHEADER_HASHED_SIZE) return NULL;

	*error = GEN3_FW_ERR_EXHEADER;
	u8 *const exHeader = ncch + NCCH_EXHEADER;
	if(encrypted) decryptSection(ncch, 1, exHeader, NCCH_EXHEADER_END - NCCH_EXHEADER);
	if(!checkHash(exHeader, EXHEADER_HASHED_SIZE, ncch + NCCH_EXHEADER_HASH)) return NULL;

	*error = GEN3_FW_ERR_EXEFS;
	const u32 exeFsUnits = get32(ncch + NCCH_EXEFS_SIZE), exeFsOffset = get32(ncch + NCCH_EXEFS_OFFSET);
	if(exeFsOffset < NCCH_EXHEADER_END / MEDIA_UNIT || exeFsOffset > fileSize / MEDIA_UNIT ||
	   exeFsUnits < 2 || exeFsUnits > fileSize / MEDIA_UNIT - exeFsOffset) return NULL;
	u8 *const exeFs = ncch + exeFsOffset * MEDIA_UNIT;
	const u32 exeFsSize = exeFsUnits * MEDIA_UNIT;
	if(encrypted) decryptSection(ncch, 2, exeFs, exeFsSize);

	// Name, offset and size of the first file.
	const u32 size = get32(exeFs + 12);
	if(memcmp(exeFs, ".code\0\0\0", 8) != 0 || get32(exeFs + 8) != 0 || size < 8 || (size & 3) != 0 ||
	   size > exeFsSize - EXEFS_HEADER_SIZE) return NULL;

	*error = GEN3_FW_ERR_CODE;
	u8 *const code = exeFs + EXEFS_HEADER_SIZE;
	if(!checkHash(code, size, exeFs + EXEFS_FIRST_HASH)) return NULL;
	*codeSize = ((exHeader[EXHEADER_FLAG] & 1) != 0 ? decompress(code, size, MAX_CODE_SIZE) : size);
	if(*codeSize == 0) return NULL;

	*baseAddr = get32(exHeader + EXHEADER_TEXT_ADDR);
	*error = GEN3_FW_OK;
	return code;
}

u32 readWifiFirmware(void *const out, const u32 maxSize, u8 *const work, u32 *const error)
{
	static_assert(MAX_FILE_SIZE + MAX_CODE_SIZE <= WIFI_WORK_SIZE);

	u32 codeSize, baseAddr;
	const u8 *const code = loadCode(work, &codeSize, &baseAddr, error);
	ctrNandUnmount();
	if(code == NULL) return 0;
	*error = GEN3_FW_ERR_UNKNOWN;
	if(maxSize < sizeof(WifiFirmware)) return 0;

	// The upload function has all addresses in one literal pool: Main address, unused, {end, start} of 3 variants of the
	// main firmware, {end, start} of data, data address, {end, start} of stub, stub address, {end, start} of arguments.
	const u32 *pool = NULL;
	for(u32 i = 0; i + 64 <= codeSize && pool == NULL; i += 4)
	{
		const u32 *const words = (const u32*)(code + i);
		if(words[0] == MAIN_ADDR && words[10] == DATA_ADDR && words[13] == STUB_ADDR) pool = words;
	}
	if(pool == NULL) return 0;

	static const struct
	{
		u32 addr, index;
	} parts[4] = {{MAIN_ADDR, 2}, {DATA_ADDR, 8}, {STUB_ADDR, 11}, {MAIN_ADDR, 14}};
	WifiFirmware *const firmware = out;
	u32 pos = 0;
	memcpy(firmware->magic, "A6FW", 4);
	for(u32 i = 0; i < 4; i++)
	{
		const u32 end = pool[parts[i].index] - baseAddr, start = pool[parts[i].index + 1] - baseAddr;
		if(start >= end || end > codeSize || end - start > maxSize - sizeof(WifiFirmware) - pos) return 0;

		firmware->parts[i].addr = parts[i].addr;
		firmware->parts[i].size = end - start;
		memcpy(firmware->data + pos, code + start, end - start);
		pos += end - start;
	}

	*error = GEN3_FW_OK;
	return sizeof(WifiFirmware) + pos;
}

void handleFirmwareRequest(void)
{
	Gen3Request *const req = (Gen3Request*)GEN3_REQUEST_ADDR;
	invalidateDCacheRange(req, sizeof(*req));
	if(req->magic != GEN3_REQUEST_MAGIC || req->notMagic != ~GEN3_REQUEST_MAGIC || req->state != GEN3_REQ_WAITING) return;

	req->state = GEN3_REQ_BUSY;
	flushDCacheRange(req, sizeof(*req));

	u32 error;
	const u32 size = readWifiFirmware((void*)GEN3_FIRMWARE_ADDR, GEN3_FIRMWARE_SIZE, (u8*)GEN3_WORK_ADDR, &error);
	flushDCacheRange((void*)GEN3_FIRMWARE_ADDR, GEN3_FIRMWARE_SIZE);

	// FCRAM belongs to the GBA soon. We don't use it anymore from here on.
	req->size  = size;
	req->error = error;
	req->state = GEN3_REQ_DONE;
	flushDCacheRange(req, sizeof(*req));
}
