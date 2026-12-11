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
#include "arm11/drivers/hid.h"



#ifdef REMOTE_INPUT_TEST
// Test pattern: Tap Start about every 2 seconds (GBA runs at ~59.7 fps).
#define TEST_PERIOD_FRAMES  (120u)
#define TEST_PRESS_FRAMES   (6u)

u16 remoteInputGetPressed(void)
{
	static u32 frame = 0;

	// The press is at the end of the period so nothing is held at boot.
	const bool press = frame >= TEST_PERIOD_FRAMES - TEST_PRESS_FRAMES;
	if(++frame == TEST_PERIOD_FRAMES) frame = 0;

	return (press ? KEY_START : 0);
}
#else
// TODO: Network input.
u16 remoteInputGetPressed(void)
{
	return 0;
}
#endif
