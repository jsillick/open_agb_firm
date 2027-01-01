/*
 *   This file is part of open_agb_firm
 *   Copyright (C) 2026 Jake Sillick
 *
 *   Based on arm9/source/wifi_settings.c of Luma3DS, changed in 2026
 *   Copyright (C) 2016-2021 Aurora Wright, TuxSH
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
 *
 *   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
 *       * Requiring preservation of specified reasonable legal notices or
 *         author attributions in that material or in the Appropriate Legal
 *         Notices displayed by works containing it.
 *       * Prohibiting misrepresentation of the origin of that material,
 *         or requiring that modified versions of such material be marked in
 *         reasonable ways as different from the original version.
 */

#include <string.h>
#include "types.h"
#include "arm11/drivers/spi.h"
#include "arm11/drivers/spiflash.h"
#include "arm11/wifi_networks.h"


#define SLOT_SIZE     (0x200u)
#define SLOTS_OFFSET  (0x400u) // Before the user settings.

static_assert(DSW_MAX_NETWORKS == 3, "Error: The 3DS has 3 slots!");



static u16 crc16(const u8 *data, u32 size)
{
	u32 crc = 0;
	while(size-- > 0)
	{
		crc ^= *data++;
		for(u32 i = 0; i < 8; i++) crc = crc>>1 ^ (crc & 1 ? 0xA001 : 0);
	}
	return (u16)crc;
}

static u32 get16(const u8 *const data)
{
	return data[0] | (u32)data[1]<<8;
}

// The slots have the name and the finished key. 0x181: 4-7 are WPA and WPA2 with TKIP or AES.
u32 readWifiNetworks(DswNetwork networks[DSW_MAX_NETWORKS])
{
	alignas(4) u8 slot[SLOT_SIZE];
	u32 num = 0;
	memset(networks, 0, DSW_MAX_NETWORKS * sizeof(DswNetwork));

	NSPI_init();
	spiflash_read(0x20, 4, (u32*)slot);
	const u32 settings = get16(slot) * 8;
	if(settings < SLOTS_OFFSET + DSW_MAX_NETWORKS * SLOT_SIZE) return 0;

	for(u32 i = 0; i < DSW_MAX_NETWORKS; i++)
	{
		spiflash_read(settings - SLOTS_OFFSET - (DSW_MAX_NETWORKS - i) * SLOT_SIZE, SLOT_SIZE, (u32*)slot);

		const u32 ssidSize = get16(slot + 0xE8);
		if(slot[0xE7] == 0xFF || ssidSize == 0 || ssidSize > 32 || slot[0x181] < 4 || slot[0x181] > 7 ||
		   crc16(slot, 0xFE) != get16(slot + 0xFE) || crc16(slot + 0x100, 0xFE) != get16(slot + 0x1FE)) continue;

		memcpy(networks[num].ssid, slot + 0x40, 32);
		memcpy(networks[num].pmk, slot + 0x100, 32);
		networks[num++].ssidSize = ssidSize;
	}

	memset(slot, 0, sizeof(slot));
	__asm__ volatile("" : : "r" (slot) : "memory"); // Don't optimize the line above away.
	return num;
}
