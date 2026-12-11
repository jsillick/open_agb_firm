/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 open_agb_firm contributors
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

#include <stdarg.h>
#include <string.h>
#include "types.h"
#include "arm11/wifi/wifi_probe.h"
#include "arm11/wifi/ar6k_sdio.h"
#include "arm11/drivers/hid.h"
#include "arm11/drivers/timer.h"
#include "arm11/fmt.h"
#include "drivers/gfx.h"
#include "fsutil.h"


#define CCCR_REVISION   (0x00u)
#define CCCR_CIS_PTR    (0x09u)
#define CIS_MANFID      (0x20u) // Manufacturer ID tuple.
#define CIS_END         (0xFFu)

#define MANFID_AR601X   (0x02010271u)
#define REG_CHIP_ID     (0x40ECu) // Chip internal.
#define CHIP_ID_AR6013  (0x0D000000u)
#define CHIP_ID_AR6014  (0x0D000001u)

// Function 1 registers.
#define REG_MBOX0             (0x0FFu) // Last byte of the mailbox 0 window.
#define REG_LOOKAHEAD_VALID   (0x405u)
#define REG_BMI_CREDITS       (0x450u) // Reading decrements the counter.

#define BMI_GET_TARGET_ID     (8u)


static char g_log[2048];
static u32 g_logLen;
alignas(32) static u8 g_block[AR6K_BLOCK_SIZE];



__attribute__((format(printf, 1, 2))) static void probeLog(const char *const fmt, ...)
{
	char tmp[96];
	va_list args;
	va_start(args, fmt);
	ee_vsnprintf(tmp, sizeof(tmp), fmt, args);
	va_end(args);

	ee_printf("%s", tmp);

	const u32 len = strlen(tmp);
	if(g_logLen + len < sizeof(g_log))
	{
		memcpy(g_log + g_logLen, tmp, len);
		g_logLen += len;
	}
}

// Prints the result of a step. Returns true on success.
static bool check(const u32 res)
{
	if(res == 0) probeLog("OK\n");
	else         probeLog("FAIL %08lX\n", res);

	return res == 0;
}

static u32 findManfid(const u32 cis, u32 *const out)
{
	u32 addr = cis;
	while(addr < cis + 256)
	{
		u8 id, len;
		u32 res = AR6K_read8(0, addr, &id);
		if(res != 0) return res;
		if(id == CIS_END) break;
		if(id == 0) // Padding without length.
		{
			addr++;
			continue;
		}

		res = AR6K_read8(0, addr + 1, &len);
		if(res != 0) return res;
		if(id == CIS_MANFID)
		{
			u32 val = 0;
			for(u32 i = 0; i < 4; i++)
			{
				u8 tmp;
				res = AR6K_read8(0, addr + 2 + i, &tmp);
				if(res != 0) return res;
				val |= (u32)tmp<<(8 * i);
			}
			*out = val;
			return 0;
		}
		addr += 2u + len;
	}

	return AR6K_ERR_TIMEOUT;
}

// Waits until the register is not 0 (after masking).
static u32 waitReg(const u32 reg, const u8 mask)
{
	for(u32 tries = 500; tries > 0; tries--)
	{
		u8 val;
		const u32 res = AR6K_read8(1, reg, &val);
		if(res != 0) return res;
		if(val & mask) return 0;

		TIMER_sleepMs(1);
	}

	return AR6K_ERR_TIMEOUT;
}

static u32 mboxRead32(u32 *const out)
{
	// The bit means at least 4 bytes are available so only check once per word.
	u32 res = waitReg(REG_LOOKAHEAD_VALID, 1);
	if(res != 0) return res;

	u32 val = 0;
	for(u32 i = 0; i < 4; i++)
	{
		u8 tmp;
		res = AR6K_read8(1, REG_MBOX0, &tmp);
		if(res != 0) return res;
		val |= (u32)tmp<<(8 * i);
	}
	*out = val;

	return 0;
}

static u32 bmiGetTargetId(u32 *const version, u32 *const type)
{
	// The boot ROM grants a credit when it's ready for a command.
	u32 res = waitReg(REG_BMI_CREDITS, 0xFF);
	if(res != 0) return res;

	for(u32 i = 0; i < 4; i++)
	{
		res = AR6K_write8(1, REG_MBOX0, (u8)(BMI_GET_TARGET_ID>>(8 * i)));
		if(res != 0) return res;
	}

	*type = 0;
	res = mboxRead32(version);
	if(res != 0 || *version != 0xFFFFFFFFu) return res;

	// Extended format: Size (including itself), version, type.
	u32 size;
	res = mboxRead32(&size);
	if(res == 0) res = mboxRead32(version);
	if(res == 0) res = mboxRead32(type);

	return res;
}

static void runProbe(void)
{
	u32 tmp = 0;
	probeLog("Power on... ");
	AR6K_powerOn();
	check(0);

	probeLog("SDIO init... ");
	if(!check(AR6K_sdioInit(&tmp))) return;
	probeLog("  OCR %08lX\n", tmp);

	u8 revision;
	probeLog("Read revision... ");
	if(!check(AR6K_read8(0, CCCR_REVISION, &revision))) return;
	probeLog("  CCCR/SDIO rev %02X\n", revision);

	u32 cis = 0;
	probeLog("Read CIS pointer... ");
	for(u32 i = 0; i < 3; i++)
	{
		u8 val;
		const u32 res = AR6K_read8(0, CCCR_CIS_PTR + i, &val);
		if(res != 0)
		{
			check(res);
			return;
		}
		cis |= (u32)val<<(8 * i);
	}
	check(0);
	probeLog("  CIS at %05lX\n", cis);

	probeLog("Find manufacturer ID... ");
	if(check(findManfid(cis, &tmp)))
		probeLog("  ID %08lX (%s)\n", tmp, (tmp == MANFID_AR601X ? "Atheros AR601x" : "unexpected"));

	probeLog("Enable WiFi function... ");
	if(!check(AR6K_sdioEnableFunc1())) return;

	probeLog("Read chip ID... ");
	if(!check(AR6K_diagRead32(REG_CHIP_ID, &tmp))) return;
	probeLog("  ID %08lX (%s)\n", tmp, (tmp == CHIP_ID_AR6014 ? "AR6014" :
	                                (tmp == CHIP_ID_AR6013 ? "AR6013" : "unexpected")));

	u32 version, type;
	probeLog("Ask boot ROM for version... ");
	if(check(bmiGetTargetId(&version, &type)))
		probeLog("  Version %08lX type %lX\n", version, type);

	// Data transfers. Compare with single byte reads which don't use the data lines.
	probeLog("4 bit bus setup... ");
	if(!check(AR6K_sdioSetupBus())) return;

	probeLog("Block read... ");
	if(!check(AR6K_readBlock(0, cis, g_block))) return;
	u32 bad = 0;
	for(u32 i = 0; i < AR6K_BLOCK_SIZE; i++)
	{
		u8 val;
		if(AR6K_read8(0, cis + i, &val) != 0 || val != g_block[i]) bad++;
	}
	probeLog("  %lu of %u bytes wrong\n", bad, AR6K_BLOCK_SIZE);
}

void wifiProbe(void)
{
	g_logLen = 0;
	probeLog("WiFi probe\n\n");
	runProbe();

	// Don't leave the chip running. GBA mode doesn't expect it.
	AR6K_powerOff();
	probeLog("\nDone.\n");

	const Result res = fsQuickWrite("wifi_probe.txt", g_log, g_logLen);
	ee_printf("Log file: %s\n\nPress A to continue.\n", (res == RES_OK ? "wifi_probe.txt" : "write failed!"));

	do
	{
		GFX_waitForVBlank0();
		hidScanInput();
		if(hidGetExtraKeys(0) & (KEY_POWER_HELD | KEY_POWER)) break;
	} while(!(hidKeysDown() & KEY_A));
}
