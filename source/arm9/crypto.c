/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 Jake Sillick
 *
 *   Based on arm9/source/crypto.c of Luma3DS, changed in 2026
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

/*
 *   Crypto libs from http://github.com/b1l1s/ctr
 */

#include <string.h>
#include "types.h"
#include "mem_map.h"
#include "arm9/crypto.h"


#define REG_AESCNT        (*(vu32*)(IO_AHB_BASE + 0x9000u))
#define REG_AESBLKCNT     (*(vu32*)(IO_AHB_BASE + 0x9004u))
#define REG_AESWRFIFO     (*(vu32*)(IO_AHB_BASE + 0x9008u))
#define REG_AESRDFIFO     (*(vu32*)(IO_AHB_BASE + 0x900Cu))
#define REG_AESKEYSEL     (*(vu8* )(IO_AHB_BASE + 0x9010u))
#define REG_AESKEYCNT     (*(vu8* )(IO_AHB_BASE + 0x9011u))
#define REGS_AESCTR       ((vu32*)(IO_AHB_BASE + 0x9020u))
#define REG_AESKEYYFIFO   (*(vu32*)(IO_AHB_BASE + 0x9108u))

#define AES_CNT_FLUSH_WRITE    (1u<<10)
#define AES_CNT_FLUSH_READ     (1u<<11)
#define AES_CNT_OUTPUT_ENDIAN  (1u<<22)
#define AES_CNT_INPUT_ENDIAN   (1u<<23)
#define AES_CNT_OUTPUT_ORDER   (1u<<24)
#define AES_CNT_INPUT_ORDER    (1u<<25)
#define AES_CNT_UPDATE_KEY     (1u<<26)
#define AES_CNT_MODE_CTR       (2u<<27)
#define AES_CNT_START          (1u<<31)
#define AES_KEYCNT_WRITE       (1u<<7)



static void addCounter(u32 ctr[4], u32 val)
{
	// The first byte is the most significant one.
	for(u32 i = 4; i-- > 0 && val != 0;)
	{
		const u32 old = __builtin_bswap32(ctr[i]);
		const u32 sum = old + val;
		ctr[i] = __builtin_bswap32(sum);
		val = (sum < old ? 1 : 0);
	}
}

static void aesBlocks(u32 *data, const u32 blocks)
{
	REG_AESBLKCNT = blocks<<16;
	REG_AESCNT |= AES_CNT_START;

	const u32 *in = data;
	u32 toWrite = blocks, toRead = blocks;
	while(toRead != 0)
	{
		if(toWrite != 0 && (REG_AESCNT & 0x1Fu) <= 12) // Room for a block.
		{
			for(u32 i = 0; i < 4; i++) REG_AESWRFIFO = *in++;
			toWrite--;
		}
		if((REG_AESCNT>>5 & 0x1Fu) >= 4)
		{
			for(u32 i = 0; i < 4; i++) *data++ = REG_AESRDFIFO;
			toRead--;
		}
	}
}

void aesCtr(const u8 slot, const u8 ctr[AES_BLOCK_SIZE], const u32 block, void *const data, const u32 size)
{
	u32 curCtr[4];
	memcpy(curCtr, ctr, sizeof(curCtr));
	addCounter(curCtr, block);

	REG_AESKEYSEL = slot;
	REG_AESCNT |= AES_CNT_UPDATE_KEY;
	REG_AESCNT = AES_CNT_MODE_CTR | AES_CNT_INPUT_ORDER | AES_CNT_OUTPUT_ORDER | AES_CNT_INPUT_ENDIAN |
	             AES_CNT_OUTPUT_ENDIAN | AES_CNT_FLUSH_READ | AES_CNT_FLUSH_WRITE;

	u32 *pos = data;
	u32 left = size / AES_BLOCK_SIZE;
	while(left != 0)
	{
		// The order of the words of the counter is always reversed.
		for(u32 i = 0; i < 4; i++) REGS_AESCTR[i] = curCtr[3 - i];

		const u32 blocks = (left > 0xFFFF ? 0xFFFF : left);
		aesBlocks(pos, blocks);
		addCounter(curCtr, blocks);
		pos  += blocks * (AES_BLOCK_SIZE / 4);
		left -= blocks;
	}
}

void aesSetKeyY(const u8 slot, const u8 key[AES_BLOCK_SIZE])
{
	u32 key32[4];
	memcpy(key32, key, sizeof(key32));

	REG_AESCNT |= AES_CNT_INPUT_ENDIAN | AES_CNT_INPUT_ORDER;
	REG_AESKEYCNT = (REG_AESKEYCNT & 0xC0u) | slot | AES_KEYCNT_WRITE;
	for(u32 i = 0; i < 4; i++) REG_AESKEYYFIFO = key32[i];
}
