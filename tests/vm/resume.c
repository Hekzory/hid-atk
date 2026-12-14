// SPDX-License-Identifier: GPL-2.0-only
/* Exercise system sleep callbacks without suspending the entire guest. */
#include <linux/hid.h>
#include <linux/module.h>

static unsigned int action;
module_param(action, uint, 0);

/* Exercise a second's worth of 8 kHz reports in a tight loop. The gadget
 * separately tests delivery through the real USB and input stacks.
 */
static void pointer_burst(struct hid_device *hid)
{
	struct hid_report *report = hid->report_enum[HID_INPUT_REPORT].report_id_hash[0];
	u8 motion[] = { 0, 1, 0 };
	int i;

	if (report && report->application == HID_GD_MOUSE)
		for (i = 0; i < 8000; i++)
			hid->driver->raw_event(hid, report, motion, sizeof(motion));
}

static int reset_interface(struct device *dev, void *data)
{
	struct hid_device *hid = to_hid_device(dev);
	int *count = data;
	int ret = 0;

	device_lock(dev);
	if (hid->driver && !strcmp(hid->driver->name, "hid-atk")) {
		if (action == 1 && hid->driver->suspend)
			ret = hid->driver->suspend(hid, PMSG_SUSPEND);
		else if (action == 2 && hid->driver->resume)
			ret = hid->driver->resume(hid);
		else if (action == 3 && hid->driver->raw_event)
			pointer_burst(hid);
		else if (!action && hid->driver->reset_resume)
			ret = hid->driver->reset_resume(hid);
		else
			ret = -EOPNOTSUPP;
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
