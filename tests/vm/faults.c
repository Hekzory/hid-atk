// SPDX-License-Identifier: GPL-2.0-only
/* Only linked into the fault-injection copy in the guest initramfs. */
#include <linux/hid.h>
#include <linux/moduleparam.h>
#include <linux/pm_runtime.h>
#include <linux/power_supply.h>

/* Keep the linker wrappers type-checked against the kernel being tested. */
typeof(hid_hw_open) __real_hid_hw_open, __wrap_hid_hw_open;
typeof(power_supply_register) __real_power_supply_register, __wrap_power_supply_register;
typeof(power_supply_changed) __real_power_supply_changed, __wrap_power_supply_changed;
typeof(pm_runtime_get_if_active) __real_pm_runtime_get_if_active, __wrap_pm_runtime_get_if_active;

/* Simulate runtime suspend winning the first poll and one selected refresh. */
static bool inactive = true;
module_param(inactive, bool, 0600);

int __wrap_pm_runtime_get_if_active(struct device *dev)
{
	if (xchg(&inactive, false))
		return 0;
	return __real_pm_runtime_get_if_active(dev);
}

/* Count only notifications sent by the driver in this single-device guest. */
static unsigned int notifications;
module_param(notifications, uint, 0444);

void __wrap_power_supply_changed(struct power_supply *supply)
{
	WRITE_ONCE(notifications, notifications + 1);
	__real_power_supply_changed(supply);
}

int __wrap_hid_hw_open(struct hid_device *hid)
{
	static bool failed;

	if (hid->product == 0x11d9 && !failed) {
		failed = true;
		return -EIO;
	}
	return __real_hid_hw_open(hid);
}

struct power_supply *__wrap_power_supply_register(struct device *parent,
		const struct power_supply_desc *desc, const struct power_supply_config *cfg)
{
	/* The first registration belongs to the wired mouse. */
	static bool failed;

	if (!failed) {
		failed = true;
		return ERR_PTR(-ENOMEM);
	}
	return __real_power_supply_register(parent, desc, cfg);
}
