// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the pointer sibling and battery readers while the vendor HID
 * interface is repeatedly removed with a query in flight. Guest only.
 */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../atk-protocol.h"
#include "../power-event.h"

#define DRIVER "/sys/bus/hid/drivers/hid-atk/"

static atomic_bool stop;
static atomic_uint motions, reads, capacity;

/* Enumeration latency and device numbers can change between attachments. */
static char *wait_path(const char *pattern)
{
	for (int i = 0; i < 500; i++) {
		glob_t paths = { 0 };
		int rc = glob(pattern, 0, NULL, &paths);

		if (!rc) {
			assert(paths.gl_pathc == 1);
			char *path = strdup(paths.gl_pathv[0]);

			assert(path);
			globfree(&paths);
			return path;
		}
		assert(rc == GLOB_NOMATCH);
		globfree(&paths);
		usleep(10000);
	}
	fprintf(stderr, "Missing device: %s\n", pattern);
	exit(1);
}

static void pin_cpu(int cpu)
{
	cpu_set_t set;

	CPU_ZERO(&set);
	CPU_SET(cpu, &set);
	assert(!sched_setaffinity(0, sizeof(set), &set));
}

/* Wait for the gadget's final write completion before shutting down its UDC. */
static void drain_gadget(int fd)
{
	struct pollfd out = { .fd = fd, .events = POLLOUT };

	assert(poll(&out, 1, 3000) == 1 && (out.revents & POLLOUT));
}

static void *move_pointer(void *arg)
{
	const u8 motion[] = { 0, 1, 0 };
	int mouse = open("/dev/hidg0", O_WRONLY);
	struct pollfd input = { .fd = open(arg, O_RDONLY), .events = POLLIN };
	struct input_event event;

	assert(mouse >= 0 && input.fd >= 0);
	pin_cpu(1);
	while (!stop) {
		assert(write(mouse, motion, sizeof(motion)) == sizeof(motion));
		do {
			assert(poll(&input, 1, 3000) == 1);
			assert(read(input.fd, &event, sizeof(event)) == sizeof(event));
		} while (event.type == EV_SYN);
		assert(event.type == EV_REL && event.code == REL_X && event.value == 1);
		motions++;
	}
	drain_gadget(mouse);
	close(mouse);
	close(input.fd);
	return NULL;
}

static void *read_capacity(void *arg)
{
	while (!stop) {
		char buf[16] = { 0 };
		int fd = open(arg, O_RDONLY);
		ssize_t n = fd < 0 ? -1 : read(fd, buf, sizeof(buf) - 1);

		/* A sysfs file can disappear between open and read. */
		if (n < 0) {
			assert(errno == ENOENT || errno == ENODEV || errno == EAGAIN);
		} else {
			assert(n == 3 && buf[2] == '\n');
			capacity = atoi(buf);
			reads++;
		}
		if (fd >= 0)
			close(fd);
		usleep(1000);
	}
	return NULL;
}

/* Withhold the selected reply until the driver cancels the request. */
static bool exchange(int fd, u8 cmd, u8 pending, u8 a, u8 b)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	u8 request[ATK_SIZE];
	u8 expected[ATK_SIZE] = { ATK_REPORT_ID, cmd, [16] = ATK_SUM - ATK_REPORT_ID - cmd };
	u8 reply[ATK_SIZE] = { ATK_REPORT_ID, cmd, 0, 0, 0, cmd == ATK_LINK ? 1 : 2, a, b };

	assert(poll(&pfd, 1, 5000) == 1);
	assert(read(fd, request, sizeof(request)) == sizeof(request));
	assert(!memcmp(request, expected, sizeof(expected)));
	if (cmd == pending)
		return false;
	reply[16] = ATK_SUM;
	for (int i = 0; i < 16; i++)
		reply[16] -= reply[i];
	assert(write(fd, reply, sizeof(reply)) == sizeof(reply));
	return true;
}

static void sample(int fd, u8 pending, u8 percent)
{
	if (exchange(fd, ATK_LINK, pending, 1, 0) &&
	    exchange(fd, ATK_IDENTITY, pending, 1, 3))
		exchange(fd, ATK_POWER, pending, percent, 0);
}

static void set_binding(const char *path, const char *name)
{
	int fd = open(path, O_WRONLY);

	assert(fd >= 0);
	assert(write(fd, name, strlen(name)) == (ssize_t)strlen(name));
	close(fd);
}

int main(void)
{
	const u8 pending[] = { ATK_LINK, ATK_IDENTITY, ATK_POWER };
	char *vendor = wait_path("/sys/bus/usb/devices/*:1.1/0003:373B:11D9.*");
	const char *name = strrchr(vendor, '/') + 1;
	char *input = wait_path("/dev/input/event*");
	int fd = open("/dev/hidg1", O_RDWR);
	pthread_t pointer, reader;
	char *path;

	assert(fd >= 0);
	assert(asprintf(&path, "/sys/class/power_supply/atk-%s-battery/capacity", name) > 0);
	assert(!pthread_create(&reader, NULL, read_capacity, path));
	assert(!pthread_create(&pointer, NULL, move_pointer, input));
	pin_cpu(0);
	for (size_t i = 0; i <= ARRAY_SIZE(pending); i++) {
		unsigned int before = motions;

		/* A new value proves the reader follows the recreated battery. */
		sample(fd, 0, 65 + i);
		for (int j = 0; j < 300 && (capacity != 65 + i || motions == before); j++)
			usleep(10000);
		assert(capacity == 65 + i && motions > before);
		if (i == ARRAY_SIZE(pending))
			break;

		assert(write(fd, a9_power_event, ATK_SIZE) == ATK_SIZE);
		sample(fd, pending[i], 0);
		set_binding(DRIVER "unbind", name);
		assert(access(path, F_OK) == -1 && errno == ENOENT);
		before = motions;
		for (int j = 0; j < 300 && motions == before; j++)
			usleep(10000);
		assert(motions > before);
		set_binding(DRIVER "bind", name);
	}
	stop = true;
	assert(!pthread_join(pointer, NULL));
	assert(!pthread_join(reader, NULL));
	drain_gadget(fd);
	printf("ATK: %u pointer events, %u capacity reads, three vendor rebinds\n",
	       motions, reads);
	free(path);
	free(input);
	free(vendor);
	close(fd);
	return 0;
}
