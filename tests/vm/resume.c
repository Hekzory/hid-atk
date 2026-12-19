// SPDX-License-Identifier: GPL-2.0-only
/* Exercise system sleep callbacks without suspending the entire guest. */
#include <linux/hid.h>
#include <linux/module.h>

static unsigned int action;
module_param(action, uint, 0);

#define BURST_REPORTS 8000

struct test_counts {
	unsigned int interfaces;
	unsigned int reports;
};

/* Exercise a second's worth of 8 kHz reports in a tight loop. The gadget
 * separately tests delivery through the real USB and input stacks.
 */
static int pointer_burst(struct hid_device *hid, struct test_counts *counts)
{
	struct hid_report *report = hid->report_enum[HID_INPUT_REPORT].report_id_hash[0];
	u8 motion[] = { 0, 1, 0 };
	int i;

	if (!report || report->application != HID_GD_MOUSE)
		return 0;
	for (i = 0; i < BURST_REPORTS; i++) {
		if (hid->driver->raw_event(hid, report, motion, sizeof(motion)))
			return -EIO;
		counts->reports++;
	}
	return 0;
}

static int reset_interface(struct device *dev, void *data)
{
	struct hid_device *hid = to_hid_device(dev);
	struct test_counts *counts = data;
	int ret = 0;

	device_lock(dev);
	if (hid->driver && !strcmp(hid->driver->name, "hid-atk")) {
		if (action == 1 && hid->driver->suspend)
			ret = hid->driver->suspend(hid, PMSG_SUSPEND);
		else if (action == 2 && hid->driver->resume)
			ret = hid->driver->resume(hid);
		else if (action == 3 && hid->driver->raw_event)
			ret = pointer_burst(hid, counts);
		else if (!action && hid->driver->reset_resume)
			ret = hid->driver->reset_resume(hid);
		else
			ret = -EOPNOTSUPP;
		counts->interfaces++;
	}
	device_unlock(dev);
	return ret;
}

static int __init test_resume(void)
{
	struct test_counts counts = {};
	int ret = bus_for_each_dev(&hid_bus_type, NULL, &counts, reset_interface);

	if (ret)
		return ret;
	if (action == 3 && counts.reports != BURST_REPORTS)
		return -EIO;
	return counts.interfaces >= 2 ? 0 : -ENODEV;
}

static void __exit test_exit(void)
{
}

module_init(test_resume);
module_exit(test_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("VM test for HID reset-resume callbacks");
