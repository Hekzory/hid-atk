// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "../atk-poll.h"
#include "../atk-protocol.h"
#include "power-event.h"

static void check_idle_deadlines(void)
{
	const unsigned long starts[] = { 0, 123456, ULONG_MAX - 180,
					 ULONG_MAX - 179, ULONG_MAX - 60, ULONG_MAX };

	for (size_t i = 0; i < ARRAY_SIZE(starts); i++) {
		unsigned long start = starts[i];
		unsigned long battery = start + 180;

		/* Include timer jitter, late replies, resume and counter wrap. */
		for (unsigned long t = 0; t <= 360; ++t) {
			unsigned long expected = t >= 180 ? 0 : t >= 120 ? 180 - t : 60;

			assert(atk_idle_delay(start + t, battery, 60) == expected);
		}
	}
}

static void checksum(u8 *p)
{
	u8 sum = 0;

	for (int i = 0; i < ATK_SIZE - 1; ++i)
		sum += p[i];
	p[ATK_SIZE - 1] = ATK_SUM - sum;
}

static void check_events(void)
{
	const struct atk_model quirk = { .ignore_power_events = true };
	u8 event[ATK_SIZE];

	assert(sizeof(a9_power_event) == sizeof(event));
	memcpy(event, a9_power_event, sizeof(event));
	assert(atk_power_event(event, ATK_SIZE, NULL));
	assert(!atk_power_event(event, ATK_SIZE, &quirk));
	for (size_t i = 0; i < ARRAY_SIZE(atk_models); ++i)
		assert(atk_power_event(event, ATK_SIZE, &atk_models[i]) ==
		       !atk_models[i].ignore_power_events);
	assert(!atk_valid_reply(event, ATK_SIZE, ATK_POWER, ATK_A9_USB));
	assert(!atk_valid_reply(event, ATK_SIZE, ATK_IDENTITY, ATK_A9_USB));
	assert(!atk_valid_reply(event, ATK_SIZE, ATK_LINK, ATK_DONGLE_8K));
	for (int i = 0; i < ATK_SIZE; ++i) {
		assert(!atk_power_event(event, i, NULL));
		event[i] ^= 1;
		assert(!atk_power_event(event, ATK_SIZE, NULL));
		event[i] ^= 1;
	}
	assert(!atk_power_event(event, ATK_SIZE + 1, NULL));
	for (int i = 0; i < 5; ++i) {
		event[i] ^= 1;
		checksum(event);
		assert(!atk_power_event(event, ATK_SIZE, NULL));
		event[i] ^= 1;
	}
	for (int i = 0; i <= 255; ++i) {
		event[5] = i;
		checksum(event);
		assert(atk_power_event(event, ATK_SIZE, NULL) == (i >= 1 && i <= 10));
	}
	event[5] = 10;
	for (int i = 0; i <= 255; ++i) {
		event[6] = i;
		checksum(event);
		assert(atk_power_event(event, ATK_SIZE, NULL) == !!(i & 0x40));
	}
}

/* Synthetic frames with the identity and charge bytes reported by OpenMouse. */
static void check_r1(void)
{
	const enum atk_transport r1[] = { VXE_R1_USB, VXE_R1_BEKEN, VXE_R1_NORDIC };
	u8 id[ATK_SIZE] = { 8, 0x10, 0, 0, 0, 2, 2, 32 };
	u8 power[ATK_SIZE] = { 8, 4, 0, 0, 0, 2, 0x5f, 1 };
	u8 link[ATK_SIZE] = { 8, 3, 0, 0, 0, 4, 1, 0xaa, 0xbb, 0xcc };

	checksum(id);
	checksum(power);
	for (size_t i = 0; i < ARRAY_SIZE(r1); ++i) {
		const struct atk_model *model = atk_find_model(r1[i], id[6], id[7]);

		assert(atk_valid_reply(id, sizeof(id), ATK_IDENTITY, r1[i]));
		assert(model && !strcmp(model->name, "VXE R1 SE+"));
		assert(!model->has_voltage);
		assert(atk_valid_reply(power, sizeof(power), ATK_POWER, r1[i]));
		assert(!atk_find_model(r1[i], 1, 3));
		assert(!atk_find_model(r1[i], 1, 8));
		assert(!atk_find_model(r1[i], 2, 29));
		assert(!atk_find_model(r1[i], 2, 31));
		assert(!atk_find_model(r1[i], 2, 116));
	}
	assert(!atk_find_model(ATK_DONGLE_8K, 2, 32));
	assert(!atk_find_model(ATK_A9_USB, 2, 32));
	assert(!atk_find_model(ATK_F1_V2_USB, 2, 32));
	for (int len = 0; len <= 10; ++len) {
		link[5] = len;
		checksum(link);
		assert(atk_valid_reply(link, sizeof(link), ATK_LINK, VXE_R1_BEKEN) ==
		       (len == 1 || len == 4));
		assert(atk_valid_reply(link, sizeof(link), ATK_LINK, VXE_R1_NORDIC) ==
		       (len == 1));
		assert(atk_valid_reply(link, sizeof(link), ATK_LINK, ATK_DONGLE_8K) ==
		       (len == 1));
	}
}

int main(void)
{
	/* Replies captured on an A9 Ultimate. Both transports report CID/MID 1,3. */
	const u8 id[] = {
		8, 0x10, 0, 0, 0, 3, 1, 3, 0x51, 0, 0, 0, 0, 0, 0, 0, 0xe5
	};
	const u8 wired[] = {
		8, 4, 0, 0, 0, 2, 0x50, 1, 0x10, 0x3a, 0, 0, 0, 0, 0, 0, 0xac
	};
	u8 power[] = {
		8, 4, 0, 0, 0, 2, 0x41, 0, 0x0f, 0xb1, 0, 0, 0, 0, 0, 0, 0x46
	};

	u8 link[ATK_SIZE] = { 8, 3, 0, 0, 0, 1, 1 };

	checksum(link);
	assert(atk_valid_reply(link, ATK_SIZE, ATK_LINK, ATK_DONGLE_8K));
	link[6] = 0;
	checksum(link);
	assert(atk_valid_reply(link, ATK_SIZE, ATK_LINK, ATK_DONGLE_8K));
	link[6] = 2;
	checksum(link);
	assert(!atk_valid_reply(link, ATK_SIZE, ATK_LINK, ATK_DONGLE_8K));
	link[5] = 0;
	checksum(link);
	assert(!atk_valid_reply(link, ATK_SIZE, ATK_LINK, ATK_DONGLE_8K));

	assert(atk_voltage_uv(wired + 6) == 4154000);
	assert(atk_voltage_uv(power + 6) == 4017000);
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0, 0 }));
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0xff, 0xff }));
	/* Inclusive 2000-5000 mV range and its nearest rejected readings. */
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0x07, 0xcf }));
	assert(atk_voltage_uv((u8[]){ 0, 0, 0x07, 0xd0 }) == 2000000);
	assert(atk_voltage_uv((u8[]){ 0, 0, 0x13, 0x88 }) == 5000000);
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0x13, 0x89 }));
	assert(!atk_voltage_changed(0, 0));
	assert(atk_voltage_changed(0, 4017000));
	assert(atk_voltage_changed(4017000, 0));
	assert(!atk_voltage_changed(4017000, 4041999));
	assert(!atk_voltage_changed(4017000, 3992001));
	assert(atk_voltage_changed(4017000, 4042000));
	assert(atk_voltage_changed(4017000, 3992000));
	assert(atk_valid_reply(id, sizeof(id), ATK_IDENTITY, ATK_DONGLE_8K));
	assert(!strcmp(atk_find_model(ATK_DONGLE_8K, id[6], id[7])->name, "ATK A9 Ultimate"));
	assert(!atk_find_model(ATK_DONGLE_8K, 0xff, 0xff));
	assert(!atk_find_model(ATK_DONGLE_8K, 1, 0xff));
	/* Synthetic F1 identity. USB product and CID/MID must agree. */
	assert(!strcmp(atk_find_model(ATK_DONGLE_8K, 1, 8)->name, "ATK F1 Ultimate 2.0"));
	assert(!atk_find_model(ATK_A9_USB, 1, 8));
	assert(!atk_find_model(ATK_F1_V2_USB, 1, 3));
	assert(!atk_find_model(0, 1, 8));
	assert(!atk_find_model(ATK_DONGLE_8K, 2, 8));
	assert(atk_find_model(ATK_A9_USB, 1, 3)->has_voltage);
	assert(atk_find_model(ATK_F1_V2_USB, 1, 8)->has_voltage);
	check_r1();
	check_events();
	check_idle_deadlines();

	assert(atk_valid_reply(wired, sizeof(wired), ATK_POWER, ATK_A9_USB));
	assert(wired[6] == 80 && wired[7] == 1);
	assert(atk_valid_reply(power, sizeof(power), ATK_POWER, ATK_DONGLE_8K));
	assert(power[6] == 65 && power[7] == 0);
	assert(!atk_valid_reply(power, ATK_SIZE, ATK_IDENTITY, ATK_DONGLE_8K));
	for (int i = 0; i < ATK_SIZE; ++i) {
		assert(!atk_valid_reply(power, i, ATK_POWER, ATK_DONGLE_8K));
		power[i] ^= 1;
		assert(!atk_valid_reply(power, ATK_SIZE, ATK_POWER, ATK_DONGLE_8K));
		power[i] ^= 1;
	}
	assert(!atk_valid_reply(power, ATK_SIZE + 1, ATK_POWER, ATK_DONGLE_8K));
	for (int i = 0; i <= 255; ++i) {
		power[6] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER, ATK_DONGLE_8K) == (i <= 100));
	}
	power[6] = 70;
	for (int i = 0; i <= 255; ++i) {
		power[7] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER, ATK_DONGLE_8K) == (i <= 1));
	}
	power[7] = 1;
	for (int i = 0; i <= 255; ++i) {
		power[5] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER, ATK_DONGLE_8K) ==
		       (i >= 2 && i <= 10));
	}
	puts("ATK protocol tests passed");
	return 0;
}
