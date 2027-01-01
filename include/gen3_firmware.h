#pragma once

/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 Jake Sillick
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
 */

#include "types.h"


// The firmware of the Wi-Fi chip for games with Wi-Fi support (see arm11/gen3_wifi.h). The ARM11 asks for it and the
// ARM9 reads it from the eMMC. libn3ds has a fixed list of IPC commands, so this uses its own memory: The ARM9 looks at
// the request each time something wakes it up. Everything is in the part of DSP RAM that nothing else uses.

// Map of DSP RAM while a game uses Wi-Fi. Color correction uses the first 128 KiB otherwise.
#define GEN3_PROGRAM_ADDR    (0x1FF00000u) // See gba_wifi_oaf.h.
#define GEN3_PROGRAM_SIZE    (0x70000u)
#define GEN3_FIRMWARE_ADDR   (0x1FF70000u)
#define GEN3_FIRMWARE_SIZE   (0x8000u)
#define GEN3_TABLE_ADDR      (0x1FF78000u) // MMU tables for core 1.
#define GEN3_TABLE_SIZE      (0x4400u)
#define GEN3_REQUEST_ADDR    (0x1FF7D000u) // Color correction never writes this, so there can't be a false request.
#define GEN3_RAM_END         (0x1FF7F000u) // The last page is not mapped on the ARM11.

// FCRAM behind the game, for the ARM9 while it works on this.
#define GEN3_WORK_ADDR       (0x24000000u)

#define GEN3_REQUEST_MAGIC   (0x57464733u)

enum
{
	GEN3_REQ_NONE = 0u,
	GEN3_REQ_WAITING,
	GEN3_REQ_BUSY,
	GEN3_REQ_DONE
};

// Why there is no firmware. Only for showing it.
enum
{
	GEN3_FW_OK = 0u,
	GEN3_FW_ERR_EMMC,
	GEN3_FW_ERR_NCSD,
	GEN3_FW_ERR_MBR,      // Also if the key is wrong.
	GEN3_FW_ERR_FAT,
	GEN3_FW_ERR_NO_FILE,
	GEN3_FW_ERR_READ,
	GEN3_FW_ERR_NCCH,
	GEN3_FW_ERR_EXHEADER,
	GEN3_FW_ERR_EXEFS,
	GEN3_FW_ERR_CODE,
	GEN3_FW_ERR_UNKNOWN,  // Not the code we know.
	GEN3_FW_ERR_TIMEOUT
};

// Exactly one cache line.
typedef struct
{
	vu32 magic;
	vu32 notMagic;
	vu32 state;
	vu32 size;  // 0 on errors.
	vu32 error;
	u32 _0x14[3];
} Gen3Request;
static_assert(sizeof(Gen3Request) == 32, "Error: Gen3Request is not one cache line!");
