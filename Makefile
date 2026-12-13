# SPDX-License-Identifier: GPL-2.0-only
ifneq ($(KERNELRELEASE),)
obj-m := hid-atk.o
ccflags-y += -Werror
else
KDIR ?= /lib/modules/$(shell uname -r)/build
TEST_FLAGS := -std=c11 -Wall -Wextra -Werror -Wpedantic
SANITIZERS := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer

.PHONY: all clean test sanitize integration
all:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" modules

clean:
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)" clean
	$(RM) tests/protocol

test:
	$(CC) $(TEST_FLAGS) $(CFLAGS) tests/protocol.c -o tests/protocol
	./tests/protocol

sanitize:
	$(MAKE) test CFLAGS="-O1 -g $(SANITIZERS)"

integration:
	KERNEL_DIR="$(KDIR)" tests/vm/run.sh
endif
