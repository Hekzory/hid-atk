// SPDX-License-Identifier: GPL-2.0-only
/* Battery reporting for ATK mice using the Compx HID protocol. */
#include <linux/completion.h>
#include <linux/hid.h>
#include <linux/module.h>
#include <linux/power_supply.h>
#include <linux/usb.h>
#include <linux/workqueue.h>

#include "atk-protocol.h"

#define ATK_WIRELESS	1
#define ATK_INTERFACE	1
#define ATK_INTERVAL	(60 * HZ)
#define ATK_RETRY	(10 * HZ)

struct atk_battery {
	struct hid_device *hid;
	struct delayed_work poll;
	struct completion done;
	spinlock_t lock; /* protects the pending command and reply */
	u8 pending;
	u8 reply[4];
	u8 *request;

	const struct atk_model *model;
	struct power_supply *supply;
	struct power_supply_desc desc;
	unsigned int misses;
	bool wireless;
	bool offline_pending;
	bool online;
	int voltage_uv;
	int percent;
	int status;
};

static enum power_supply_property atk_props[] = {
	POWER_SUPPLY_PROP_SCOPE,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_ONLINE, /* Last, omitted for wired devices. */
};

static int atk_get_property(struct power_supply *supply,
			    enum power_supply_property prop,
			    union power_supply_propval *value)
{
	struct atk_battery *bat = power_supply_get_drvdata(supply);

	switch (prop) {
	case POWER_SUPPLY_PROP_SCOPE:
		value->intval = POWER_SUPPLY_SCOPE_DEVICE;
		break;
	case POWER_SUPPLY_PROP_MODEL_NAME:
		value->strval = bat->model->name;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		value->intval = 1;
		break;
	case POWER_SUPPLY_PROP_CAPACITY:
		value->intval = READ_ONCE(bat->percent);
		break;
	case POWER_SUPPLY_PROP_ONLINE:
		value->intval = READ_ONCE(bat->online);
		break;
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		value->intval = READ_ONCE(bat->voltage_uv);
		if (!value->intval)
			return -ENODATA;
		break;
	case POWER_SUPPLY_PROP_STATUS:
		value->intval = READ_ONCE(bat->status);
		break;
	default:
		return -EINVAL;
	}
	return 0;
}

static int atk_raw_event(struct hid_device *hid, struct hid_report *report,
			 u8 *data, int size)
{
	struct atk_battery *bat = hid_get_drvdata(hid);
	unsigned long flags;

	if (!bat || report->id != ATK_REPORT_ID)
		return 0;

	spin_lock_irqsave(&bat->lock, flags);
	if (bat->pending && atk_valid_reply(data, size, bat->pending)) {
		memcpy(bat->reply, data + 6, sizeof(bat->reply));
		bat->pending = 0;
		complete(&bat->done);
	}
	spin_unlock_irqrestore(&bat->lock, flags);
	return 0; /* Preserve delivery to hidraw and the input subsystem. */
}

/* Only the polling worker sends requests. The USB buffer must be DMA safe. */
static bool atk_query(struct atk_battery *bat, u8 command, u8 *payload)
{
	unsigned long flags;
	bool ok;
	int ret;

	memset(bat->request, 0, ATK_SIZE);
	bat->request[0] = ATK_REPORT_ID;
	bat->request[1] = command;
	bat->request[ATK_SIZE - 1] = ATK_SUM - ATK_REPORT_ID - command;

	spin_lock_irqsave(&bat->lock, flags);
	reinit_completion(&bat->done);
	bat->pending = command;
	spin_unlock_irqrestore(&bat->lock, flags);

	ret = hid_hw_raw_request(bat->hid, ATK_REPORT_ID, bat->request,
				 ATK_SIZE, HID_OUTPUT_REPORT, HID_REQ_SET_REPORT);
	ok = ret == ATK_SIZE &&
		wait_for_completion_timeout(&bat->done, msecs_to_jiffies(500));

	spin_lock_irqsave(&bat->lock, flags);
	bat->pending = 0;
	if (ok)
		memcpy(payload, bat->reply, sizeof(bat->reply));
	spin_unlock_irqrestore(&bat->lock, flags);
	return ok;
}

static void atk_forget(struct atk_battery *bat)
{
	if (bat->supply)
		power_supply_unregister(bat->supply);
	bat->supply = NULL;
	bat->model = NULL;
}

static void atk_poll(struct work_struct *work)
{
	struct atk_battery *bat = container_of(to_delayed_work(work),
					       struct atk_battery, poll);
	struct power_supply_config cfg = { .drv_data = bat };
	unsigned long delay = ATK_INTERVAL;
	const struct atk_model *model;
	u8 payload[4], percent, charging;
	int status, voltage_uv;
	bool changed;

	/* Sleeping mice may briefly lose the radio link. Only two explicit
	 * offline reports can hide a known battery from UPower.
	 */
	if (bat->wireless && atk_query(bat, ATK_LINK, payload) && !payload[0]) {
		bat->misses = 0;
		if (bat->supply && bat->online && bat->offline_pending) {
			WRITE_ONCE(bat->online, false);
			WRITE_ONCE(bat->voltage_uv, 0);
			WRITE_ONCE(bat->status, POWER_SUPPLY_STATUS_UNKNOWN);
			power_supply_changed(bat->supply);
		}
		bat->offline_pending = true;
		delay = ATK_RETRY;
		goto out;
	}
	bat->offline_pending = false;

	/* Recheck identity in case the receiver was paired to another mouse. */
	if (!atk_query(bat, ATK_IDENTITY, payload))
		goto missed;
	model = atk_find_model(payload[0], payload[1]);
	if (bat->model != model)
		atk_forget(bat);
	if (!model)
		goto out;
	if (!atk_query(bat, ATK_POWER, payload))
		goto missed;

	bat->misses = 0;
	if (!bat->supply)
		bat->model = model;
	percent = payload[0];
	charging = payload[1];
	voltage_uv = atk_voltage_uv(payload);
	status = charging ? POWER_SUPPLY_STATUS_CHARGING :
			    POWER_SUPPLY_STATUS_DISCHARGING;
	if (percent == 100 && charging)
		status = POWER_SUPPLY_STATUS_FULL;

	changed = bat->percent != percent || bat->status != status ||
		  bat->voltage_uv != voltage_uv || !bat->online;
	WRITE_ONCE(bat->online, true);
	WRITE_ONCE(bat->voltage_uv, voltage_uv);
	WRITE_ONCE(bat->percent, percent);
	WRITE_ONCE(bat->status, status);
	if (!bat->supply) {
		bat->supply = power_supply_register(&bat->hid->dev, &bat->desc, &cfg);
		if (IS_ERR(bat->supply)) {
			dev_warn_ratelimited(&bat->hid->dev,
					     "battery registration failed: %ld\n",
					     PTR_ERR(bat->supply));
			bat->supply = NULL;
		}
	} else if (changed) {
		power_supply_changed(bat->supply);
	}
	goto out;

missed:
	/* Tolerate a transient timeout. Never synthesize a 0% reading. */
	if (bat->misses < 2) {
		bat->misses++;
		delay = ATK_RETRY;
	} else {
		atk_forget(bat);
	}
out:
	queue_delayed_work(system_freezable_wq, &bat->poll, delay);
}

static bool atk_has_reports(struct hid_device *hid)
{
	struct hid_report *in, *out;

	in = hid->report_enum[HID_INPUT_REPORT].report_id_hash[ATK_REPORT_ID];
	out = hid->report_enum[HID_OUTPUT_REPORT].report_id_hash[ATK_REPORT_ID];
	return in && out && in->size == 128 && out->size == 128;
}

static int atk_probe(struct hid_device *hid, const struct hid_device_id *id)
{
	struct atk_battery *bat;
	struct usb_interface *intf;
	int ret;

	hid_set_drvdata(hid, NULL);
	hid->quirks |= HID_QUIRK_INPUT_PER_APP;
	ret = hid_parse(hid);
	if (ret)
		return ret;

	/* The HID ID matches all three interfaces. Keep generic input on each. */
	ret = hid_hw_start(hid, HID_CONNECT_DEFAULT);
	if (ret || !hid_is_usb(hid))
		return ret;

	intf = to_usb_interface(hid->dev.parent);
	if (intf->cur_altsetting->desc.bInterfaceNumber != ATK_INTERFACE ||
	    !atk_has_reports(hid))
		return 0;

	bat = devm_kzalloc(&hid->dev, sizeof(*bat), GFP_KERNEL);
	if (!bat)
		return 0;
	bat->request = devm_kmalloc(&hid->dev, ATK_SIZE, GFP_KERNEL);
	if (!bat->request)
		return 0;
	bat->desc.name = devm_kasprintf(&hid->dev, GFP_KERNEL, "atk-%s-battery",
				       dev_name(&hid->dev));
	if (!bat->desc.name)
		return 0;
	bat->desc.type = POWER_SUPPLY_TYPE_BATTERY;
	bat->desc.properties = atk_props;
	bat->wireless = id->driver_data == ATK_WIRELESS;
	bat->desc.num_properties = ARRAY_SIZE(atk_props) - !bat->wireless;
	bat->desc.get_property = atk_get_property;
	bat->hid = hid;
	spin_lock_init(&bat->lock);
	init_completion(&bat->done);
	INIT_DELAYED_WORK(&bat->poll, atk_poll);
	ret = hid_hw_open(hid);
	if (ret) {
		hid_warn(hid, "battery interface open failed: %d\n", ret);
		return 0;
	}
	hid_set_drvdata(hid, bat);
	queue_delayed_work(system_freezable_wq, &bat->poll, HZ);
	return 0;
}

static void atk_remove(struct hid_device *hid)
{
	struct atk_battery *bat = hid_get_drvdata(hid);

	if (bat) {
		cancel_delayed_work_sync(&bat->poll);
		atk_forget(bat);
		hid_hw_close(hid);
	}
	hid_hw_stop(hid);
	hid_set_drvdata(hid, NULL);
}

#ifdef ATK_HAVE_HIDINPUT_RESET_RESUME
static int atk_reset_resume(struct hid_device *hid)
{
	if (hid->claimed & HID_CLAIMED_INPUT)
		hidinput_reset_resume(hid);
	return 0;
}
#endif

static const struct hid_device_id atk_devices[] = {
	{ HID_USB_DEVICE(0x373b, 0x11b6) }, /* A9 Ultimate, wired */
	{ HID_USB_DEVICE(0x373b, 0x11d9), .driver_data = ATK_WIRELESS },
	{ }
};
MODULE_DEVICE_TABLE(hid, atk_devices);

static struct hid_driver atk_driver = {
	.name = "hid-atk",
	.id_table = atk_devices,
	.probe = atk_probe,
	.remove = atk_remove,
	.raw_event = atk_raw_event,
#ifdef ATK_HAVE_HIDINPUT_RESET_RESUME
	.reset_resume = atk_reset_resume,
#endif
};
module_hid_driver(atk_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Battery reporting for ATK mice");
