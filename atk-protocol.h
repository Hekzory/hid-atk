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

#define ATK_RECEIVER_PID	0x11d9
#define ATK_A9_PID		0x11b6
#define ATK_F1_V2_PID		0x11e4

#define ATK_REPORT_ID	0x08
#define ATK_SIZE	17
#define ATK_IDENTITY	0x10
#define ATK_LINK	0x03
#define ATK_POWER	0x04
#define ATK_SUM		0x55

struct atk_model {
	unsigned int wired_pid;
	u8 cid;
	u8 mid;
	const char *name;
};

/* Compx report 8 on this receiver or the matching wired product only. */
static const struct atk_model atk_models[] = {
	{ ATK_A9_PID, 1, 3, "ATK A9 Ultimate" },
	/* F1 hardware unverified locally. See external captures in README. */
	{ ATK_F1_V2_PID, 1, 8, "ATK F1 Ultimate 2.0" },
};

static inline const struct atk_model *atk_find_model(unsigned int pid, u8 cid, u8 mid)
{
	size_t i;

	for (i = 0; i < ARRAY_SIZE(atk_models); ++i)
		if ((pid == ATK_RECEIVER_PID || pid == atk_models[i].wired_pid) &&
		    atk_models[i].cid == cid && atk_models[i].mid == mid)
			return &atk_models[i];
	return NULL;
}

static inline bool atk_valid_reply(const u8 *p, int len, u8 command)
{
	u8 sum = 0;
	int i;

	if (len != ATK_SIZE || p[0] != ATK_REPORT_ID || p[1] != command ||
	    p[2] || p[3] || p[4] || p[5] > 10)
		return false;

	for (i = 0; i < ATK_SIZE; ++i)
		sum += p[i];

	if (sum != ATK_SUM)
		return false;
	if (command == ATK_LINK)
		return p[5] == 1 && p[6] <= 1;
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

#endif
