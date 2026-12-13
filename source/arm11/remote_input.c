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

#include <stdlib.h>
#include <string.h>
#include "types.h"
#include "arm.h"
#include "mem_map.h"
#include "fs.h"
#include "fsutil.h"
#include "arm11/fmt.h"
#include "arm11/remote_input.h"
#include "arm11/remote_input_arm11.h"
#include "arm11/drivers/timer.h"
#include "drivers/cache.h"
#include "drivers/prng.h"


#define FILE_PATH       "sdmc:/GBAREMOTE.BIN"
#define LOG_PATH        "remote_input_log.txt"
#define MAX_SIZE        (0x20000u)
#define PAGE_SIZE       (0x1000u)
#define CONNECT_FRAMES  (25u * 60) // Time limit.
#define UPDATE_US       (2000u)    // Per frame.


static const RiApi *g_api = NULL;



static u32 getTicks(void)
{
	return ~TIMER_getTicks(); // It counts down.
}

// The heap is not executable. Clears the execute never bit of its (small) pages.
static void makeExecutable(const void *const mem, const u32 size)
{
	// The tables are read-only. Ignore this for a moment.
	const u32 dacr = __getDacr();
	__setDacr(3);
	__isb();

	const u32 *const l1 = (const u32*)A11_MMU_TABLES_BASE;
	for(u32 va = (u32)mem; va < (u32)mem + size; va += PAGE_SIZE)
	{
		vu32 *const l2 = (vu32*)(l1[va>>20] & ~0x3FFu);
		l2[va>>12 & 0xFFu] &= ~1u;
	}
	__dsb();

	__setDacr(dacr);
	__isb();
	__asm__ volatile("mcr p15, 0, %0, c8, c7, 0" : : "r" (0) : "memory"); // Invalidate the TLB.
	__dsb();
	__isb();
}

// Returns NULL if there is no file or it's not valid.
static void* loadFile(void)
{
	FHandle f;
	if(fOpen(&f, FILE_PATH, FA_OPEN_EXISTING | FA_READ) != RES_OK) return NULL;

	const u32 size = fSize(f);
	const u32 memSize = (size + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
	RiHeader *header = NULL;
	void *mem;
	if(size >= sizeof(RiHeader) && size <= MAX_SIZE && (mem = malloc(memSize + PAGE_SIZE)) != NULL)
	{
		// Only whole pages can be executable.
		header = (RiHeader*)(((u32)mem + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));

		u32 read = 0;
		if(fRead(f, header, size, &read) != RES_OK || read != size ||
		   header->magic != RI_MAGIC || header->version != RI_VERSION || header->size != size)
		{
			free(mem);
			header = NULL;
		}
		else
		{
			flushDCacheRange(header, size);
			invalidateICache();
			makeExecutable(header, memSize);
		}
	}
	fClose(f);

	if(header == NULL) ee_puts("GBAREMOTE.BIN is not valid.");
	return header;
}

static void writeLog(const DsrShared *const s)
{
	char log[256];
	const u32 size = ee_snprintf(log, sizeof(log),
	                             "error %lX, step %lu, boot %lu, SDIO cmd %lu status %lX, disconnect %lX, cmd %lX, frames %lu\n",
	                             s->error, s->errorStep, s->bootStep, s->badCmd, s->badStatus, s->disconnectReason,
	                             s->rejectedCmd, s->frames);
	fUnlink(LOG_PATH); // fsQuickWrite() doesn't truncate existing files.
	fsQuickWrite(LOG_PATH, log, size);
}

void remoteInputInit(void)
{
	const void *const file = loadFile();
	if(file == NULL) return;

	// Nothing else uses this timer.
	TIMER_start(1, 0xFFFFFFFFu, TIMER_AUTO_RELOAD);

	RiHost host = {0};
	host.ioBase     = IO_COMMON_BASE;
	host.getTicks   = getTicks;
	host.ticksPerMs = TIMER_BASE_FREQ / 1000;
	for(u32 i = 0; i < 16; i++) host.random[i] = PRNG_GetRand0();

	const RiStartFunc start = (RiStartFunc)((u32)file + ((const RiHeader*)file)->startOffset);
	g_api = start(&host);
	if(g_api == NULL) return;

	ee_puts("Connecting to WiFi...");
	const DsrShared *const s = g_api->shared;
	while(!s->connected && !s->stopped && s->failures < 2 && s->frames < CONNECT_FRAMES) g_api->run(10000);

	if(s->connected) ee_printf("Remote input ready.\nIP address: %u.%u.%u.%u\n", s->ip[0], s->ip[1], s->ip[2], s->ip[3]);
	else
	{
		ee_printf("WiFi failed (step %lu, error %lX).\nContinuing without it.\n", s->errorStep, s->error);
		writeLog(s);
		remoteInputExit();
	}

	// The screen goes black when the game starts.
	TIMER_sleepMs(g_api != NULL ? 2000 : 6000);
}

u16 remoteInputUpdate(void)
{
	if(g_api == NULL) return 0;

	g_api->run(UPDATE_US);
	return g_api->shared->pressed & 0x3FFu;
}

bool remoteInputPowerPressed(void)
{
	return g_api != NULL && g_api->shared->power != 0;
}

void remoteInputExit(void)
{
	if(g_api == NULL) return;

	DsrShared *const s = g_api->shared;
	s->stop = 1;
	for(u32 i = 0; i < 1000 && !s->stopped; i++)
	{
		g_api->run(10000);
		TIMER_sleepMs(1); // run() returns early while it waits for something.
	}
	TIMER_stop();
	g_api = NULL;
}
