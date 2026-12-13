// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the bound driver's reset-resume callback on the VM's HID devices. */
#include <linux/hid.h>
#include <linux/module.h>

static int reset_interface(struct device *dev, void *data)
{
	struct hid_device *hid = to_hid_device(dev);
	int *count = data;
	int ret = 0;

	device_lock(dev);
	if (hid->driver && !strcmp(hid->driver->name, "hid-atk")) {
		if (!hid->driver->reset_resume)
			ret = -EOPNOTSUPP;
		else
			ret = hid->driver->reset_resume(hid);
		(*count)++;
	}
	device_unlock(dev);
	return ret;
}

static int __init test_resume(void)
{
	int count = 0;
	int ret = bus_for_each_dev(&hid_bus_type, NULL, &count, reset_interface);

	if (ret)
		return ret;
	return count == 2 ? 0 : -ENODEV;
}

static void __exit test_exit(void)
{
}

module_init(test_resume);
module_exit(test_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("VM test for HID reset-resume callbacks");
