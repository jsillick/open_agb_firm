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
#include "gen3_link.h"


// Connects the Pokemon games of the third generation with another console over Wi-Fi. They think it's the Link Cable or
// the Wireless Adapter. The program for this is in a separate file, see gen3_link.h and gba_wifi_oaf.h. It runs on core 1, which otherwise
// does color correction. So there is none in these games. Without the file or in any other game nothing of this does
// anything and all functions return false.
#define GEN3_PROGRAM_PATH  "sdmc:" GEN3_LINK_FILE



// Call this after everything else has changed the game and before LGY_prepareGbaMode().
bool gen3WifiInit(u32 romSize);

// Instead of LGY11_selectInput() if it returns true. From then on only core 1 may use these registers, because the program
// presses buttons to talk to the game.
bool gen3WifiStart(u16 overrides);

// Instead of LGY11_setInputState() if it returns true. maps are the buttonMaps of the config and held is hidKeysHeld(). This
// adds the buttons of remote input if it's turned on in the Wi-Fi options (ds_wifi_options.h).
bool gen3WifiSetInputState(const u32 maps[10], u32 held);

// Whether POWER was pressed with remote input.
bool gen3WifiPowerPressed(void);

// Whether the bottom screen must stay on at the start, for the address for remote input. gen3WifiShowStatus() turns it off.
bool gen3WifiNeedsScreen(void);

// Call this once per frame. Shows changes of the connection on the console. In release builds only with remote input.
void gen3WifiShowStatus(void);

// Turns Wi-Fi off and gives core 1 back.
void gen3WifiStop(void);
