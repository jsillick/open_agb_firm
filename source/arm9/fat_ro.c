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

#include <string.h>
#include "types.h"
#include "arm9/fat_ro.h"


#define SECTOR_SIZE  (512u)
#define DIR_ENTRY    (32u)
#define ATTR_VOLUME  (1u<<3)
#define ATTR_DIR     (1u<<4)
#define NO_SECTOR    (0xFFFFFFFFu)
#define MAX_NAME     (12u) // 8.3



static u32 get16(const u8 *const p)
{
	return p[0] | (u32)p[1]<<8;
}

static u32 get32(const u8 *const p)
{
	return get16(p) | get16(p + 2)<<16;
}

static char toLower(const char c)
{
	return (c >= 'A' && c <= 'Z' ? c + 32 : c);
}

bool fatMount(FatVolume *const v, const FatReadFunc read, const u32 start, const u32 sectors)
{
	v->read      = read;
	v->fatSector = NO_SECTOR;
	const u8 *const b = v->dir;
	if(sectors == 0 || start + sectors < start || !read(start, 1, v->dir)) return false;
	if(b[510] != 0x55 || b[511] != 0xAA || get16(b + 11) != SECTOR_SIZE) return false;

	const u32 clusterSectors = b[13];
	const u32 reserved       = get16(b + 14);
	const u32 fats           = b[16];
	const u32 rootSectors    = (get16(b + 17) * DIR_ENTRY + SECTOR_SIZE - 1) / SECTOR_SIZE;
	const u32 total          = (get16(b + 19) != 0 ? get16(b + 19) : get32(b + 32));
	const u32 fatSectors     = (get16(b + 22) != 0 ? get16(b + 22) : get32(b + 36));
	if(clusterSectors == 0 || (clusterSectors & (clusterSectors - 1)) != 0 || reserved == 0 || fats == 0 || fats > 2 ||
	   total > sectors || fatSectors == 0 || fatSectors > total / fats) return false;

	const u32 before = reserved + fats * fatSectors + rootSectors;
	if(before >= total) return false;
	const u32 clusters = (total - before) / clusterSectors;
	if(clusters < 4085) return false; // FAT12.

	v->is32           = clusters >= 65525;
	v->fatStart       = start + reserved;
	v->rootStart      = start + reserved + fats * fatSectors;
	v->rootSectors    = rootSectors;
	v->rootCluster    = (v->is32 ? get32(b + 44) : 0);
	v->dataStart      = start + before;
	v->clusterSectors = clusterSectors;
	v->clusters       = clusters;

	// The FAT must be big enough for all of them, and only FAT16 has a separate root directory.
	if((clusters + 2 + (v->is32 ? 127 : 255)) / (v->is32 ? 128 : 256) > fatSectors) return false;
	return (v->is32 ? rootSectors == 0 : rootSectors != 0);
}

static bool isCluster(const FatVolume *const v, const u32 cluster)
{
	return cluster >= 2 && cluster - 2 < v->clusters;
}

static u32 clusterSector(const FatVolume *const v, const u32 cluster)
{
	return v->dataStart + (cluster - 2) * v->clusterSectors;
}

// Returns something that isn't a cluster at the end and on errors.
static u32 nextCluster(FatVolume *const v, const u32 cluster)
{
	const u32 perSector = (v->is32 ? 128 : 256);
	const u32 sector = v->fatStart + cluster / perSector;
	if(sector != v->fatSector)
	{
		v->fatSector = NO_SECTOR;
		if(!v->read(sector, 1, v->fat)) return 0;
		v->fatSector = sector;
	}

	const u32 i = cluster % perSector;
	return (v->is32 ? get32(&v->fat[i * 4]) & 0x0FFFFFFFu : get16(&v->fat[i * 2]));
}

static void getShortName(const u8 *const e, char name[MAX_NAME + 1])
{
	u32 n = 0;
	for(u32 i = 0; i < 8 && e[i] != ' '; i++) name[n++] = toLower(e[i]);
	if(e[8] != ' ') name[n++] = '.';
	for(u32 i = 8; i < 11 && e[i] != ' '; i++) name[n++] = toLower(e[i]);
	name[n] = '\0';
}

static u8 shortNameSum(const u8 *const e)
{
	u8 sum = 0;
	for(u32 i = 0; i < 11; i++) sum = (u8)((sum>>1 | sum<<7) + e[i]);
	return sum;
}

// A long name that fits in one entry. Longer ones are never what we are looking for.
static bool getLongName(const u8 *const e, char name[MAX_NAME + 1])
{
	static const u8 offsets[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
	if(e[0] != 0x41) return false; // The last one and the first one.

	for(u32 i = 0; i < 13; i++)
	{
		const u32 c = get16(&e[offsets[i]]);
		if(c == 0)
		{
			name[i] = '\0';
			return i != 0;
		}
		if(c >= 0x80 || i == MAX_NAME) return false;
		name[i] = toLower((char)c);
	}
	return false;
}

bool fatFind(FatVolume *const v, const FatEntry *const dir, const FatMatchFunc match, const void *const arg, FatEntry *const out)
{
	if(!dir->isDir) return false;

	const bool fixedRoot = dir->cluster == 0 && !v->is32;
	u32 cluster = (dir->cluster == 0 ? v->rootCluster : dir->cluster);
	char longName[MAX_NAME + 1];
	bool hasLong = false;
	u8 sum = 0;
	for(u32 i = 0; i <= v->clusters; i++) // Damaged ones could be endless.
	{
		if(!fixedRoot && !isCluster(v, cluster)) return false;
		const u32 start = (fixedRoot ? v->rootStart : clusterSector(v, cluster));
		const u32 sectors = (fixedRoot ? v->rootSectors : v->clusterSectors);
		for(u32 s = 0; s < sectors; s++)
		{
			if(!v->read(start + s, 1, v->dir)) return false;
			for(u32 pos = 0; pos < SECTOR_SIZE; pos += DIR_ENTRY)
			{
				const u8 *const e = &v->dir[pos];
				if(e[0] == 0) return false; // The end.
				if(e[0] == 0xE5)            // Deleted.
				{
					hasLong = false;
					continue;
				}
				if((e[11] & 0x3Fu) == 0x0F)
				{
					hasLong = getLongName(e, longName);
					sum = e[13];
					continue;
				}

				const bool useLong = hasLong && sum == shortNameSum(e);
				hasLong = false;
				if(e[11] & ATTR_VOLUME) continue;

				char name[MAX_NAME + 1];
				getShortName(e, name);
				if(!match(name, arg) && !(useLong && match(longName, arg))) continue;

				out->cluster = get16(e + 26) | (v->is32 ? get16(e + 20)<<16 : 0);
				out->size    = get32(e + 28);
				out->isDir   = (e[11] & ATTR_DIR) != 0;
				return true;
			}
		}
		if(fixedRoot) return false;
		cluster = nextCluster(v, cluster);
	}

	return false;
}

typedef struct
{
	const char *name;
	u32 length;
} PathPart;

static bool matchPart(const char *const name, const void *const arg)
{
	const PathPart *const part = arg;
	for(u32 i = 0; i < part->length; i++) if(name[i] == '\0' || name[i] != toLower(part->name[i])) return false;
	return name[part->length] == '\0';
}

bool fatOpen(FatVolume *const v, const char *path, FatEntry *const out)
{
	FatEntry cur = {0, 0, true};
	while(*path != '\0')
	{
		PathPart part = {path, 0};
		while(path[part.length] != '\0' && path[part.length] != '/') part.length++;
		if(!fatFind(v, &cur, matchPart, &part, out)) return false;

		cur = *out;
		if(cur.isDir && cur.cluster == 0) return false; // Only for "..".
		path += part.length;
		if(*path == '/') path++;
	}

	*out = cur;
	return true;
}

u32 fatRead(FatVolume *const v, const FatEntry *const file, void *const buf, const u32 maxSize)
{
	const u32 size = file->size;
	if(file->isDir || size == 0 || size > maxSize || size > 0xFFFFFE00u) return 0;

	u8 *pos = buf;
	u32 left = (size + SECTOR_SIZE - 1) / SECTOR_SIZE;
	if(left > maxSize / SECTOR_SIZE) return 0;
	u32 cluster = file->cluster;
	while(left != 0)
	{
		if(!isCluster(v, cluster)) return 0;

		// As much as possible at once.
		const u32 first = cluster;
		u32 sectors = 0;
		do
		{
			sectors += v->clusterSectors;
			cluster = (sectors < left ? nextCluster(v, cluster) : 0);
		} while(sectors < left && sectors < 0x8000u && cluster == first + sectors / v->clusterSectors && isCluster(v, cluster));
		if(sectors > left) sectors = left;

		if(!v->read(clusterSector(v, first), sectors, pos)) return 0;
		pos  += sectors * SECTOR_SIZE;
		left -= sectors;
	}

	return size;
}
