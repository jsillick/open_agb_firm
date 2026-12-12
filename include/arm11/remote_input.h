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

// Connects to the network if WiFi is set up. Shows messages on the console.
void remoteInputInit(void);

void remoteInputExit(void);

// Returns the remotely pressed GBA buttons. Must be called once per frame.
// Bits (1 = pressed): A, B, Select, Start, Right, Left, Up, Down, R, L.
u16 remoteInputGetPressed(void);

// Returns true once after the power button was pressed remotely.
bool remoteInputPowerPressed(void);

#ifdef __cplusplus
} // extern "C"
#endif
