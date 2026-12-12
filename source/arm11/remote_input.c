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

#include "types.h"
#include "arm11/remote_input.h"
#include "arm11/wifi/ar6k_boot.h"
#include "arm11/wifi/input_redirection.h"
#include "arm11/wifi/wifi.h"
#include "arm11/drivers/hid.h"
#include "arm11/drivers/timer.h"
#include "arm11/fmt.h"
#include "fs.h"
#include "fsutil.h"



#ifdef REMOTE_INPUT_TEST
// Test pattern: Tap Start about every 2 seconds (GBA runs at ~59.7 fps).
#define TEST_PERIOD_FRAMES  (120u)
#define TEST_PRESS_FRAMES   (6u)

void remoteInputInit(void)
{
}

void remoteInputExit(void)
{
}

u16 remoteInputGetPressed(void)
{
	static u32 frame = 0;

	// The press is at the end of the period so nothing is held at boot.
	const bool press = frame >= TEST_PERIOD_FRAMES - TEST_PRESS_FRAMES;
	if(++frame == TEST_PERIOD_FRAMES) frame = 0;

	return (press ? KEY_START : 0);
}

bool remoteInputPowerPressed(void)
{
	return false;
}
#else
#define FRAME_MS      (17u)
#define MAX_ATTEMPTS  (3u)

void remoteInputInit(void)
{
	if(!wifiIsConfigured()) return;

	char log[512];
	u32 logSize = 0;
	u32 res = 0;
	for(u32 i = 1; i <= MAX_ATTEMPTS; i++)
	{
		ee_printf("Connecting to WiFi (%lu/%u)...\n", i, MAX_ATTEMPTS);
		res = wifiStart();
		if(res == 0) break;

		const WifiStatus *const status = wifiGetStatus();
		logSize += ee_snprintf(&log[logSize], sizeof(log) - logSize,
		                       "Attempt %lu: step %u, error %lX, boot %lu, event %04X, disconnect %04lX, cmd %lX, SNR %u\n",
		                       i, status->step, res, status->bootStep, AR6K_wmiGetLastEvent(),
		                       status->disconnectReason, status->rejectedCmd, status->snr);

		// Trying again doesn't help with these.
		if(res == WIFI_ERR_CONFIG || res == WIFI_ERR_SECURITY || res == AR6K_ERR_FW_FILE) break;
		TIMER_sleepMs(1000);
	}
	if(logSize != 0)
	{
		fUnlink("wifi_log.txt"); // fsQuickWrite() doesn't truncate existing files.
		fsQuickWrite("wifi_log.txt", log, logSize);
	}

	const u8 *const ip = wifiGetIp();
	if(res == 0 && ip != NULL) ee_printf("Remote input ready.\nIP address: %u.%u.%u.%u\n", ip[0], ip[1], ip[2], ip[3]);
	else ee_printf("WiFi failed (step %u, error %lX).\nContinuing without it.\n", wifiGetStatus()->step, res);

	// The screen goes black when the game starts.
	TIMER_sleepMs(res == 0 ? 2000 : 6000);
}

void remoteInputExit(void)
{
	wifiStop();
}

u16 remoteInputGetPressed(void)
{
	// WiFi turns itself off and releases all buttons on errors. The game should continue.
	wifiUpdate(FRAME_MS);
	return inputRedirectionGetPressed();
}

bool remoteInputPowerPressed(void)
{
	return inputRedirectionPowerPressed();
}
#endif
