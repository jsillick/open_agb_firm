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

#include <string.h>
#include "types.h"
#include "mem_map.h"
#include "arm.h"
#include "fs.h"
#include "fsutil.h"
#include "drivers/cache.h"
#include "drivers/lgy_common.h"
#include "drivers/prng.h"
#include "arm11/fmt.h"
#include "system.h"
#include "drivers/gfx.h"
#include "arm11/drivers/mcu.h"
#include "arm11/power.h"
#include "arm11/drivers/hid.h"
#include "arm11/drivers/performance_monitor.h"
#include "arm11/drivers/scu.h"
#include "arm11/drivers/timer.h"
#include "arm11/config.h"
#include "arm11/gen3_wifi.h"
#include "arm11/remote_input.h"
#include "arm11/wifi_networks.h"
#include "gba_wifi_oaf.h"
#include "gen3_firmware.h"
#include "ds_wifi_options.h"
#include "wifi_address.h"


#define L1_ENTRIES      (4096u)
#define L2_ENTRIES      (256u)
#define L1_TABLE        ((u32*)GEN3_TABLE_ADDR)
#define L2_TABLE        ((u32*)(GEN3_TABLE_ADDR + L1_ENTRIES * 4))
#define PAGE_SIZE       (0x1000u)
#define PAGE_XN         BIT(0)
#define PAGE_READ_ONLY  BIT(9) // APX.

// Much more than they need.
#define CORE1_TIMEOUT_MS  (3000u)
#define ARM9_TIMEOUT_MS   (15000u)

#define SHOW_FRAMES       (60u * 15) // How long the address stays on the screen.

static_assert(GEN3_TABLE_SIZE == (L1_ENTRIES + L2_ENTRIES) * 4 && GEN3_TABLE_ADDR % 0x4000 == 0, "Error: Wrong place for MMU tables!");
static_assert(GEN3_TABLE_ADDR + GEN3_TABLE_SIZE <= GEN3_REQUEST_ADDR && GEN3_FIRMWARE_ADDR + GEN3_FIRMWARE_SIZE <= GEN3_TABLE_ADDR &&
              GEN3_PROGRAM_ADDR + GEN3_PROGRAM_SIZE <= GEN3_FIRMWARE_ADDR, "Error: Overlapping memory!");
static_assert(GEN3_FIRMWARE_SIZE == GWO_MAX_FIRMWARE_SIZE && GEN3_PROGRAM_ADDR % GWO_ALIGN == 0, "Error: Doesn't fit the program!");
static_assert(GEN3_WORK_ADDR >= LGY_ROM_LOC + LGY_MAX_ROM_SIZE, "Error: This would overwrite the game!");

enum
{
	STATE_OFF = 0u, // Core 1 is in standby.
	STATE_LOADING,
	STATE_READY,
	STATE_RUNNING
};

enum
{
	CMD_WAIT = 0u,
	CMD_RUN,
	CMD_STOP
};

// Shared between the cores.
static vu32 g_state = STATE_OFF;
static vu32 g_cmd = CMD_WAIT;
static vu32 g_pad = 0;
static const GwoState *volatile g_status = NULL;
static GwoHost g_host;
static DswNetwork g_networks[DSW_MAX_NETWORKS];
static u32 g_firmwareSize = 0;

static bool g_remoteInput = false;



static u32 getTicks(void)
{
	return __getCcnt();
}

static void invalidateTlb(void)
{
	__asm__ volatile("mcr p15, 0, %0, c8, c7, 0" : : "r" (0) : "memory");
	__dsb();
	__isb();
}

static void switchMmuTable(const u32 ttbr0)
{
	__dsb();
	__setTtbr0(ttbr0);
	__isb();
	invalidateTlb();
	invalidateICache();
}

// libn3ds maps all memory except for its own code as execute never and its tables are read-only. So core 1 gets a copy
// where the code of the program is executable and read-only. Nothing changes for core 0.
static bool makeMmuTable(const u32 codeSize)
{
	u32 *const l1 = L1_TABLE;
	u32 *const l2 = L2_TABLE;
	memcpy(l1, (const void*)(__getTtbr0() & ~0x3FFFu), L1_ENTRIES * 4);
	const u32 entry = l1[GEN3_PROGRAM_ADDR>>20];
	if((entry & 3u) != 1) return false;
	memcpy(l2, (const void*)(entry & ~0x3FFu), L2_ENTRIES * 4);
	l1[GEN3_PROGRAM_ADDR>>20] = (u32)l2 | (entry & 0x3FFu);

	for(u32 i = 0; i < codeSize; i += PAGE_SIZE)
	{
		const u32 addr = GEN3_PROGRAM_ADDR + i;
		u32 *const page = &l2[addr>>12 & 0xFFu];
		if((*page & ~0xFFFu) != addr || (*page & 2u) == 0) return false;
		*page = (*page & ~PAGE_XN) | PAGE_READ_ONLY;
	}

	cleanDCacheRange(l1, GEN3_TABLE_SIZE); // The MMU doesn't read from the cache.
	return true;
}

// FCRAM stops working for us when the GBA starts. An access would hang, so make it an exception. Also the cache
// must not have anything that it could write back later.
static void unmapFcram(void)
{
	flushDCache();
	u32 *const l1 = L1_TABLE;
	for(u32 i = FCRAM_BASE>>20; i < (FCRAM_BASE>>20) + 256; i++) l1[i] = 0;
	cleanDCacheRange(&l1[FCRAM_BASE>>20], 256 * 4);
	__dsb();
	invalidateTlb();
}

static void core1Main(void)
{
	__cpsid(i); // The game waits for us. And we use the cycle counter as clock.
	const u32 oldTtbr0 = __getTtbr0();
	switchMmuTable(GEN3_TABLE_ADDR | (oldTtbr0 & 0x3FFFu));
	__setPmnc(PM_CCNT_IRQ | PM_PMN1_IRQ | PM_PMN0_IRQ | PM_CCNT_NODIV | PM_CCNT_RST | PM_EN);

	const GwoHeader *const header = (const GwoHeader*)GEN3_PROGRAM_ADDR;
	const GwoApi *const api = ((GwoStartFunc)(GEN3_PROGRAM_ADDR + header->start))(&g_host);
	const bool patched = api != NULL && api->patch() == 1;
	unmapFcram();

	if(patched)
	{
		g_status = api->state;
		__dmb();
		g_state = STATE_READY;
		while(g_cmd == CMD_WAIT);
		__dmb();

		if(g_cmd == CMD_RUN)
		{
			api->begin(g_networks, (const u8*)GEN3_FIRMWARE_ADDR, g_firmwareSize);
			g_state = STATE_RUNNING;
			while(g_cmd == CMD_RUN) api->poll();
			api->stop();
		}
	}

	__setPmnc(0);
	switchMmuTable(oldTtbr0);
	flushDCache();
	__dsb();
	g_state = STATE_OFF;
	__cpsie(i);
}

// Something still uses FCRAM and we can't stop it. So starting the game would hang or damage it. Nothing is lost here, because
// the save isn't loaded yet.
[[noreturn]] static void cantStart(const char *const reason)
{
	ee_printf("Wi-Fi: %s\nThe game can't start. Press POWER.\nWithout " GEN3_PROGRAM_PATH " it starts without Wi-Fi.\n", reason);
	while(1)
	{
		GFX_waitForVBlank0();
		hidScanInput();
		if(hidGetExtraKeys(0) & (KEY_POWER_HELD | KEY_POWER)) power_off();
	}
}

// Until core 1 can be started for something else again. Only gives up if the program hangs.
static void waitCore1Standby(void)
{
	for(u32 i = 0; i < CORE1_TIMEOUT_MS; i++) // Starting the Wi-Fi chip can take a while.
	{
		if(g_state == STATE_OFF && getScuRegs()->mn3 == 0) break;
		TIMER_sleepMs(1);
	}
	TIMER_sleepMs(1); // It registers its interrupt after clearing mn3.
}

static bool isKnownGame(void)
{
	static const char codes[5][5] = {"AXVE", "AXPE", "BPRE", "BPGE", "BPEE"};
	for(u32 i = 0; i < 5; i++) if(memcmp((const void*)(LGY_ROM_LOC + 0xAC), codes[i], 4) == 0) return true;
	return false;
}

// The DSP could own this memory or it could be mapped somewhere else, depending on what ran before us.
static bool testMemory(void)
{
	vu32 *const mem = (vu32*)GEN3_PROGRAM_ADDR;
	const u32 words = (GEN3_RAM_END - GEN3_PROGRAM_ADDR) / 4;
	for(u32 i = 0; i < words; i++) mem[i] = (u32)&mem[i] ^ 0x5A5AA5A5u;
	flushDCacheRange((void*)mem, words * 4);
	bool good = true;
	for(u32 i = 0; i < words; i++) if(mem[i] != ((u32)&mem[i] ^ 0x5A5AA5A5u)) good = false;
	for(u32 i = 0; i < words; i++) mem[i] = 0;
	flushDCacheRange((void*)mem, words * 4);
	return good;
}

// Returns false if there is no file, silently, and if it's wrong.
static bool loadProgram(void)
{
	FHandle f;
	if(fOpen(&f, GEN3_PROGRAM_PATH, FA_OPEN_EXISTING | FA_READ) != RES_OK) return false;

	// Our program is one of the two in the file.
	GwoHeader *const buf = (GwoHeader*)GEN3_WORK_ADDR; // Like the game.
	const Gen3LinkHeader *const link = (const Gen3LinkHeader*)buf;
	u32 size = 0;
	u32 read = 0;
	Result res = fRead(f, buf, sizeof(*link), &read);
	if(res == RES_OK && read == sizeof(*link) && gen3LinkIsValid(link, &link->oaf, fSize(f)))
	{
		size = link->oaf.size;
		res  = fLseek(f, link->oaf.offset);
	}
	read = 0;
	if(res == RES_OK && size >= sizeof(GwoHeader) && size <= GEN3_PROGRAM_SIZE) res = fRead(f, buf, size, &read);
	fClose(f);

	if(res != RES_OK || read != size || size < sizeof(GwoHeader) || buf->magic != GWO_MAGIC || buf->fileSize != size ||
	   buf->memSize < size || buf->memSize > GEN3_PROGRAM_SIZE || buf->codeSize > size || buf->codeSize % PAGE_SIZE != 0 ||
	   buf->start >= buf->codeSize || buf->start < sizeof(GwoHeader))
	{
		ee_puts("Wi-Fi: " GEN3_PROGRAM_PATH " is damaged or for another version.");
		return false;
	}
	if(!testMemory())
	{
		ee_puts("Wi-Fi: Memory is in use.");
		return false;
	}

	memcpy((void*)GEN3_PROGRAM_ADDR, buf, size);
	cleanDCacheRange((void*)GEN3_PROGRAM_ADDR, size);
	return makeMmuTable(buf->codeSize);
}

// The same file as for Luma3DS. Rosalina can change it.
static bool isRemoteInputOn(void)
{
	char text[DSW_OPTIONS_MAX_SIZE + 1] = {0};
	if(fsQuickRead("sdmc:" DSW_OPTIONS_FILE, text, DSW_OPTIONS_MAX_SIZE) != RES_OK) return false;
	return (dswParseOptions(text, strlen(text)) & DSW_OPT_REMOTE_INPUT) != 0;
}

// The address to ask the router for. 0.0.0.0 without the file.
static void readWantedIp(u8 ip[4])
{
	char text[DSW_ADDRESS_MAX_SIZE + 1] = {0};
	if(fsQuickRead("sdmc:" DSW_ADDRESS_FILE, text, DSW_ADDRESS_MAX_SIZE) != RES_OK) text[0] = '\0';
	dswParseAddress(text, strlen(text), ip);
}

// The ARM9 does this in its main loop, so it can still answer commands.
static void requestFirmware(void)
{
	Gen3Request *const req = (Gen3Request*)GEN3_REQUEST_ADDR;
	memset(req, 0, sizeof(*req));
	req->magic    = GEN3_REQUEST_MAGIC;
	req->notMagic = ~GEN3_REQUEST_MAGIC;
	req->state    = GEN3_REQ_WAITING;
	flushDCacheRange(req, sizeof(*req));

	// Any command wakes it up. Repeat it all the time, because it can miss one while it goes to sleep. That's also possible
	// in the middle of reading the eMMC.
	for(u32 i = 0;; i++)
	{
		(void)PRNG_GetRand0();
		TIMER_sleepMs(1);
		invalidateDCacheRange(req, sizeof(*req));
		if(req->state == GEN3_REQ_DONE) break;
		if(i >= ARM9_TIMEOUT_MS) cantStart("Reading the firmware takes too long.");
	}

	g_firmwareSize = (req->size <= GEN3_FIRMWARE_SIZE ? req->size : 0);
	if(g_firmwareSize == 0) ee_printf("Wi-Fi: No firmware (error %lu).\n", req->error);
}

bool gen3WifiInit(const u32 romSize)
{
	if(romSize < 0x1000000u || !isKnownGame() || !loadProgram()) return false;

	g_host.getTicks = getTicks;
	g_host.pad = &g_pad;
	for(u32 i = 0; i < 16; i++) g_host.random[i] = PRNG_GetRand0();
	readWantedIp(g_host.wantedIp);
	g_cmd = CMD_WAIT;
	g_state = STATE_LOADING;
	__dmb();
	__systemBootCore1(core1Main);
	for(u32 i = 0; g_state == STATE_LOADING; i++)
	{
		if(i >= CORE1_TIMEOUT_MS) cantStart("CPU core 1 doesn't answer.");
		TIMER_sleepMs(1);
	}

	if(g_state != STATE_READY)
	{
		ee_puts("Wi-Fi: This version of the game is not supported.");
		waitCore1Standby();
		return false;
	}

	if(readWifiNetworks(g_networks) == 0) ee_puts("Wi-Fi: No saved network.");
	requestFirmware();
	g_remoteInput = isRemoteInputOn();

	// Core 1 and its memory are in use.
	g_oafConfig.colorProfile = 0;
	return true;
}

bool gen3WifiStart(const u16 overrides)
{
	if(g_state != STATE_READY) return false;

	g_pad = GWO_PAD(overrides, 0);
	__dmb();
	g_cmd = CMD_RUN;
	while(g_state == STATE_READY); // The networks are copied now.
	memset(g_networks, 0, sizeof(g_networks));
	return true;
}

bool gen3WifiSetInputState(const u32 maps[10], const u32 held)
{
	if(g_state != STATE_RUNNING) return false;

	g_pad = remoteInputMakePad(maps, held, (g_remoteInput ? g_status->pressed : 0));
	return true;
}

bool gen3WifiPowerPressed(void)
{
	return g_state == STATE_RUNNING && g_remoteInput && g_status->power != 0;
}

bool gen3WifiNeedsScreen(void)
{
	return g_state == STATE_READY && g_remoteInput;
}

void gen3WifiShowStatus(void)
{
	static bool done = false;
	const GwoState *const s = g_status;
	if(s == NULL || g_state != STATE_RUNNING || done) return;

	static u32 lastConnected = 0, lastFailures = 0, lastStopped = 0;
	const u32 connected = s->connected, failures = s->failures, stopped = s->stopped;
#ifdef NDEBUG
	if(!g_remoteInput) return; // The screen is off.

	// Only until the player had time to read it.
	static u32 frames = 0;
	if((lastConnected | lastStopped) != 0 && ++frames >= SHOW_FRAMES)
	{
		GFX_setForceBlack(false, true);
		if(MCU_getSystemModel() != SYS_MODEL_2DS) GFX_powerOffBacklight(GFX_BL_BOT);
		done = true;
		return;
	}
#endif
	if(connected != lastConnected && connected != 0)
		ee_printf("%s: Connected, %u.%u.%u.%u\n", (g_remoteInput ? "Remote input" : "Wi-Fi"), s->ip[0], s->ip[1], s->ip[2], s->ip[3]);
	if(failures != lastFailures || (stopped != lastStopped && stopped != 0))
		ee_printf("Wi-Fi: %s, error %08lX step %lu\n", (stopped ? "Stopped" : "Trying again"), s->error, s->errorStep);
	lastConnected = connected;
	lastFailures  = failures;
	lastStopped   = stopped;
}

void gen3WifiStop(void)
{
	if(g_state == STATE_OFF) return;

	g_cmd = CMD_STOP;
	waitCore1Standby();
}
