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

#ifdef LINK_TEST
#include "arm11/link_test.h"
#include "arm11/link_test_proto.h"
#include "arm11/console.h"
#include "arm11/drivers/lgy11.h"
#include "arm11/drivers/performance_monitor.h"
#include "arm11/fmt.h"
#include "system.h"
#include "arm.h"

// Core 1 writes this except for wifi and frames.
static volatile LtStats g_stats;
static volatile u32 g_lastKeycnt;
static LtArm11 g_link;



static void core1Main(void)
{
	__cpsid(i); // Nothing must interrupt the polling.
	__setPmnc(PM_CCNT_DIV64 | PM_CCNT_RST | PM_EN);

	Lgy11 *const lgy11 = getLgy11Regs();
	LtArm11 *const s = &g_link;
	while(1)
	{
		// The other side can write while we read. Only use values that are stable.
		const u32 keycnt = lgy11->padcnt;
		if(lgy11->padcnt != keycnt) continue;

		s->stats.wifi   = g_stats.wifi;
		s->stats.frames = g_stats.frames;
		const u32 before = s->out;
		const u32 out = ltArm11Step(s, keycnt, __getCcnt()>>17); // ~31 ms.
		if(out != before) LGY11_setInputState(out);

		if(s->state <= LT_ST_CMD)
		{
			g_lastKeycnt      = keycnt;
			g_stats.seenOnes  = s->stats.seenOnes;
			g_stats.seenZeros = s->stats.seenZeros;
			g_stats.bytes     = s->stats.bytes;
			g_stats.errors    = s->stats.errors;
			g_stats.enters    = s->stats.enters;
		}
	}
}

void linkTestStart(void)
{
	LGY11_setInputState(0);
	LGY11_selectInput(LT_MASK);
	__systemBootCore1(core1Main);
}

void linkTestUpdate(const bool wifi)
{
	g_stats.wifi = wifi;
	const u32 frames = g_stats.frames + 1;
	g_stats.frames = frames;
	if(frames % 30 != 0) return;

	ee_printf("\x1b[12;0HLink test, 3DS side\n\n"
	          "KEYCNT now:   %04lX\n"
	          "Bits seen 1:  %04lX\n"
	          "Bits seen 0:  %04lX\n"
	          "Link started: %lu\n"
	          "Bytes:        %lu\n"
	          "Wrong bytes:  %lu\n"
	          "Wi-Fi:        %s\n",
	          g_lastKeycnt, g_stats.seenOnes, g_stats.seenZeros, g_stats.enters, g_stats.bytes, g_stats.errors,
	          (wifi ? "connected" : "off"));
}
#endif // ifdef LINK_TEST
