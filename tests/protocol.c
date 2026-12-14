// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../atk-protocol.h"

static void checksum(u8 *p)
{
	u8 sum = 0;

	for (int i = 0; i < ATK_SIZE - 1; ++i)
		sum += p[i];
	p[ATK_SIZE - 1] = ATK_SUM - sum;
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
	assert(atk_valid_reply(link, ATK_SIZE, ATK_LINK));
	link[6] = 0;
	checksum(link);
	assert(atk_valid_reply(link, ATK_SIZE, ATK_LINK));
	link[6] = 2;
	checksum(link);
	assert(!atk_valid_reply(link, ATK_SIZE, ATK_LINK));
	link[5] = 0;
	checksum(link);
	assert(!atk_valid_reply(link, ATK_SIZE, ATK_LINK));

	assert(atk_voltage_uv(wired + 6) == 4154000);
	assert(atk_voltage_uv(power + 6) == 4017000);
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0, 0 }));
	assert(!atk_voltage_uv((u8[]){ 0, 0, 0xff, 0xff }));
	assert(atk_valid_reply(id, sizeof(id), ATK_IDENTITY));
	assert(!strcmp(atk_find_model(ATK_RECEIVER_PID, id[6], id[7])->name, "ATK A9 Ultimate"));
	assert(!atk_find_model(ATK_RECEIVER_PID, 0xff, 0xff));
	assert(!atk_find_model(ATK_RECEIVER_PID, 1, 0xff));
	/* Synthetic F1 identity. USB product and CID/MID must agree. */
	assert(!strcmp(atk_find_model(0x11d9, 1, 8)->name, "ATK F1 Ultimate 2.0"));
	assert(!atk_find_model(0x11b6, 1, 8));
	assert(!atk_find_model(0x11e4, 1, 3));
	assert(!atk_find_model(0x129e, 1, 8));
	assert(!atk_find_model(0x11d9, 2, 8));
	for (size_t i = 0; i < ARRAY_SIZE(atk_models); ++i) {
		const struct atk_model *m = &atk_models[i];

		assert(atk_find_model(ATK_RECEIVER_PID, m->cid, m->mid) == m);
		assert(atk_find_model(m->wired_pid, m->cid, m->mid) == m);
	}

	assert(atk_valid_reply(wired, sizeof(wired), ATK_POWER));
	assert(wired[6] == 80 && wired[7] == 1);
	assert(atk_valid_reply(power, sizeof(power), ATK_POWER));
	assert(power[6] == 65 && power[7] == 0);
	assert(!atk_valid_reply(power, ATK_SIZE, ATK_IDENTITY));
	for (int i = 0; i < ATK_SIZE; ++i) {
		assert(!atk_valid_reply(power, i, ATK_POWER));
		power[i] ^= 1;
		assert(!atk_valid_reply(power, ATK_SIZE, ATK_POWER));
		power[i] ^= 1;
	}
	assert(!atk_valid_reply(power, ATK_SIZE + 1, ATK_POWER));
	for (int i = 0; i <= 255; ++i) {
		power[6] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER) == (i <= 100));
	}
	power[6] = 70;
	for (int i = 0; i <= 255; ++i) {
		power[7] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER) == (i <= 1));
	}
	power[7] = 1;
	for (int i = 0; i <= 255; ++i) {
		power[5] = i;
		checksum(power);
		assert(atk_valid_reply(power, ATK_SIZE, ATK_POWER) ==
		       (i >= 2 && i <= 10));
	}
	puts("ATK protocol tests passed");
	return 0;
}
