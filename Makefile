# SPDX-License-Identifier: GPL-2.0-only
ifneq ($(KERNELRELEASE),)
obj-m := hid-atk.o
ccflags-y += -Werror
ccflags-y += -DATK_VERSION=$(shell sed -n 's/^PACKAGE_VERSION="\([^"]*\)"/\1/p' $(src)/dkms.conf)
# Older kernels take an extra ign_usage_count argument (also backported).
ifneq ($(shell grep 'int pm_runtime_get_if_active.*dev,' $(srctree)/include/linux/pm_runtime.h),)
ccflags-y += -DATK_PM_HAS_IGN_USAGE_COUNT
endif
# Match hid-generic on kernels that export the reset helper, including backports.
ifneq ($(shell grep -w hidinput_reset_resume $(objtree)/Module.symvers 2>/dev/null),)
ccflags-y += -DATK_HAVE_HIDINPUT_RESET_RESUME
endif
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
	KERNEL_DIR="$(KERNEL_DIR)" tests/vm/run.sh
endif
