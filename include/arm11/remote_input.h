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
#include "gba_wifi_oaf.h"


// Buttons of another device in the network. Same bits as the first 12 of hidKeysHeld(), the stick is the D-Pad.

// Returns what the button override registers should have (see GWO_PAD()) for the player's buttons and the remote ones.
// maps are the buttonMaps of the config. They apply to both. 0: The button has no override and the GBA sees it directly.
static inline u32 remoteInputMakePad(const u32 maps[10], const u32 held, const u32 remote)
{
	u32 sel = 0, pressed = 0;
	for(u32 i = 0; i < 10; i++)
	{
		if(maps[i] != 0) sel |= 1u<<i;
		if(((held | remote) & (maps[i] != 0 ? maps[i] : 1u<<i)) != 0) pressed |= 1u<<i;
	}
	if(remote == 0) return GWO_PAD(sel, pressed & sel);

	// Override everything, because the player can hold the opposite direction. Real GBA buttons can't do that, some games
	// have problems with it, and the program uses it to talk to the game.
	if((pressed & 0x30u) == 0x30u) pressed &= ~0x30u;
	if((pressed & 0xC0u) == 0xC0u) pressed &= ~0xC0u;
	return GWO_PAD(0x3FFu, pressed);
}
