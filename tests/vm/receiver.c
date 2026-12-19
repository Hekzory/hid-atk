// SPDX-License-Identifier: GPL-2.0-only
/* The gadget end of a virtual Compx receiver, running inside the guest. */
#define _DEFAULT_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <linux/uhid.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../power-event.h"

static int fd;
static int wireless;
static int beken;
static unsigned int voltage_mv = 4017;
static const char link_path[] = "/sys/bus/usb/devices/*:1.1/wireless_status";

static void expect_request(int timeout_ms, int ready)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	int result = poll(&pfd, 1, timeout_ms);

	if (result != ready)
		fprintf(stderr, "fd %d: expected poll=%d in %d ms, got %d\n",
			fd, ready, timeout_ms, result);
	assert(result == ready);
}

static void request(uint8_t cmd)
{
	uint8_t data[32];
	uint8_t expected[17] = { 8, cmd, [16] = 0x55 - 8 - cmd };

	expect_request(325000, 1);
	assert(read(fd, data, sizeof(data)) == 17);
	if (memcmp(data, expected, sizeof(expected)))
		fprintf(stderr, "fd %d: expected command %02x, received %02x\n", fd, cmd, data[1]);
	assert(!memcmp(data, expected, sizeof(expected)));
}

static void reply_frame(uint8_t cmd, uint8_t len, uint8_t a, uint8_t b, int corrupt)
{
	uint8_t data[17] = { 8, cmd, 0, 0, 0, len, a, b };

	if (cmd == 4) {
		data[8] = voltage_mv >> 8;
		data[9] = voltage_mv & 0xff;
	}
	data[16] = 0x55 + corrupt;
	for (int i = 0; i < 16; i++)
		data[16] -= data[i];
	assert(write(fd, data, sizeof(data)) == 17);
}

static void reply(uint8_t cmd, uint8_t a, uint8_t b, int corrupt)
{
	reply_frame(cmd, cmd == 3 ? (beken ? 4 : 1) : 2, a, b, corrupt);
}

static void power_event(void)
{
	assert(write(fd, a9_power_event, sizeof(a9_power_event)) == 17);
}

static void identity_request(void)
{
	if (wireless) {
		request(3);
		reply(3, 1, 0, 0);
	}
	request(0x10);
}

static void identify(void)
{
	identity_request();
	reply(0x10, 1, 3, 0);
	request(4);
}

/* A known wired mouse must skip identity even on event-driven reads. */
static void next_a9_sample(void)
{
	if (wireless)
		identify();
	else
		request(4);
}

static void expect(const char *property, const char *value)
{
	char path[256], buf[128];
	glob_t paths = { 0 };

	if (property[0] == '/')
		snprintf(path, sizeof(path), "%s", property);
	else
		snprintf(path, sizeof(path), "/sys/class/power_supply/atk-*-battery/%s",
			 property);
	for (int i = 0; i < 100; i++) {
		int rc = glob(path, 0, NULL, &paths);

		if (rc == GLOB_NOMATCH && !value) {
			globfree(&paths);
			return;
		}
		if (rc == 0 && paths.gl_pathc == 1 && value) {
			FILE *fp = fopen(paths.gl_pathv[0], "r");

			if (fp) {
				int match = fgets(buf, sizeof(buf), fp) &&
					    strlen(buf) == strlen(value) + 1 &&
					    !strncmp(buf, value, strlen(value));
				fclose(fp);
				if (match) {
					globfree(&paths);
					return;
				}
			}
		}
		globfree(&paths);
		usleep(20000);
	}
	fprintf(stderr, "Expected %s = %s\n", property, value ? value : "(absent)");
	exit(1);
}

/* The second receiver can get event0 first on SMP guests. */
static int open_pointer(void)
{
	glob_t paths = { 0 };
	char path[64];
	const char *pattern = "/sys/devices/platform/dummy_hcd.0/usb*/*-*/*:1.0/"
			      "0003:*/input/input*/event*";

	assert(!glob(pattern, 0, NULL, &paths) && paths.gl_pathc == 1);
	snprintf(path, sizeof(path), "/dev/input%s", strrchr(paths.gl_pathv[0], '/'));
	globfree(&paths);
	return open(path, O_RDONLY);
}

/* Interface zero must continue to deliver normal mouse events. */
static void check_pointer(void)
{
	int mouse = open("/dev/hidg0", O_WRONLY);
	int input = open_pointer();
	struct pollfd pfd = { .fd = input, .events = POLLIN };
	const uint8_t motion[] = { 0, 7, 0 };
	struct input_event event;

	assert(mouse >= 0 && input >= 0);
	assert(write(mouse, motion, sizeof(motion)) == sizeof(motion));
	assert(poll(&pfd, 1, 2000) == 1);
	assert(read(input, &event, sizeof(event)) == sizeof(event));
	assert(event.type == EV_REL && event.code == REL_X && event.value == 7);
	close(input);
	close(mouse);
}

static void set_attr(const char *pattern, const char *value)
{
	glob_t paths = { 0 };
	FILE *fp;

	assert(!glob(pattern, 0, NULL, &paths));
	assert(paths.gl_pathc == 1);
	fp = fopen(paths.gl_pathv[0], "w");
	assert(fp && fprintf(fp, "%s\n", value) > 0 && !fclose(fp));
	globfree(&paths);
}

static void set_usb_power(const char *value)
{
	set_attr("/sys/bus/usb/devices/*-*/power/control", value);
}

static void check_runtime(void)
{
	const char *status = "/sys/bus/usb/devices/*-*/power/runtime_status";

	puts("ATK: active USB transaction, runtime suspend past a poll and resume");
	identify();
	/* Allow autosuspend while POWER is still outstanding. The driver
	 * must hold the device awake until the interrupt reply arrives.
	 */
	set_attr("/sys/bus/usb/devices/*-*/power/autosuspend_delay_ms", "50");
	set_usb_power("auto");
	usleep(200000);
	expect(status, "active");
	reply(4, 55, 1, 0);
	expect("capacity", "55");
	sleep(4);
	expect(status, "suspended");
	/* A brief wake must preserve a fresh sample's original deadline. */
	set_usb_power("on");
	expect(status, "active");
	expect_request(2000, 0);
	set_usb_power("auto");
	sleep(4);
	expect(status, "suspended");
	expect_request(68000, 0);
	expect(status, "suspended");
	expect("capacity", "55");
	set_usb_power("on");
	expect(status, "active");
	expect_request(2000, 1);
	request(4);
	reply(4, 57, 1, 0);
	expect("capacity", "57");
}

static void check_intermittent(void)
{
	puts("ATK: a single offline reply cannot clear failed battery reads");
	identify();
	reply(4, 65, 0, 0);
	expect("capacity", "65");
	for (int round = 0; round < 3; round++) {
		int failures = round ? 3 : 2;

		for (int i = 0; i < failures; i++) {
			request(3);
			reply(3, 0, 0, 0);
			identity_request();
			expect("online", "1");
			expect("capacity", round == 0 ? "65" : "64");
			if (round != 2) {
				reply(0x10, 1, 3, 0);
				request(4);
			}
			/* Drop POWER, or IDENTITY in the final round. */
		}
		if (failures == 3)
			expect("capacity", NULL);
		identify();
		if (failures == 2)
			expect("capacity", "65");
		reply(4, 64, 0, 0);
		expect("capacity", "64");
	}
}

static void check_link_motion(void)
{
	puts("ATK: one movement during or after a lost link query");
	for (int i = 0; i < 4; i++) {
		request(3);
		reply(3, 0, 0, 0);
	}
	expect(link_path, "disconnected");
	request(3);
	check_pointer();
	reply(3, 0, 0, 0);
	expect_request(2500, 1);
	request(3);
	/* Drop the reply. Wait out the timeout and five-second cooldown,
	 * but leave enough time to detect a full ten-second retry.
	 */
	sleep(6);
	check_pointer();
	expect_request(2500, 1);
	request(3);
	check_pointer();
	reply(3, 1, 0, 0);
	request(0x10);
	reply(0x10, 1, 3, 0);
	request(4);
	reply(4, 62, 0, 0);
	expect("capacity", "62");
	/* The successful sample already covered the in-flight movement. */
	expect_request(6500, 0);
	puts("ATK: in-flight power notification survives a successful reconnect");
	for (int i = 0; i < 2; i++) {
		request(3);
		reply(3, 0, 0, 0);
	}
	request(3);
	check_pointer();
	power_event();
	reply(3, 1, 0, 0);
	request(0x10);
	reply(0x10, 1, 3, 0);
	request(4);
	reply(4, 61, 0, 0);
	expect("capacity", "61");
	expect_request(2500, 1);
	identify();
	reply(4, 60, 0, 0);
	expect("capacity", "60");
}

static void check_runtime_link(void)
{
	const char *status = "/sys/bus/usb/devices/*-*/power/runtime_status";

	puts("ATK: runtime resume preserves offline confirmation and event spacing");
	identify();
	reply(4, 50, 0, 0);
	expect("online", "1");
	request(3);
	reply(3, 0, 0, 0);
	usleep(100000);
	set_usb_power("auto");
	sleep(4);
	expect(status, "suspended");
	set_usb_power("on");
	power_event();
	expect_request(4500, 0);
	expect("online", "1");
	expect_request(4000, 1);
	request(3);
	reply(3, 0, 0, 0);
	expect("online", "0");

	/* A queued event also must not bypass the five-second cooldown. */
	power_event();
	set_usb_power("auto");
	sleep(3);
	expect(status, "suspended");
	set_usb_power("on");
	expect_request(1000, 0);
	expect_request(5000, 1);
	identify();
	reply(4, 49, 0, 0);
	expect("capacity", "49");
}

static int64_t now_ms(void)
{
	struct timespec ts;

	assert(!clock_gettime(CLOCK_MONOTONIC, &ts));
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Check against the start of the cycle. Timer rounding on intermediate
 * checks may shorten the final wait before the battery is due.
 */
static void expect_at(int64_t start, int seconds)
{
	int remaining = seconds * 1000 - (now_ms() - start);

	assert(remaining > 5000);
	expect_request(remaining - 5000, 0);
	expect_request(20000, 1);
}

static void check_split_timers(void)
{
	const char *status = "/sys/bus/usb/devices/*-*/power/runtime_status";
	int64_t start;

	puts("ATK: idle 8K receiver checks only LINK at 60 and 120 seconds");
	for (int cycle = 0; cycle < 2; cycle++) {
		start = now_ms();
		if (cycle == 1) {
			puts("ATK: a brief USB sleep preserves both idle deadlines");
			set_usb_power("auto");
			sleep(4);
			expect(status, "suspended");
			set_usb_power("on");
		}
		for (int i = 1; i <= 2; i++) {
			expect_at(start, 60 * i);
			request(3);
			reply(3, 1, 0, 0);
		}
		expect_at(start, 180);
		identify();
		reply(4, 49, 0, 0);
		expect("capacity", "49");
	}

	puts("ATK: USB sleep crosses LINK and preserves the battery deadline");
	start = now_ms();
	set_usb_power("auto");
	sleep(4);
	expect(status, "suspended");
	expect_request(86000, 0);
	expect(status, "suspended");
	set_usb_power("on");
	expect_request(2500, 1);
	request(3);
	reply(3, 1, 0, 0);
	expect_at(start, 150);
	request(3);
	reply(3, 1, 0, 0);
	expect_at(start, 180);
	identify();
	reply(4, 48, 0, 0);
	expect("capacity", "48");
}

static void check_split_events(void)
{
	int64_t start = now_ms();

	puts("ATK: a dropped intermediate LINK never queries the mouse");
	expect_at(start, 60);
	request(3);
	expect_at(start, 120);
	expect(link_path, "connected");
	expect("online", "1");
	puts("ATK: power event during LINK requests a full sample");
	request(3);
	power_event();
	reply(3, 1, 0, 0);
	expect_request(2500, 1);
	identify();
	reply(4, 47, 0, 0);
	expect("capacity", "47");

	puts("ATK: a single offline LINK prompts an early full sample on recovery");
	expect_at(now_ms(), 60);
	request(3);
	reply(3, 0, 0, 0);
	expect_request(8500, 0);
	expect("online", "1");
	expect_request(4000, 1);
	identify();
	reply(4, 46, 0, 0);
	expect("capacity", "46");

	puts("ATK: confirm a split LINK loss and re-identify the new pairing");
	expect_at(now_ms(), 60);
	request(3);
	reply(3, 0, 0, 0);
	expect_request(8500, 0);
	expect("online", "1");
	expect_request(4000, 1);
	request(3);
	reply(3, 0, 0, 0);
	expect("online", "0");
	expect(link_path, "disconnected");
	expect("capacity", "46");
	identity_request();
	reply(0x10, 1, 8, 0);
	request(4);
	expect("capacity", NULL);
	reply(4, 82, 0, 0);
	expect("model_name", "ATK F1 Ultimate 2.0");
	expect("capacity", "82");

	puts("ATK: one movement during LINK requests a full sample");
	expect_at(now_ms(), 60);
	request(3);
	check_pointer();
	reply(3, 1, 0, 0);
	expect_request(2500, 1);
	identity_request();
	reply(0x10, 1, 8, 0);
	request(4);
	reply(4, 81, 0, 0);
	expect("capacity", "81");
	expect_request(6500, 0);
}

static void enter_idle(void)
{
	identify();
	reply(4, 50, 0, 0);
	expect("capacity", "50");
	for (int i = 0; i < 3; i++) {
		expect_request(55000, 0);
		expect_request(15000, 1);
		next_a9_sample();
		reply(4, 50, 0, 0);
	}
}

static void check_inactive_hint(void)
{
	puts("ATK: a power hint survives an inactive USB device in split idle");
	enter_idle();
	expect_at(now_ms(), 60);
	request(3);
	reply(3, 1, 0, 0);
	expect_request(1500, 0);
	set_attr("/sys/module/hid_atk/parameters/inactive", "Y");
	power_event();
	expect_request(8500, 0);
	expect_request(4500, 1);
	identify();
	reply(4, 51, 1, 0);
	expect("capacity", "51");
}

static void check_idle(void)
{
	puts("ATK: slow down after three minutes idle, refresh on first movement");
	enter_idle();
	if (wireless) {
		check_split_timers();
		check_split_events();
		return;
	}
	expect_request(175000, 0);
	expect_request(20000, 1);
	request(4);
	reply(4, 49, 0, 0);
	expect("capacity", "49");
	check_pointer();
	expect_request(2000, 1);
	request(4);
	reply(4, 48, 0, 0);
	expect("capacity", "48");
}

static void check_dual(void)
{
	int first = fd;
	FILE *dev = fopen("../other/functions/hid.vendor/dev", "r");
	char path[64];
	int minor, other;
	int mouse = open("/dev/hidg0", O_WRONLY);
	int input = open_pointer();
	const uint8_t motion[] = { 0, 1, 0 };

	puts("ATK: pointer burst wakes only its own receiver");
	assert(dev && fscanf(dev, "%*d:%d", &minor) == 1);
	fclose(dev);
	snprintf(path, sizeof(path), "/dev/hidg%d", minor);
	other = open(path, O_RDWR);
	assert(other >= 0 && mouse >= 0 && input >= 0);
	for (int i = 0; i < 4; i++) {
		fd = first;
		request(3);
		reply(3, 0, 0, 0);
		fd = other;
		request(3);
		reply(3, 0, 0, 0);
	}
	sleep(2);
	assert(write(mouse, motion, sizeof(motion)) == sizeof(motion));
	fd = first;
	expect_request(2000, 1);
	identify();
	reply(4, 66, 0, 0);
	expect("capacity", "66");
	for (int i = 0; i < 128; i++)
		assert(write(mouse, motion, sizeof(motion)) == sizeof(motion));
	expect_request(6500, 0);
	fd = other;
	expect_request(1000, 0);
	fd = first;
	close(other);
	close(input);
	close(mouse);
}

static void check_unknown_receiver(void)
{
	puts("ATK: receiver reports the link without a known mouse");
	request(3);
	reply(3, 0, 0, 0);
	request(3);
	expect(link_path, NULL);
	reply(3, 0, 0, 0);
	expect(link_path, "disconnected");
	expect("capacity", NULL);
	puts("ATK: confirmed offline backoff, activity on the pointer interface");
	expect_request(8500, 0);
	expect_request(4000, 1);
	request(3);
	reply(3, 0, 0, 0);
	expect_request(28000, 0);
	expect_request(5500, 1);
	request(3);
	reply(3, 0, 0, 0);
	expect_request(55000, 0);
	expect_request(12000, 1);
	request(3);
	reply(3, 0, 0, 0);
	expect_request(2000, 0);
	check_pointer();
	expect_request(2000, 1);
	identity_request();
	reply(0x10, 1, 0xff, 0);
	expect(link_path, "connected");
	request(3);
	expect("capacity", NULL);
	check_pointer();
	/* A dropped status query cannot manufacture a disconnect. */
	request(0x10);
	expect(link_path, "connected");
	reply(0x10, 1, 0xff, 0);
}

static void check_events(void)
{
	puts("ATK: ignore corrupt, empty and unrelated status reports");
	reply_frame(0x0a, 10, 0x40, 0, 1);
	reply_frame(0x0a, 0, 0x40, 0, 0);
	reply_frame(0x0a, 10, 0x07, 0, 0);
	expect_request(2000, 0);

	puts("ATK: coalesce a burst, preserve a pending power query");
	for (int i = 0; i < 16; ++i)
		power_event();
	expect_request(2000, 1);
	next_a9_sample();
	reply_frame(0x0a, 10, 0x41, 0, 0);
	reply(4, 66, 1, 0);
	expect("capacity", "66");
	expect("status", "Charging");

	/* A hint during the query schedules one rate-limited follow-up. */
	expect_request(3500, 0);
	expect_request(3500, 1);
	next_a9_sample();
	reply(4, 67, 1, 0);
	expect("capacity", "67");

	puts("ATK: missing events fall back to the normal minute poll");
	expect_request(55000, 0);
	expect_request(15000, 1);
	next_a9_sample();
	reply(4, 65, 0, 0);
	expect("capacity", "65");
}

static void check_f1(void)
{
	puts("ATK: F1 Ultimate 2.0 (synthetic, hardware unverified)");
	identity_request();
	reply(0x10, 1, 8, 0);
	request(4);
	expect("capacity", NULL);
	reply(4, 95, !wireless, 0);
	expect("model_name", "ATK F1 Ultimate 2.0");
	expect("capacity", "95");
	expect("status", wireless ? "Discharging" : "Charging");
	expect("voltage_now", "4017000");
	expect("online", wireless ? "1" : NULL);
	expect(link_path, wireless ? "connected" : NULL);
	power_event();
	expect_request(2500, 1);
	if (wireless) {
		identity_request();
		reply(0x10, 1, 8, 0);
	}
	request(4);
	reply(4, 94, !wireless, 0);
	expect("capacity", "94");
	check_pointer();
}

static void check_r1(void)
{
	puts("ATK: VXE R1 SE+ (synthetic, hardware unverified)");
	identity_request();
	reply(0x10, 1, 3, 0); /* No A9 battery on a VXE transport. */
	usleep(100000);
	power_event();
	expect_request(2500, 1);
	identity_request();
	expect("capacity", NULL);
	reply(0x10, 2, 32, 0);
	request(4);
	/* Deliberately send plausible millivolts after the two known bytes. */
	reply(4, 95, !wireless, 0);
	expect("model_name", "VXE R1 SE+");
	expect("capacity", "95");
	expect("status", wireless ? "Discharging" : "Charging");
	expect("online", wireless ? "1" : NULL);
	expect(link_path, wireless ? "connected" : NULL);
	expect("voltage_now", NULL);
	expect("/sys/class/power_supply/atk-*-battery/hwmon*/in0_input", NULL);
	reply_frame(0x0a, 10, 0x42, 0, 0);
	expect_request(7000, 1);
	if (wireless) {
		identity_request();
		reply(0x10, 2, 32, 0);
	}
	request(4);
	reply(4, 96, !wireless, 0);
	expect("capacity", "96");
	check_pointer();
	if (wireless) {
		puts("ATK: VXE receivers retain combined idle polls");
		for (int i = 0; i < 3; i++) {
			expect_at(now_ms(), 60);
			identity_request();
			reply(0x10, 2, 32, 0);
			request(4);
			reply(4, 96, 0, 0);
		}
		expect_at(now_ms(), 180);
		request(3);
		reply(3, 0, 0, 0);
		request(3);
		reply(3, 0, 0, 0);
		expect("online", "0");
		expect(link_path, "disconnected");
		identity_request();
		reply(0x10, 2, 29, 0); /* R1 SE, without the plus. */
		expect(link_path, "connected");
		expect("capacity", NULL);
		request(3); /* No battery query for the unknown pairing. */
		reply(3, 0, 0, 0);
		request(3);
		reply(3, 0, 0, 0);
		expect(link_path, "disconnected");
	}
}

/* A virtual mouse can report BUS_USB without a USB interface as its parent. */
static void check_uhid(void)
{
	struct uhid_event ev = { .type = UHID_CREATE2 };
	struct pollfd pfd = { .fd = open("/dev/uhid", O_RDWR), .events = POLLIN };
	int desc = open("functions/hid.vendor/report_desc", O_RDONLY);
	ssize_t len;

	puts("ATK: virtual HID with USB IDs must not start USB polling");
	assert(pfd.fd >= 0 && desc >= 0);
	len = read(desc, ev.u.create2.rd_data, sizeof(ev.u.create2.rd_data));
	assert(len > 0);
	close(desc);
	ev.u.create2.rd_size = len;
	ev.u.create2.bus = BUS_USB;
	ev.u.create2.vendor = 0x373b;
	ev.u.create2.product = 0x11b6;
	assert(write(pfd.fd, &ev, sizeof(ev)) == sizeof(ev));
	assert(poll(&pfd, 1, 3000) == 1);
	assert(read(pfd.fd, &ev, sizeof(ev)) > 0 && ev.type == UHID_START);
	expect("/sys/bus/hid/devices/0003:373B:11B6.*/uevent", "DRIVER=hid-atk");
	assert(poll(&pfd, 1, 3000) == 0);
	expect("capacity", NULL);
	close(pfd.fd);
}

static void voltage_sample(unsigned int mv, int percent, int charging, const char *count)
{
	voltage_mv = mv;
	request(4);
	reply(4, percent, charging, 0);
	usleep(50000);
	expect("/sys/module/hid_atk/parameters/notifications", count);
}

static void check_voltage(void)
{
	puts("ATK: exact voltage reads and cumulative notification threshold");
	voltage_sample(4022, 78, 1, "0");
	expect("voltage_now", "4022000");
	expect("/sys/class/power_supply/atk-*-battery/hwmon*/in0_input", "4022");
	voltage_sample(4042, 78, 1, "1"); /* +25 mV from the initial 4017. */
	voltage_sample(4047, 78, 0, "2"); /* Status updates the reference. */
	voltage_sample(4022, 78, 0, "3");
	voltage_sample(0, 78, 0, "4");
	voltage_sample(4022, 78, 0, "5");
	voltage_sample(4022, 77, 0, "6");
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "uhid")) {
		check_uhid();
		return 0;
	}
	assert(argc == 3);
	beken = !strcmp(argv[1], "0x1085");
	wireless = !strcmp(argv[1], "0x11d9") || beken || !strcmp(argv[1], "0xf58e");
	setbuf(stdout, NULL);
	fd = open("/dev/hidg1", O_RDWR);
	assert(fd >= 0);
	if (!strcmp(argv[2], "runtime")) {
		check_runtime();
	} else if (!strcmp(argv[2], "intermittent")) {
		check_intermittent();
	} else if (!strcmp(argv[2], "link-motion")) {
		check_link_motion();
	} else if (!strcmp(argv[2], "runtime-link")) {
		check_runtime_link();
	} else if (!strcmp(argv[2], "idle")) {
		check_idle();
	} else if (!strcmp(argv[2], "inactive-hint")) {
		check_inactive_hint();
	} else if (!strcmp(argv[2], "dual")) {
		check_dual();
	} else if (!strcmp(argv[2], "suspend")) {
		puts("ATK: system suspend during a battery request");
		identify();
		reply(4, 44, 0, 0);
		expect("capacity", "44");
		power_event();
		request(4);
	} else if (!strcmp(argv[2], "paused")) {
		expect_request(65000, 0);
		expect("capacity", "44");
	} else if (!strcmp(argv[2], "burst")) {
		puts("ATK: 8000 pointer callbacks on an active mouse cause no extra poll");
		expect_request(6500, 0);
		expect("capacity", "45");
	} else if (!strcmp(argv[2], "resumed")) {
		expect_request(2000, 1);
		request(4);
		reply(4, 45, 0, 0);
		expect("capacity", "45");
	} else if (!strcmp(argv[2], "cancel")) {
		puts("ATK: unplug during a pending link query");
		request(3);
	} else if (!strcmp(argv[2], "reset")) {
		puts("ATK: reset invalidates the cached cable identity");
		identify();
		reply(4, 16, 0, 0);
		expect("capacity", "16");
	} else if (!strcmp(argv[2], "faults")) {
		if (wireless) {
			struct pollfd pfd = { .fd = fd, .events = POLLIN };

			puts("ATK: failed vendor open preserves pointer, no polling");
			assert(poll(&pfd, 1, 3000) == 0);
			expect("capacity", NULL);
		} else {
			puts("ATK: skip inactive USB, retry, recover from failed registration");
			expect_request(8500, 0);
			expect_request(5000, 1);
			identify();
			reply(4, 77, 1, 0);
			request(4);
			expect("capacity", NULL);
			reply(4, 78, 1, 0);
			expect("capacity", "78");
			expect("status", "Charging");
			check_voltage();
		}
		check_pointer();
	} else {
		assert(!strcmp(argv[2], "normal"));
	}
	if (strcmp(argv[2], "normal")) {
		close(fd);
		return 0;
	}
	if (beken || !strcmp(argv[1], "0xf58e") || !strcmp(argv[1], "0xf58f")) {
		check_r1();
		close(fd);
		return 0;
	}
	if (wireless)
		check_unknown_receiver();
	if (!strcmp(argv[1], "0x11e4")) {
		identity_request();
		reply(0x10, 1, 3, 0); /* A9 identity on the F1 cable */
		check_f1();
		close(fd);
		return 0;
	}

	puts("ATK: unknown or mismatched model");
	identity_request();
	reply(0x10, 1, wireless ? 0xff : 8, 0);
	identity_request();
	expect("capacity", NULL);
	reply(0x10, 1, 3, 0);
	request(4);
	reply(4, 65, 0, 0);
	expect("capacity", "65");
	expect("model_name", "ATK A9 Ultimate");
	expect("scope", "Device");
	expect("present", "1");
	expect("status", "Discharging");
	check_pointer();
	expect("voltage_now", "4017000");
	expect("/sys/class/power_supply/atk-*-battery/hwmon*/in0_input", "4017");
	expect("online", wireless ? "1" : NULL);
	check_events();
	if (wireless) {
		puts("ATK: ignore truncated identity with valid checksum");
		identity_request();
		reply_frame(0x10, 1, 1, 0xff, 0);
	}
	puts("ATK: recheck identity after invalid charge");
	next_a9_sample();
	expect("capacity", "65");
	reply(4, 101, 1, 0);
	identify();
	expect("capacity", "65");
	reply(4, 65, 0, 0);
	if (wireless) {
		puts("ATK: confirm link loss, keep the sample and recover");
		request(3);
		reply(3, 0, 0, 0);
		usleep(100000);
		power_event();
		expect_request(8500, 0);
		request(3);
		expect("online", "1");
		reply(3, 0, 0, 0);
		expect("online", "0");
		expect(link_path, "disconnected");
		expect("capacity", "65");
		expect("status", "Unknown");
		power_event();
		expect_request(7000, 1);
		identify();
		reply(4, 65, 0, 0);
		expect("online", "1");
		expect(link_path, "connected");
		expect("voltage_now", "4017000");
		check_pointer(); /* Exit idle before the charging tests. */
	}

	puts("ATK: charging and full");
	next_a9_sample();
	reply(4, 81, 1, 0);
	expect("capacity", "81");
	expect("status", "Charging");
	next_a9_sample();
	reply(4, 100, 1, 0);
	expect("status", "Full");
	if (!wireless) {
		puts("ATK: full wired battery waits five minutes");
		expect_request(295000, 0);
		expect_request(30000, 1);
	}

	puts("ATK: corrupt response and two timeouts");
	next_a9_sample();
	reply(4, 0, 0, 1);
	identity_request();
	expect("capacity", "100");
	identity_request();
	expect("capacity", "100");
	expect("capacity", NULL);

	puts("ATK: wake, re-pair, recover and disconnect");
	if (wireless)
		check_pointer();
	identify();
	reply(4, 21, 0, 0);
	expect("capacity", "21");
	if (wireless) {
		check_f1(); /* Switch directly from A9 to F1. */
		identity_request();
		reply(0x10, 1, 0xff, 0);
		expect("capacity", NULL);
	}
	next_a9_sample();
	reply(4, 15, 0, 0);
	expect("capacity", "15");
	expect("model_name", "ATK A9 Ultimate");
	expect(link_path, wireless ? "connected" : NULL);
	puts("ATK: unplug with a refresh queued");
	power_event();
	usleep(100000);
	close(fd);
	return 0;
}
