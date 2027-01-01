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

#include <string.h>
#include "types.h"
#include "drivers/mmc/sdmmc.h"
#include "drivers/sha.h"
#include "arm9/drivers/cfg9.h"
#include "arm9/crypto.h"
#include "arm9/ctrnand.h"
#include "gen3_firmware.h"


#define SECTOR_SIZE      (512u)
#define NCSD_PARTITIONS  (8u)
#define PARTITION_CTR    (1u)

// The keys are already there: boot9 and the program that has started us (it also needs the second one) set them.
#define SLOT_OLD3DS      (0x04u)
#define SLOT_NEW3DS      (0x05u)


static u8 g_slot;
alignas(4) static u8 g_ctr[32]; // The first half of the hash.



static u32 get32(const u8 *const p)
{
	return p[0] | (u32)p[1]<<8 | (u32)p[2]<<16 | (u32)p[3]<<24;
}

static bool readDecrypted(const u32 sector, u32 count, void *const buf)
{
	if(count > 0xFFFF || SDMMC_readSectors(SDMMC_DEV_eMMC, sector, buf, count) != SDMMC_ERR_NONE) return false;
	aesCtr(g_slot, g_ctr, sector * (SECTOR_SIZE / AES_BLOCK_SIZE), buf, count * SECTOR_SIZE);
	return true;
}

static void makeCounter(void)
{
	// libn3ds has removed the checksum and changed the order. The hash is over what the controller returns.
	u32 cid[4];
	SDMMC_getCid(SDMMC_DEV_eMMC, cid);
	alignas(4) const u32 raw[4] = {cid[3]>>8 | cid[2]<<24, cid[2]>>8 | cid[1]<<24, cid[1]>>8 | cid[0]<<24, cid[0]>>8};
	sha(raw, sizeof(raw), (u32*)g_ctr, SHA_IN_BIG | SHA_256_MODE, SHA_OUT_BIG);
}

u32 ctrNandMount(FatVolume *const v)
{
	if(SDMMC_init(SDMMC_DEV_eMMC) != SDMMC_ERR_NONE) return GEN3_FW_ERR_EMMC;
	makeCounter();
	g_slot = (getCfg9Regs()->socinfo & SOCINFO_LGR1 ? SLOT_NEW3DS : SLOT_OLD3DS);

	u8 *const buf = v->dir; // Not used yet.
	if(SDMMC_readSectors(SDMMC_DEV_eMMC, 0, buf, 1) != SDMMC_ERR_NONE) return GEN3_FW_ERR_EMMC;
	if(memcmp(buf + 0x100, "NCSD", 4) != 0) return GEN3_FW_ERR_NCSD;

	// The first one is for DSi mode.
	u32 i = 1;
	while(i < NCSD_PARTITIONS && buf[0x110 + i] != PARTITION_CTR) i++;
	if(i == NCSD_PARTITIONS) return GEN3_FW_ERR_NCSD;
	const u32 start = get32(&buf[0x120 + i * 8]), sectors = get32(&buf[0x124 + i * 8]);
	if(start == 0 || start + sectors < start || start + sectors > SDMMC_getSectors(SDMMC_DEV_eMMC)) return GEN3_FW_ERR_NCSD;

	if(!readDecrypted(start, 1, buf)) return GEN3_FW_ERR_EMMC;
	if(buf[0x1FE] != 0x55 || buf[0x1FF] != 0xAA) return GEN3_FW_ERR_MBR;
	const u32 fatStart = get32(buf + 0x1C6), fatSectors = get32(buf + 0x1CA);
	if(fatStart >= sectors || fatSectors > sectors - fatStart) return GEN3_FW_ERR_MBR;

	return (fatMount(v, readDecrypted, start + fatStart, fatSectors) ? GEN3_FW_OK : GEN3_FW_ERR_FAT);
}

void ctrNandUnmount(void)
{
	SDMMC_deinit(SDMMC_DEV_eMMC);
	memset(g_ctr, 0, sizeof(g_ctr));
}
