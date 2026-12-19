// SPDX-License-Identifier: GPL-2.0-only
/* Guest-only tests for the three interfaces on the 373b:11d9 receiver. */
#define _DEFAULT_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../power-event.h"

/* Static report descriptors captured on the Compx 8K Dongle-L. All input
 * below is synthetic. The vendor interface includes a second mouse (0x0b).
 */
static const uint8_t mouse[] = {
	0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x09, 0x01, 0xa1, 0x00, 0x05, 0x09,
	0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01,
	0x81, 0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30,
	0x09, 0x31, 0x16, 0x00, 0x80, 0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02,
	0x81, 0x06, 0xc0, 0xa1, 0x00, 0x05, 0x01, 0x09, 0x38, 0x15, 0x81, 0x25,
	0x7f, 0x75, 0x08, 0x95, 0x01, 0x81, 0x06, 0xc0, 0xa1, 0x00, 0x05, 0x0c,
	0x0a, 0x38, 0x02, 0x95, 0x01, 0x75, 0x08, 0x15, 0x81, 0x25, 0x7f, 0x81,
	0x06, 0xc0, 0xc0,
};

static uint8_t vendor[] = {
	0x06, 0x05, 0xff, 0x09, 0x00, 0xa1, 0x01, 0x85, 0x10, 0x09, 0x00, 0x15,
	0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x07, 0x81, 0x02, 0xc0, 0x06,
	0x03, 0xff, 0x09, 0x00, 0xa1, 0x01, 0x85, 0x02, 0x09, 0x00, 0x15, 0x00,
	0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x07, 0x81, 0x02, 0xc0, 0x05, 0x0c,
	0x09, 0x01, 0xa1, 0x01, 0x85, 0x05, 0x15, 0x00, 0x26, 0x3c, 0x02, 0x19,
	0x00, 0x2a, 0x3c, 0x02, 0x75, 0x10, 0x95, 0x01, 0x81, 0x00, 0xc0, 0x05,
	0x01, 0x09, 0x80, 0xa1, 0x01, 0x85, 0x03, 0x19, 0x81, 0x29, 0x83, 0x15,
	0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75,
	0x05, 0x81, 0x01, 0xc0, 0x06, 0x02, 0xff, 0x09, 0x02, 0xa1, 0x01, 0x85,
	0x08, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x10, 0x09, 0x02,
	0x81, 0x00, 0x09, 0x02, 0x91, 0x00, 0xc0, 0x06, 0x04, 0xff, 0x09, 0x02,
	0xa1, 0x01, 0x85, 0x06, 0x09, 0x02, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75,
	0x08, 0x95, 0x07, 0xb1, 0x02, 0xc0, 0x06, 0x06, 0xff, 0x09, 0x02, 0xa1,
	0x01, 0x85, 0x09, 0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x30,
	0x09, 0x02, 0x81, 0x00, 0x09, 0x02, 0x91, 0x00, 0xc0, 0x05, 0x01, 0x09,
	0x02, 0xa1, 0x01, 0x85, 0x0b, 0x09, 0x01, 0xa1, 0x00, 0x05, 0x09, 0x19,
	0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05, 0x75, 0x01, 0x81,
	0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09,
	0x31, 0x16, 0x00, 0x80, 0x26, 0xff, 0x7f, 0x75, 0x10, 0x95, 0x02, 0x81,
	0x06, 0xc0, 0xa1, 0x00, 0x05, 0x01, 0x09, 0x38, 0x15, 0x81, 0x25, 0x7f,
	0x75, 0x08, 0x95, 0x01, 0x81, 0x06, 0xc0, 0xa1, 0x00, 0x05, 0x0c, 0x0a,
	0x38, 0x02, 0x95, 0x01, 0x75, 0x08, 0x15, 0x81, 0x25, 0x7f, 0x81, 0x06,
	0xc0, 0xc0,
};

static const uint8_t keyboard[] = {
	0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x03,
	0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x03, 0x91, 0x02, 0x95, 0x05,
	0x91, 0x01, 0x05, 0x07, 0x19, 0xe0, 0x29, 0xe7, 0x95, 0x08, 0x81, 0x02,
	0x75, 0x08, 0x95, 0x01, 0x81, 0x01, 0x05, 0x07, 0x19, 0x00, 0x2a, 0xff,
	0x00, 0x26, 0xff, 0x00, 0x95, 0x06, 0x81, 0x00, 0xc0,
};

static void send_report(int fd, const uint8_t *data, size_t size)
{
	assert(write(fd, data, size) == (ssize_t)size);
}

static void descriptor(const char *path, const uint8_t *data, size_t size)
{
	int fd = open(path, O_WRONLY);

	assert(fd >= 0);
	send_report(fd, data, size);
	close(fd);
}

static void configure(const char *mode)
{
	/* Change only the application page or the in/out count for ID 0x08. */
	assert(vendor[100] == 0x06 && vendor[101] == 2 && vendor[102] == 0xff);
	assert(vendor[116] == 0x95 && vendor[117] == 16);
	if (!strcmp(mode, "page"))
		vendor[101] = 1;
	else if (!strcmp(mode, "size"))
		vendor[117] = 15;
	else
		assert(!strcmp(mode, "index") || !strcmp(mode, "normal"));
	descriptor("functions/hid.mouse/report_desc", mouse, sizeof(mouse));
	descriptor("functions/hid.vendor/report_desc", vendor, sizeof(vendor));
	descriptor("functions/hid.keyboard/report_desc", keyboard, sizeof(keyboard));
}

/* Discover both ends by interface and capabilities, independent of other
 * gadgets and the order in which HID applications register input devices.
 */
static int gadget(const char *function)
{
	char path[80];
	int minor, fd;
	FILE *dev;

	snprintf(path, sizeof(path), "functions/hid.%s/dev", function);
	dev = fopen(path, "r");
	assert(dev && fscanf(dev, "%*d:%d", &minor) == 1);
	fclose(dev);
	snprintf(path, sizeof(path), "/dev/hidg%d", minor);
	fd = open(path, O_RDWR);
	assert(fd >= 0);
	return fd;
}

static int host(int iface, int type, int code)
{
	char path[128];
	glob_t paths = { 0 };
	int fd = -1;

	snprintf(path, sizeof(path), "/sys/bus/usb/devices/*:1.%d/0003:373B:11D9.*/%s",
		 iface, type ? "input/input*/event*" : "hidraw/hidraw*");
	assert(!glob(path, 0, NULL, &paths));
	for (size_t i = 0; i < paths.gl_pathc; i++) {
		uint8_t bits[KEY_MAX / 8 + 1] = { 0 };
		const char *name = strrchr(paths.gl_pathv[i], '/');

		snprintf(path, sizeof(path), "%s%s", type ? "/dev/input" : "/dev", name);
		fd = open(path, O_RDONLY);
		assert(fd >= 0);
		if (!type)
			break;
		assert(ioctl(fd, EVIOCGBIT(type, sizeof(bits)), bits) >= 0);
		if (bits[code / 8] & (1 << (code % 8)))
			break;
		close(fd);
		fd = -1;
	}
	globfree(&paths);
	assert(fd >= 0);
	return fd;
}

static void ready(int fd, int ms, int expected)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };

	assert(poll(&pfd, 1, ms) == expected);
	if (expected)
		assert(pfd.revents & POLLIN);
}

static void expect_input(int fd, int type, int code, int value)
{
	struct input_event event;

	for (int i = 0; i < 32; i++) {
		ready(fd, 1000, 1);
		assert(read(fd, &event, sizeof(event)) == sizeof(event));
		if (event.type == type && event.code == code && event.value == value)
			return;
	}
	fprintf(stderr, "Missing input event %d/%d = %d\n", type, code, value);
	exit(1);
}

static void pointer(void)
{
	int out = gadget("mouse");
	int in = host(0, EV_REL, REL_X);
	const uint8_t motion[] = { 0x18, 0x23, 1, 0xcc, 0xfe, 1, 1 };

	send_report(out, motion, sizeof(motion));
	expect_input(in, EV_KEY, BTN_SIDE, 1);
	expect_input(in, EV_KEY, BTN_EXTRA, 1);
	expect_input(in, EV_REL, REL_X, 291);
	expect_input(in, EV_REL, REL_Y, -308);
	expect_input(in, EV_REL, REL_WHEEL, 1);
	expect_input(in, EV_REL, REL_HWHEEL, 1);
	send_report(out, (uint8_t[7]){ 0 }, 7);
	expect_input(in, EV_KEY, BTN_SIDE, 0);
	expect_input(in, EV_KEY, BTN_EXTRA, 0);
	close(in);
	close(out);
}

static void keys(int out)
{
	int kbd = gadget("keyboard");
	int macro = host(2, EV_KEY, KEY_F13);
	int media = host(1, EV_KEY, KEY_PLAYPAUSE);

	send_report(kbd, (uint8_t[8]){ 0, 0, 0x68 }, 8);
	expect_input(macro, EV_KEY, KEY_F13, 1);
	send_report(kbd, (uint8_t[8]){ 0 }, 8);
	expect_input(macro, EV_KEY, KEY_F13, 0);
	send_report(out, (uint8_t[]){ 5, 0xcd, 0 }, 3);
	expect_input(media, EV_KEY, KEY_PLAYPAUSE, 1);
	send_report(out, (uint8_t[]){ 5, 0, 0 }, 3);
	expect_input(media, EV_KEY, KEY_PLAYPAUSE, 0);
	close(media);
	close(macro);
	close(kbd);
}

static void expect_report(int fd, int ms, const uint8_t *expected, size_t size)
{
	uint8_t data[64];

	ready(fd, ms, 1);
	assert(read(fd, data, sizeof(data)) == (ssize_t)size);
	assert(!memcmp(data, expected, size));
}

static void offline(int fd, int ms)
{
	const uint8_t query[17] = { 8, 3, [16] = 0x4a };
	const uint8_t reply[17] = { 8, 3, [5] = 1, [16] = 0x49 };
	int raw;

	expect_report(fd, ms, query, sizeof(query));
	raw = host(1, 0, 0);
	send_report(fd, reply, sizeof(reply));
	expect_report(raw, 1000, reply, sizeof(reply));
	close(raw);
}

static void check_composite(int fd)
{
	int in, raw;
	const uint8_t still[8] = { 0x0b };
	const uint8_t motion[8] = { 0x0b, 0, 0x23, 1 };

	puts("ATK: composite pointer, both wheels and side buttons");
	offline(fd, 3000);
	pointer();
	offline(fd, 13000);
	sleep(2);
	puts("ATK: macro keys, media and empty mouse report must not wake receiver");
	keys(fd);
	in = host(1, EV_REL, REL_X);
	raw = host(1, 0, 0);
	send_report(fd, still, sizeof(still));
	expect_report(raw, 1000, still, sizeof(still));
	ready(fd, 1500, 0);
	puts("ATK: mouse report 0x0b wakes receiver and reaches evdev");
	send_report(fd, motion, sizeof(motion));
	expect_input(in, EV_REL, REL_X, 291);
	close(raw);
	offline(fd, 2000);
	close(in);

	puts("ATK: one power notification reaches hidraw and triggers a query");
	sleep(1);
	raw = host(1, 0, 0);
	send_report(fd, a9_power_event, sizeof(a9_power_event));
	expect_report(raw, 1000, a9_power_event, sizeof(a9_power_event));
	close(raw);
	offline(fd, 7000);
}

int main(int argc, char **argv)
{
	int fd;

	setbuf(stdout, NULL);
	assert(argc == 2);
	if (strcmp(argv[1], "check") && strcmp(argv[1], "reject")) {
		configure(argv[1]);
		return 0;
	}
	fd = gadget("vendor");
	if (!strcmp(argv[1], "check")) {
		check_composite(fd);
	} else {
		pointer();
		ready(fd, 3000, 0);
	}
	close(fd);
	return 0;
}
