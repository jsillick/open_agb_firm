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


#define AES_BLOCK_SIZE  (16u)

// AES-CTR, in place. ctr: The counter of the block at "block" 0. data: Aligned to 4 bytes. size: Multiple of AES_BLOCK_SIZE.
void aesCtr(u8 slot, const u8 ctr[AES_BLOCK_SIZE], u32 block, void *data, u32 size);
void aesSetKeyY(u8 slot, const u8 key[AES_BLOCK_SIZE]);
