/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATK_PROTOCOL_H
#define ATK_PROTOCOL_H

#ifdef __KERNEL__
#include <linux/kernel.h>
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

/* Each exact USB VID/PID in atk_devices selects one transport. */
enum atk_transport {
	ATK_A9_USB	= 1 << 0,
	ATK_F1_V2_USB	= 1 << 1,
	ATK_DONGLE_8K	= 1 << 2,
	VXE_R1_USB	= 1 << 3,
	VXE_R1_BEKEN	= 1 << 4,
	VXE_R1_NORDIC	= 1 << 5,
};

#define ATK_RECEIVERS (ATK_DONGLE_8K | VXE_R1_BEKEN | VXE_R1_NORDIC)

#define ATK_REPORT_ID	0x08
#define ATK_SIZE	17
#define ATK_IDENTITY	0x10
#define ATK_LINK	0x03
#define ATK_POWER	0x04
#define ATK_EVENT	0x0a
#define ATK_EVENT_POWER	0x40
#define ATK_SUM		0x55

struct atk_model {
	unsigned int transports;
	u8 cid;
	u8 mid;
	const char *name;
	bool has_voltage;
	bool ignore_power_events; /* Only for documented firmware quirks. */
};

/* CID/MID pairs can collide across product families. */
static const struct atk_model atk_models[] = {
	{ ATK_A9_USB | ATK_DONGLE_8K, 1, 3, "ATK A9 Ultimate", .has_voltage = true },
	/* F1 hardware unverified locally. See ACKNOWLEDGEMENTS.md. */
	{ ATK_F1_V2_USB | ATK_DONGLE_8K, 1, 8, "ATK F1 Ultimate 2.0", .has_voltage = true },
	/* R1 SE+ hardware unverified. Bytes after the charge flag may be padding. */
	{ VXE_R1_USB | VXE_R1_BEKEN | VXE_R1_NORDIC, 2, 32, "VXE R1 SE+", .has_voltage = false },
};

static inline const struct atk_model *atk_find_model(enum atk_transport transport,
						     u8 cid, u8 mid)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(atk_models); ++i)
		if ((atk_models[i].transports & transport) &&
		    atk_models[i].cid == cid && atk_models[i].mid == mid)
			return &atk_models[i];
	return NULL;
}

static inline bool atk_valid_frame(const u8 *p, int len, u8 command)
{
	u8 sum = 0;
	int i;

	if (len != ATK_SIZE || p[0] != ATK_REPORT_ID || p[1] != command ||
	    p[2] || p[3] || p[4] || p[5] > 10)
		return false;

	for (i = 0; i < ATK_SIZE; ++i)
		sum += p[i];

	return sum == ATK_SUM;
}

/* A status event carries a bitmask, never a battery sample. */
static inline bool atk_power_event(const u8 *p, int len, const struct atk_model *model)
{
	return atk_valid_frame(p, len, ATK_EVENT) && p[5] >= 1 &&
	       (p[6] & ATK_EVENT_POWER) && (!model || !model->ignore_power_events);
}

static inline bool atk_valid_reply(const u8 *p, int len, u8 command,
				   enum atk_transport transport)
{
	if (!atk_valid_frame(p, len, command))
		return false;
	/* The Beken receiver can include its three RF ID bytes in the length. */
	if (command == ATK_LINK)
		return p[6] <= 1 && (p[5] == 1 ||
				    (transport == VXE_R1_BEKEN && p[5] == 4));
	if (p[5] < 2)
		return false;
	if (command == ATK_POWER)
		return p[6] <= 100 && p[7] <= 1;
	return command == ATK_IDENTITY;
}

/* Compx reports length 2 but includes big-endian mV in the next two
 * checksum-protected bytes. Do not report missing or implausible readings.
 */
static inline int atk_voltage_uv(const u8 *payload)
{
	int mv = (payload[2] << 8) | payload[3];

	return mv >= 2000 && mv <= 5000 ? mv * 1000 : 0;
}

/* Zero denotes an unavailable sample. Compare against the last notification
 * so small changes accumulate without losing precision on direct reads.
 */
static inline bool atk_voltage_changed(int notified_uv, int sample_uv)
{
	int delta = sample_uv - notified_uv;

	return !notified_uv != !sample_uv || delta >= 25000 || delta <= -25000;
}

#endif
