// SPDX-License-Identifier: GPL-2.0-only
/* Receiver link and battery reporting for ATK gaming mice, including VXE models. */
#include <linux/completion.h>
#include <linux/hid.h>
#include <linux/module.h>
#include <linux/pm_runtime.h>
#include <linux/power_supply.h>
#include <linux/rculist.h>
#include <linux/usb.h>
#include <linux/workqueue.h>

#include "atk-poll.h"
#include "atk-protocol.h"

#define ATK_INTERFACE	1
#define ATK_INTERVAL	(60 * HZ)
#define ATK_RETRY	(10 * HZ)
#define ATK_COALESCE	msecs_to_jiffies(200)
#define ATK_COOLDOWN	(5 * HZ)
#define ATK_IDLE	(180 * HZ)
#define ATK_FULL	(300 * HZ)

enum atk_hint {
	ATK_NO_HINT,
	ATK_MOTION_HINT,
	ATK_POWER_HINT,
};

struct atk_battery {
	const struct atk_model *model;
	struct power_supply *supply;
	struct power_supply_desc desc;
	unsigned int misses;
	bool online;
	int voltage_uv;
	int notified_uv;
	int percent;
	int status;
};

struct atk_device {
	struct hid_device *hid;
	struct usb_device *usb;
	struct list_head node;
	struct delayed_work poll;
	struct completion done;
	spinlock_t lock; /* protects command completion and poll scheduling */
	u8 pending;
	u8 reply[4];
	u8 *request;
	unsigned long poll_at;
	unsigned long battery_at; /* independent deadline during split idle */
	bool split_idle;
	unsigned long refresh_after;
	enum atk_hint refresh_pending;
	bool reidentify;
	bool paused;
	bool runtime_sleep;
	bool wake_on_input;
	unsigned long last_input;

	enum atk_transport transport;
	struct usb_interface *receiver; /* NULL on a wired mouse */
	unsigned int offline_count;
	struct atk_battery battery;
};

/* A pointer report may arrive on a sibling of the vendor interface. */
static LIST_HEAD(atk_mice);
static DEFINE_MUTEX(atk_mice_lock);

/* The two optional properties bound the common range. */
static const enum power_supply_property atk_props[] = {
	POWER_SUPPLY_PROP_ONLINE, /* Receivers only */
	POWER_SUPPLY_PROP_SCOPE,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_VOLTAGE_NOW, /* Only for models with known units */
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

/* Called under lock. The first event can only bring the deadline forward.
 * During a poll the worker consumes the hint when it rearms the timer.
 */
static void atk_refresh(struct atk_device *atk, enum atk_hint hint)
{
	unsigned long now = jiffies;
	unsigned long when = now + ATK_COALESCE;

	/* A power event still needs a follow-up if the link comes back. */
	if (atk->refresh_pending) {
		if (hint == ATK_POWER_HINT)
			atk->refresh_pending = hint;
		return;
	}
	atk->refresh_pending = hint;
	if (time_before(when, atk->refresh_after))
		when = atk->refresh_after;
	if (!atk->paused && time_before(when, atk->poll_at))
		mod_delayed_work(system_freezable_wq, &atk->poll, when - now);
}

static void atk_activity(struct usb_device *usb)
{
	struct atk_device *atk;
	unsigned long flags, now = jiffies;

	rcu_read_lock();
	list_for_each_entry_rcu(atk, &atk_mice, node) {
		if (atk->usb != usb)
			continue;
		/* Keep the high-rate path read-only between one-second ticks. */
		if (time_before(now, READ_ONCE(atk->last_input) + HZ) &&
		    !READ_ONCE(atk->wake_on_input))
			break;
		spin_lock_irqsave(&atk->lock, flags);
		WRITE_ONCE(atk->last_input, now);
		if (atk->wake_on_input && (!atk->paused || atk->runtime_sleep)) {
			WRITE_ONCE(atk->wake_on_input, false);
			hid_dbg(atk->hid, "pointer activity, refreshing battery\n");
			atk_refresh(atk, ATK_MOTION_HINT);
		}
		spin_unlock_irqrestore(&atk->lock, flags);
		break;
	}
	rcu_read_unlock();
}

static int atk_raw_event(struct hid_device *hid, struct hid_report *report,
			 u8 *data, int size)
{
	struct atk_device *atk = hid_get_drvdata(hid);
	unsigned long flags;
	int offset = !!report->id;

	if (report->type == HID_INPUT_REPORT && report->application == HID_GD_MOUSE &&
	    hid_is_usb(hid) && size > offset && memchr_inv(data + offset, 0, size - offset))
		atk_activity(interface_to_usbdev(to_usb_interface(hid->dev.parent)));

	if (!atk || report->id != ATK_REPORT_ID)
		return 0;

	spin_lock_irqsave(&atk->lock, flags);
	if (atk->pending && atk_valid_reply(data, size, atk->pending, atk->transport)) {
		memcpy(atk->reply, data + 6, sizeof(atk->reply));
		atk->pending = 0;
		complete(&atk->done);
	} else if (!atk->paused && atk->refresh_pending != ATK_POWER_HINT &&
		   atk_power_event(data, size, READ_ONCE(atk->battery.model))) {
		hid_dbg(hid, "power notification received\n");
		atk_refresh(atk, ATK_POWER_HINT);
	}
	spin_unlock_irqrestore(&atk->lock, flags);
	return 0; /* Preserve delivery to hidraw and the input subsystem. */
}

/* Only the polling worker sends requests. The USB buffer must be DMA safe. */
static bool atk_query(struct atk_device *atk, u8 command, u8 *payload)
{
	unsigned long flags;
	bool ok;
	int ret;

	memset(atk->request, 0, ATK_SIZE);
	atk->request[0] = ATK_REPORT_ID;
	atk->request[1] = command;
	atk->request[ATK_SIZE - 1] = ATK_SUM - ATK_REPORT_ID - command;

	spin_lock_irqsave(&atk->lock, flags);
	if (atk->paused) {
		spin_unlock_irqrestore(&atk->lock, flags);
		return false;
	}
	reinit_completion(&atk->done);
	atk->pending = command;
	spin_unlock_irqrestore(&atk->lock, flags);

	ret = hid_hw_raw_request(atk->hid, ATK_REPORT_ID, atk->request,
				 ATK_SIZE, HID_OUTPUT_REPORT, HID_REQ_SET_REPORT);
	ok = ret == ATK_SIZE &&
		wait_for_completion_timeout(&atk->done, msecs_to_jiffies(500));

	spin_lock_irqsave(&atk->lock, flags);
	atk->pending = 0;
	ok = ok && !atk->paused;
	if (ok)
		memcpy(payload, atk->reply, sizeof(atk->reply));
	spin_unlock_irqrestore(&atk->lock, flags);
	hid_dbg(atk->hid, "query 0x%02x: transfer=%d valid_reply=%d\n",
		command, ret, ok);
	return ok;
}

static void atk_forget(struct atk_battery *bat)
{
	if (bat->supply)
		power_supply_unregister(bat->supply);
	bat->supply = NULL;
	WRITE_ONCE(bat->model, NULL);
	bat->misses = 0;
	bat->online = false;
}

static bool atk_disconnected(struct atk_device *atk)
{
	return atk->receiver &&
	       atk->receiver->wireless_status == USB_WIRELESS_STATUS_DISCONNECTED;
}

/* The receiver answers even if there is no supported mouse or battery. */
static bool atk_receiver_ready(struct atk_device *atk)
{
	struct atk_battery *bat = &atk->battery;
	u8 link[4];

	if (!atk_query(atk, ATK_LINK, link)) {
		/* Keep a confirmed disconnect until a positive link reply. */
		atk->offline_count = 0;
		return !atk_disconnected(atk);
	}
	if (link[0]) {
		atk->offline_count = 0;
		/* Never bring a previous pairing's stale battery back online. */
		if (bat->supply && !bat->online)
			atk_forget(bat);
		usb_set_wireless_status(atk->receiver, USB_WIRELESS_STATUS_CONNECTED);
		return true;
	}

	if (atk->offline_count < 4)
		atk->offline_count++;
	if (atk->offline_count == 1)
		return false;

	/* An unconfirmed link loss is not a successful battery sample. */
	bat->misses = 0;
	usb_set_wireless_status(atk->receiver, USB_WIRELESS_STATUS_DISCONNECTED);
	if (bat->supply && bat->online) {
		WRITE_ONCE(bat->online, false);
		WRITE_ONCE(bat->voltage_uv, 0);
		bat->notified_uv = 0;
		WRITE_ONCE(bat->status, POWER_SUPPLY_STATUS_UNKNOWN);
		power_supply_changed(bat->supply);
	}
	return false;
}

static unsigned long atk_poll_mouse(struct atk_device *atk, bool reidentify)
{
	struct atk_battery *bat = &atk->battery;
	struct power_supply_config cfg = { .drv_data = bat };
	const struct atk_model *model = bat->model;
	u8 payload[4], percent, charging;
	int status, voltage_uv;
	bool changed;

	/* A receiver can change pairings between any two samples. Reuse only
	 * a confirmed wired identity until a USB reset or a missed reply.
	 */
	if (atk->receiver || !model || bat->misses || reidentify) {
		if (!atk_query(atk, ATK_IDENTITY, payload))
			goto missed;
		model = atk_find_model(atk->transport, payload[0], payload[1]);
		if (bat->model != model) {
			atk_forget(bat);
			hid_dbg(atk->hid, "model: %s\n", model ? model->name : "unknown");
		}
		if (!model)
			return ATK_INTERVAL;
	}
	if (!atk_query(atk, ATK_POWER, payload))
		goto missed;

	bat->misses = 0;
	percent = payload[0];
	charging = payload[1];
	voltage_uv = model->has_voltage ? atk_voltage_uv(payload) : 0;
	status = charging ? POWER_SUPPLY_STATUS_CHARGING :
			    POWER_SUPPLY_STATUS_DISCHARGING;
	if (percent == 100 && charging)
		status = POWER_SUPPLY_STATUS_FULL;

	changed = bat->percent != percent || bat->status != status ||
		  atk_voltage_changed(bat->notified_uv, voltage_uv) || !bat->online;
	if (changed || !bat->supply)
		bat->notified_uv = voltage_uv;
	WRITE_ONCE(bat->online, true);
	WRITE_ONCE(bat->voltage_uv, voltage_uv);
	WRITE_ONCE(bat->percent, percent);
	WRITE_ONCE(bat->status, status);
	if (!bat->supply) {
		WRITE_ONCE(bat->model, model);
		bat->desc.properties = &atk_props[!atk->receiver];
		bat->desc.num_properties = ARRAY_SIZE(atk_props) - !atk->receiver -
					   !model->has_voltage;
		bat->supply = power_supply_register(&atk->hid->dev, &bat->desc, &cfg);
		if (IS_ERR(bat->supply)) {
			dev_warn_ratelimited(&atk->hid->dev,
					     "battery registration failed: %ld\n",
					     PTR_ERR(bat->supply));
			bat->supply = NULL;
		}
	} else if (changed) {
		power_supply_changed(bat->supply);
	}
	return ATK_INTERVAL;

missed:
	/* Tolerate a transient timeout. Never synthesize a 0% reading. */
	if (READ_ONCE(atk->paused) || ++bat->misses < 3)
		return ATK_RETRY;
	atk_forget(bat);
	return ATK_INTERVAL;
}

/* USB interfaces can be runtime-idle even while their parent is active.
 * Hold the physical device across the entire request and interrupt reply.
 */
static bool atk_get_active(struct device *dev)
{
	if (!IS_ENABLED(CONFIG_PM))
		return true;
#ifdef ATK_PM_HAS_IGN_USAGE_COUNT
	return pm_runtime_get_if_active(dev, true) > 0;
#else
	return pm_runtime_get_if_active(dev) > 0;
#endif
}

/* Called under lock after a poll. Keep failures and first-offline confirmation
 * on the short retry interval. Only slow down confirmed, stable states.
 */
static unsigned long atk_next_delay(struct atk_device *atk, unsigned long delay)
{
	struct atk_battery *bat = &atk->battery;

	if (atk_disconnected(atk)) {
		WRITE_ONCE(atk->wake_on_input, true);
		if (atk->offline_count <= 2)
			return ATK_RETRY;
		return atk->offline_count == 3 ? 30 * HZ : ATK_INTERVAL;
	}
	if (delay != ATK_INTERVAL || !bat->supply)
		return delay;
	if (!atk->receiver && bat->status == POWER_SUPPLY_STATUS_FULL)
		return ATK_FULL;
	if (bat->status == POWER_SUPPLY_STATUS_DISCHARGING &&
	    time_after_eq(jiffies, atk->last_input + ATK_IDLE)) {
		WRITE_ONCE(atk->wake_on_input, true);
		return ATK_IDLE;
	}
	return delay;
}

static void atk_poll(struct work_struct *work)
{
	struct atk_device *atk = container_of(to_delayed_work(work),
					      struct atk_device, poll);
	unsigned long delay = ATK_RETRY;
	unsigned long flags, cooldown, now;
	bool refresh, reidentify, active, link_only;

	spin_lock_irqsave(&atk->lock, flags);
	atk->poll_at = jiffies;
	refresh = atk->refresh_pending;
	atk->refresh_pending = ATK_NO_HINT;
	link_only = atk->split_idle && !refresh &&
		    atk_idle_delay(atk->poll_at, atk->battery_at, ATK_INTERVAL);
	/* A link check alone cannot satisfy a movement or power hint. */
	WRITE_ONCE(atk->wake_on_input, link_only || atk_disconnected(atk));
	reidentify = atk->reidentify;
	atk->reidentify = false;
	spin_unlock_irqrestore(&atk->lock, flags);

	active = atk_get_active(&atk->usb->dev);
	if (active) {
		if (atk->receiver && !atk_receiver_ready(atk))
			link_only = false; /* Confirm loss, then resample on recovery. */
		else if (link_only)
			delay = ATK_INTERVAL;
		else
			delay = atk_poll_mouse(atk, reidentify);
		pm_runtime_put_autosuspend(&atk->usb->dev);
	}

	/* Rate-limit repeated hints. Preserve the full retry interval for a
	 * first offline reply or a failed query, but allow early wake-ups.
	 */
	cooldown = refresh ? ATK_COOLDOWN : HZ;
	if (delay == ATK_RETRY && !atk_disconnected(atk))
		cooldown = ATK_RETRY;

	spin_lock_irqsave(&atk->lock, flags);
	now = jiffies;
	if (active && link_only) {
		/* Even a dropped intermediate LINK leaves the sample due on time. */
		delay = atk_idle_delay(now, atk->battery_at, ATK_INTERVAL);
	} else if (active) {
		/* A successful reconnect already covers any in-flight movement. */
		if (!atk_disconnected(atk)) {
			WRITE_ONCE(atk->wake_on_input, false);
			if (atk->refresh_pending == ATK_MOTION_HINT)
				atk->refresh_pending = ATK_NO_HINT;
		}
		delay = atk_next_delay(atk, delay);
		/* Only the 8K receiver is verified to answer LINK independently. */
		atk->split_idle = delay == ATK_IDLE && atk->transport == ATK_DONGLE_8K;
		if (atk->split_idle) {
			atk->battery_at = now + delay;
			delay = ATK_INTERVAL;
		}
	} else {
		/* A hint consumed just as USB went idle still needs a full retry. */
		atk->split_idle = link_only;
		atk->reidentify |= reidentify;
	}
	atk->refresh_after = now + cooldown;
	if (atk->refresh_pending && delay > cooldown)
		delay = cooldown;
	atk->poll_at = now + delay;
	if (!atk->paused) {
		hid_dbg(atk->hid, "next check in %u ms\n", jiffies_to_msecs(delay));
		queue_delayed_work(system_freezable_wq, &atk->poll, delay);
	}
	spin_unlock_irqrestore(&atk->lock, flags);
}

static bool atk_has_reports(struct hid_device *hid)
{
	struct hid_report *in, *out;

	in = hid->report_enum[HID_INPUT_REPORT].report_id_hash[ATK_REPORT_ID];
	out = hid->report_enum[HID_OUTPUT_REPORT].report_id_hash[ATK_REPORT_ID];
	return in && out && in->size == 128 && out->size == 128 &&
	       in->application == 0xff020002 && out->application == 0xff020002;
}

static int atk_probe(struct hid_device *hid, const struct hid_device_id *id)
{
	struct atk_device *atk;
	struct atk_battery *bat;
	struct usb_interface *intf;
	int ret;

	hid_set_drvdata(hid, NULL);
	hid->quirks |= HID_QUIRK_INPUT_PER_APP;
	ret = hid_parse(hid);
	if (ret)
		return ret;

	/* The HID ID matches all interfaces. Keep generic input on each. */
	ret = hid_hw_start(hid, HID_CONNECT_DEFAULT);
	if (ret || !hid_is_usb(hid))
		return ret;

	intf = to_usb_interface(hid->dev.parent);
	if (intf->cur_altsetting->desc.bInterfaceNumber != ATK_INTERFACE ||
	    !atk_has_reports(hid))
		return 0;

	atk = devm_kzalloc(&hid->dev, sizeof(*atk), GFP_KERNEL);
	if (!atk)
		return 0;
	atk->request = devm_kmalloc(&hid->dev, ATK_SIZE, GFP_KERNEL);
	if (!atk->request)
		return 0;
	bat = &atk->battery;
	bat->desc.name = devm_kasprintf(&hid->dev, GFP_KERNEL, "atk-%s-battery",
				       dev_name(&hid->dev));
	if (!bat->desc.name)
		return 0;
	bat->desc.type = POWER_SUPPLY_TYPE_BATTERY;
	atk->transport = id->driver_data;
	if (atk->transport & ATK_RECEIVERS)
		atk->receiver = intf;
	bat->desc.get_property = atk_get_property;
	atk->hid = hid;
	atk->usb = interface_to_usbdev(intf);
	spin_lock_init(&atk->lock);
	init_completion(&atk->done);
	INIT_DELAYED_WORK(&atk->poll, atk_poll);
	ret = hid_hw_open(hid);
	if (ret) {
		hid_warn(hid, "battery interface open failed: %d\n", ret);
		return 0;
	}
	atk->poll_at = jiffies + HZ;
	atk->refresh_after = atk->poll_at;
	atk->last_input = jiffies;
	hid_dbg(hid, "starting %s battery polling\n", atk->receiver ? "receiver" : "wired");
	hid_set_drvdata(hid, atk);
	mutex_lock(&atk_mice_lock);
	list_add_rcu(&atk->node, &atk_mice);
	mutex_unlock(&atk_mice_lock);
	queue_delayed_work(system_freezable_wq, &atk->poll, HZ);
	return 0;
}

static void atk_pause(struct atk_device *atk, bool runtime)
{
	unsigned long flags;

	spin_lock_irqsave(&atk->lock, flags);
	WRITE_ONCE(atk->paused, true);
	atk->runtime_sleep = runtime;
	if (atk->pending) {
		hid_dbg(atk->hid, "cancelling query 0x%02x\n", atk->pending);
		complete(&atk->done);
	}
	spin_unlock_irqrestore(&atk->lock, flags);
	cancel_delayed_work_sync(&atk->poll);
}

static void atk_remove(struct hid_device *hid)
{
	struct atk_device *atk = hid_get_drvdata(hid);

	if (atk) {
		mutex_lock(&atk_mice_lock);
		list_del_rcu(&atk->node);
		mutex_unlock(&atk_mice_lock);
		atk_pause(atk, false);
		synchronize_rcu();
		atk_forget(&atk->battery);
		if (atk->receiver)
			usb_set_wireless_status(atk->receiver, USB_WIRELESS_STATUS_NA);
		hid_hw_close(hid);
	}
	hid_hw_stop(hid);
	hid_set_drvdata(hid, NULL);
}

static int atk_suspend(struct hid_device *hid, pm_message_t message)
{
	struct atk_device *atk = hid_get_drvdata(hid);

	if (atk)
		atk_pause(atk, PMSG_IS_AUTO(message));
	return 0;
}

static int atk_restart(struct hid_device *hid, bool reset)
{
	struct atk_device *atk = hid_get_drvdata(hid);
	unsigned long flags, delay = ATK_COALESCE, now;

	if (!atk)
		return 0;
	spin_lock_irqsave(&atk->lock, flags);
	now = jiffies;
	/* Runtime sleep preserves both the normal deadline and the earliest
	 * allowed retry, including when a notification was already queued.
	 */
	if (atk->runtime_sleep && !reset) {
		if (time_after(atk->refresh_after, now + delay))
			delay = atk->refresh_after - now;
		if ((!atk->wake_on_input || atk->split_idle) && !atk->refresh_pending &&
		    time_after(atk->poll_at, now + delay))
			delay = atk->poll_at - now;
	} else {
		atk->split_idle = false;
		atk->refresh_after = now + ATK_COALESCE;
	}
	if (reset && !atk->receiver)
		atk->reidentify = true;
	WRITE_ONCE(atk->paused, false);
	atk->runtime_sleep = false;
	atk->poll_at = now + delay;
	mod_delayed_work(system_freezable_wq, &atk->poll, delay);
	spin_unlock_irqrestore(&atk->lock, flags);
	return 0;
}

static int atk_resume(struct hid_device *hid)
{
	return atk_restart(hid, false);
}

static int atk_reset_resume(struct hid_device *hid)
{
#ifdef ATK_HAVE_HIDINPUT_RESET_RESUME
	if (hid->claimed & HID_CLAIMED_INPUT)
		hidinput_reset_resume(hid);
#endif
	return atk_restart(hid, true);
}

static const struct hid_device_id atk_devices[] = {
	{ HID_USB_DEVICE(0x373b, 0x11b6), .driver_data = ATK_A9_USB },
	{ HID_USB_DEVICE(0x373b, 0x11d9), .driver_data = ATK_DONGLE_8K },
	/* F1 Ultimate 2.0 and VXE R1 SE+ hardware unverified locally. */
	{ HID_USB_DEVICE(0x373b, 0x11e4), .driver_data = ATK_F1_V2_USB },
	{ HID_USB_DEVICE(0x3554, 0xf58f), .driver_data = VXE_R1_USB },
	{ HID_USB_DEVICE(0x373b, 0x1085), .driver_data = VXE_R1_BEKEN },
	{ HID_USB_DEVICE(0x3554, 0xf58e), .driver_data = VXE_R1_NORDIC },
	{ }
};
MODULE_DEVICE_TABLE(hid, atk_devices);

static struct hid_driver atk_driver = {
	.name = "hid-atk",
	.id_table = atk_devices,
	.probe = atk_probe,
	.remove = atk_remove,
	.raw_event = atk_raw_event,
	.suspend = atk_suspend,
	.resume = atk_resume,
	.reset_resume = atk_reset_resume,
};
module_hid_driver(atk_driver);

MODULE_LICENSE("GPL");
MODULE_VERSION(__stringify(ATK_VERSION));
MODULE_DESCRIPTION("Receiver link and battery reporting for ATK gaming mice, including VXE models");
