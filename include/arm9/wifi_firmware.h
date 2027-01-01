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


// Takes the firmware of the Wi-Fi chip out of the system's module for it. work: See WIFI_WORK_SIZE. Returns the size or 0
// and why in *error (see gen3_firmware.h).
u32 readWifiFirmware(void *out, u32 maxSize, u8 *work, u32 *error);

#define WIFI_WORK_SIZE  (0x600000u)

// Answers the ARM11 if it wants the firmware. Called by main() each time something has woken us up.
void handleFirmwareRequest(void);
