/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ATK_POLL_H
#define ATK_POLL_H

/* The clock and the deadline are unsigned jiffies. All intervals are much
 * shorter than half the counter range, including on 32-bit machines.
 */
static inline unsigned long atk_idle_delay(unsigned long now, unsigned long battery_at,
					   unsigned long link_interval)
{
	unsigned long left = battery_at - now;

	if ((long)left <= 0)
		return 0;
	return left < link_interval ? left : link_interval;
}

#endif
