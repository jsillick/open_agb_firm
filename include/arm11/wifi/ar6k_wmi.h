#pragma once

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


#ifdef __cplusplus
extern "C"
{
#endif

// Firmware control (WMI). Returns the same errors as ar6k_htc.h.
typedef enum
{
	AR6K_SEC_OPEN  = 0u,
	AR6K_SEC_WEP   = 1u,
	AR6K_SEC_WPA   = 2u,
	AR6K_SEC_WPA2  = 3u
} Ar6kSecurity;

typedef struct
{
	u8 bssid[6];
	u16 channel;     // Frequency in MHz.
	u8 snr;          // In dB above noise.
	u8 security;     // See Ar6kSecurity.
	char ssid[33];   // Empty if hidden.
} Ar6kAp;


// Waits until the firmware accepts commands. Call after AR6K_htcStart().
u32 AR6K_wmiStart(void);

// Our MAC address. Valid after AR6K_wmiStart().
const u8* AR6K_wmiGetMac(void);

// Listens on all channels. numAps is the array size on input and number of found APs on output.
u32 AR6K_wmiScan(Ar6kAp *const aps, u32 *const numAps);

// ID of the last received event for debugging.
u16 AR6K_wmiGetLastEvent(void);

#ifdef __cplusplus
} // extern "C"
#endif
