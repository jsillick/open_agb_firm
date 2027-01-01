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


// Reads files from a FAT16 or FAT32 partition and can't write anything. The FatFs of libn3ds only knows the SD card.

// Returns false on errors. buf is aligned to 4 bytes.
typedef bool (*FatReadFunc)(u32 sector, u32 count, void *buf);

typedef struct
{
	FatReadFunc read;
	u32 fatStart;        // Everything in sectors from the start of the disk.
	u32 rootStart;       // FAT16.
	u32 rootSectors;
	u32 rootCluster;     // FAT32.
	u32 dataStart;
	u32 clusterSectors;
	u32 clusters;
	bool is32;
	u32 fatSector;       // The one in fat.
	alignas(4) u8 fat[512];
	alignas(4) u8 dir[512];
} FatVolume;

typedef struct
{
	u32 cluster;         // 0: The root directory or an empty file.
	u32 size;
	bool isDir;
} FatEntry;

typedef bool (*FatMatchFunc)(const char *name, const void *arg);

bool fatMount(FatVolume *v, FatReadFunc read, u32 start, u32 sectors);
// Case doesn't matter. Only works for names with up to 12 ASCII characters. Path: Without a "/" at the start.
bool fatOpen(FatVolume *v, const char *path, FatEntry *out);
// The first entry that match() accepts. Names are in lower case.
bool fatFind(FatVolume *v, const FatEntry *dir, FatMatchFunc match, const void *arg, FatEntry *out);
// The whole file. Returns its size or 0. Needs room for full sectors.
u32 fatRead(FatVolume *v, const FatEntry *file, void *buf, u32 maxSize);
