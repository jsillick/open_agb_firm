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
#pragma once

#include "types.h"


#ifdef __cplusplus
extern "C"
{
#endif

// Optional remote input over WiFi. All of it is in a separate file: https://github.com/jsillick/ds-remote-input
// Without this file all functions do nothing.

// Loads the file and connects. Needs the SD card. Shows messages on the console.
void remoteInputInit(void);

// Must be called once per frame. Returns the remotely pressed GBA buttons.
// Bits (1 = pressed): A, B, Select, Start, Right, Left, Up, Down, R, L.
u16 remoteInputUpdate(void);

// Returns true after the power button was pressed remotely.
bool remoteInputPowerPressed(void);

bool remoteInputConnected(void);

void remoteInputExit(void);

#ifdef __cplusplus
} // extern "C"
#endif
