/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATK_TEST_POWER_EVENT_H
#define ATK_TEST_POWER_EVENT_H

#include <stdint.h>

/* A9 Ultimate, captured on both 373b:11b6 and 373b:11d9. */
static const uint8_t a9_power_event[] = {
	0x08, 0x0a, 0, 0, 0, 0x0a, 0x40, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xf9
};

#endif
