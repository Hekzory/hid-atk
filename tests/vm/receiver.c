// SPDX-License-Identifier: GPL-2.0-only
/* The gadget end of a virtual Compx receiver, running inside the guest. */
#define _DEFAULT_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/input.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fd;

static void request(uint8_t cmd)
{
	struct pollfd pfd = { .fd = fd, .events = POLLIN };
	uint8_t data[32];
	uint8_t expected[17] = { 8, cmd, [16] = 0x55 - 8 - cmd };

	assert(poll(&pfd, 1, 75000) == 1);
	assert(read(fd, data, sizeof(data)) == 17);
	assert(!memcmp(data, expected, sizeof(expected)));
}

static void reply(uint8_t cmd, uint8_t a, uint8_t b, int corrupt)
{
	uint8_t data[17] = { 8, cmd, 0, 0, 0, 2, a, b };

	data[16] = 0x55 - 8 - cmd - 2 - a - b + corrupt;
	assert(write(fd, data, sizeof(data)) == 17);
}

static void identify(void)
{
	request(0x10);
	reply(0x10, 1, 3, 0);
	request(4);
}

static void expect(const char *property, const char *value)
{
	char path[256], buf[128];
	glob_t paths = { 0 };

	snprintf(path, sizeof(path), "/sys/class/power_supply/atk-*-battery/%s", property);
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

/* Interface zero must continue to deliver normal mouse events. */
static void check_pointer(void)
{
	int mouse = open("/dev/hidg0", O_WRONLY);
	int input = open("/dev/input/event0", O_RDONLY);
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

int main(void)
{
	setbuf(stdout, NULL);
	fd = open("/dev/hidg1", O_RDWR);
	assert(fd >= 0);
	puts("ATK: unknown model");
	request(0x10);
	reply(0x10, 1, 0xff, 0);
	request(0x10);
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

	puts("ATK: charging and full");
	identify();
	reply(4, 81, 1, 0);
	expect("capacity", "81");
	expect("status", "Charging");
	identify();
	reply(4, 100, 1, 0);
	expect("status", "Full");

	puts("ATK: corrupt response and two timeouts");
	identify();
	reply(4, 0, 0, 1);
	request(0x10);
	expect("capacity", "100");
	request(0x10);
	expect("capacity", "100");
	expect("capacity", NULL);

	puts("ATK: wake, re-pair, recover and disconnect");
	identify();
	reply(4, 21, 0, 0);
	expect("capacity", "21");
	request(0x10);
	reply(0x10, 1, 0xff, 0);
	expect("capacity", NULL);
	identify();
	reply(4, 15, 0, 0);
	expect("capacity", "15");
	close(fd);
	return 0;
}
