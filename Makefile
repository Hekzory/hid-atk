# SPDX-License-Identifier: GPL-2.0-only
ifneq ($(KERNELRELEASE),)
obj-m := hid-atk-battery.o
else
KDIR ?= /lib/modules/$(shell uname -r)/build

.PHONY: all clean test
all:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean

test:
	$(CC) -std=c11 -Wall -Wextra -Werror tests/protocol.c -o tests/protocol
	./tests/protocol
endif
