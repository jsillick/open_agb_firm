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

// Command and event formats are based on DSiWifi by Max Thomas (MIT).

#include <string.h>
#include "types.h"
#include "arm11/wifi/ar6k_wmi.h"
#include "arm11/wifi/ar6k_boot.h"
#include "arm11/wifi/ar6k_htc.h"
#include "arm11/wifi/ar6k_sdio.h"


// Commands.
#define CMD_START_SCAN          (0x0007u)
#define CMD_SET_SCAN_PARAMS     (0x0008u)
#define CMD_SET_BSS_FILTER      (0x0009u)
#define CMD_GET_CHANNEL_LIST    (0x000Eu) // Also the ID of the response.
#define CMD_SET_CHANNEL_PARAMS  (0x0011u)
#define CMD_EXTENSION           (0x002Eu)
#define CMD_SET_HEARTBEAT       (0x0047u)

// Extension commands.
#define EXT_DBGLOG_CONFIG       (0x2009u)

// Events.
#define EVENT_READY             (0x1001u)
#define EVENT_BSS_INFO          (0x1004u)
#define EVENT_REG_DOMAIN        (0x1006u)
#define EVENT_SCAN_COMPLETE     (0x100Au)

#define BSS_FILTER_NONE         (0u)
#define BSS_FILTER_ALL          (1u)

#define MAX_CHANNELS            (32u)
#define LISTEN_TIME_MS          (120u) // Most APs send a beacon every ~102 ms.

#define CHIP_RAM_START          (0x520000u)
#define CHIP_RAM_END            (0x540000u)

// Beacon contents.
#define CAP_PRIVACY             (1u<<4)
#define IE_SSID                 (0u)
#define IE_RSN                  (48u)
#define IE_VENDOR               (221u)

typedef struct
{
	u16 channel;
	u8 frameType;
	u8 snr;
	s16 rssi;
	u8 bssid[6];
	u32 ieMask;
	// Beacon or probe response body.
	u8 timestamp[8];
	u16 interval;
	u16 capability;
	u8 elements[];
} __attribute__((packed)) BssInfo;
static_assert(sizeof(BssInfo) == 28, "Error: BssInfo has the wrong size!");

typedef struct
{
	u16 fgStartPeriod;   // In seconds. 0xFFFF = disabled.
	u16 fgEndPeriod;
	u16 bgPeriod;
	u16 maxActiveTime;   // In ms.
	u16 passiveTime;     // In ms.
	u8 shortScanRatio;
	u8 flags;            // Bit 0: Scan on connect. Bit 2 (active scan) is off so we only listen.
	u16 minActiveTime;
	u16 maxActivePerSsid;
	u32 maxDfsActiveTime;
} ScanParams;
static_assert(sizeof(ScanParams) == 20, "Error: ScanParams has the wrong size!");

typedef struct
{
	u8 reserved;
	u8 scanParam;
	u8 phyMode;          // 3 = 802.11a/b/g.
	u8 numChannels;
	u16 channel;
} ChannelParams;
static_assert(sizeof(ChannelParams) == 6, "Error: ChannelParams has the wrong size!");

typedef struct
{
	u32 forceFgScan;
	u32 isLegacy;
	u32 homeDwellTime;   // In ms.
	u32 forceScanInterval;
	u8 scanType;
	u8 numChannels;      // 0 = use the channel params.
	u16 channel;
} StartScan;
static_assert(sizeof(StartScan) == 20, "Error: StartScan has the wrong size!");

#define TRY(expr)  do {const u32 tryRes = (expr); if(tryRes != 0) return tryRes;} while(0)


static u8 g_mac[6] = {0};
static u16 g_lastEvent = 0;



static u32 sendCmd(const u16 id, const void *const data, const u32 size)
{
	return AR6K_htcSend(AR6K_htcGetEndpoint(AR6K_SVC_WMI), &id, 2, data, size);
}

// Returns the next event. Packets from other endpoints are dropped.
static u32 nextEvent(u16 *const id, const u8 **const data, u32 *const size, const u32 timeoutMs)
{
	Ar6kPacket packet;
	do
	{
		TRY(AR6K_htcReceive(&packet, timeoutMs));
	} while(packet.endpoint != AR6K_htcGetEndpoint(AR6K_SVC_WMI) || packet.size < 2);

	*id   = *(const u16*)packet.data;
	*data = packet.data + 2;
	*size = packet.size - 2;
	g_lastEvent = *id;

	return 0;
}

// Drops all other events. The limit prevents an endless loop if it never comes.
static u32 waitEvent(const u16 id, const u8 **const data, u32 *const size)
{
	for(u32 i = 0; i < 100; i++)
	{
		u16 curId;
		TRY(nextEvent(&curId, data, size, 2000));
		if(curId == id) return 0;
	}

	return AR6K_ERR_TIMEOUT;
}

u32 AR6K_wmiStart(void)
{
	const u8 *data;
	u32 size;
	g_lastEvent = 0;
	TRY(waitEvent(EVENT_READY, &data, &size));
	if(size < sizeof(g_mac)) return AR6K_ERR_PROTOCOL;
	memcpy(g_mac, data, sizeof(g_mac));

	TRY(waitEvent(EVENT_REG_DOMAIN, &data, &size));

	// Tell the firmware our protocol version. Without this it doesn't accept all commands.
	u32 appArea;
	TRY(AR6K_diagRead32(AR6K_HOST_INTEREST, &appArea));
	if(appArea < CHIP_RAM_START || appArea >= CHIP_RAM_END) return AR6K_ERR_PROTOCOL;
	TRY(AR6K_diagWrite32(appArea, 3));

	const u32 dbgLogOff[3] = {EXT_DBGLOG_CONFIG, 0xFFFFFFFFu, 0};
	TRY(sendCmd(CMD_EXTENSION, dbgLogOff, sizeof(dbgLogOff)));

	const u32 heartbeat = 0;
	return sendCmd(CMD_SET_HEARTBEAT, &heartbeat, sizeof(heartbeat));
}

const u8* AR6K_wmiGetMac(void)
{
	return g_mac;
}

u16 AR6K_wmiGetLastEvent(void)
{
	return g_lastEvent;
}

static u32 setBssFilter(const u8 filter)
{
	const u32 params[2] = {filter, 0};
	return sendCmd(CMD_SET_BSS_FILTER, params, sizeof(params));
}

static void parseBssInfo(const u8 *const data, const u32 size, Ar6kAp *const ap)
{
	const BssInfo *const info = (const BssInfo*)data;
	memset(ap, 0, sizeof(Ar6kAp));
	memcpy(ap->bssid, info->bssid, 6);
	ap->channel  = info->channel;
	ap->snr      = info->snr;
	ap->security = (info->capability & CAP_PRIVACY ? AR6K_SEC_WEP : AR6K_SEC_OPEN);

	const u8 *ie = info->elements;
	u32 left = size - sizeof(BssInfo);
	while(left >= 2)
	{
		const u32 ieSize = ie[1];
		const u8 *const ieData = ie + 2;
		if(ieSize > left - 2) break;

		static const u8 wpaId[4] = {0x00, 0x50, 0xF2, 0x01};
		if(ie[0] == IE_SSID && ieSize < sizeof(ap->ssid))
		{
			memcpy(ap->ssid, ieData, ieSize);
			ap->ssid[ieSize] = '\0';
		}
		else if(ie[0] == IE_RSN)
		{
			ap->security = AR6K_SEC_WPA2;
		}
		else if(ie[0] == IE_VENDOR && ieSize >= 4 && memcmp(ieData, wpaId, 4) == 0 && ap->security != AR6K_SEC_WPA2)
		{
			ap->security = AR6K_SEC_WPA;
		}

		ie   += 2 + ieSize;
		left -= 2 + ieSize;
	}
}

static void addAp(Ar6kAp *const aps, const u32 maxAps, u32 *const numAps, const Ar6kAp *const ap)
{
	for(u32 i = 0; i < *numAps; i++)
	{
		if(memcmp(aps[i].bssid, ap->bssid, 6) == 0)
		{
			// Beacons can be picked up on neighboring channels. Keep the strongest.
			if(ap->snr > aps[i].snr) aps[i] = *ap;
			return;
		}
	}

	if(*numAps < maxAps) aps[(*numAps)++] = *ap;
}

static u32 scanChannel(const u16 channel, Ar6kAp *const aps, const u32 maxAps, u32 *const numAps)
{
	const ChannelParams channelParams = {0, 0, 3, 1, channel};
	TRY(sendCmd(CMD_SET_CHANNEL_PARAMS, &channelParams, sizeof(channelParams)));

	const ScanParams scanParams = {0xFFFF, 0xFFFF, 0xFFFF, 20, LISTEN_TIME_MS, 3, 1, 0, 0, 0};
	TRY(sendCmd(CMD_SET_SCAN_PARAMS, &scanParams, sizeof(scanParams)));

	// The filter is reset after each scan.
	TRY(setBssFilter(BSS_FILTER_ALL));

	const StartScan startScan = {0, 0, 20, 0, 0, 0, 0};
	TRY(sendCmd(CMD_START_SCAN, &startScan, sizeof(startScan)));

	for(u32 i = 0; i < 500; i++)
	{
		u16 id;
		const u8 *data;
		u32 size;
		TRY(nextEvent(&id, &data, &size, 2000));

		if(id == EVENT_SCAN_COMPLETE) return 0;
		if(id == EVENT_BSS_INFO && size >= sizeof(BssInfo))
		{
			Ar6kAp ap;
			parseBssInfo(data, size, &ap);
			addAp(aps, maxAps, numAps, &ap);
		}
	}

	return AR6K_ERR_TIMEOUT;
}

u32 AR6K_wmiScan(Ar6kAp *const aps, u32 *const numAps)
{
	const u32 maxAps = *numAps;
	*numAps = 0;

	// Reserved, number of channels, channels (2 each).
	const u8 *data;
	u32 size;
	TRY(sendCmd(CMD_GET_CHANNEL_LIST, NULL, 0));
	TRY(waitEvent(CMD_GET_CHANNEL_LIST, &data, &size));
	if(size < 2 || data[1] == 0 || data[1] > MAX_CHANNELS || size < 2u + data[1] * 2u) return AR6K_ERR_PROTOCOL;

	// The packet buffer gets reused so copy the list.
	u16 channels[MAX_CHANNELS];
	const u32 numChannels = data[1];
	memcpy(channels, data + 2, numChannels * 2);

	for(u32 i = 0; i < numChannels; i++) TRY(scanChannel(channels[i], aps, maxAps, numAps));

	return setBssFilter(BSS_FILTER_NONE);
}
