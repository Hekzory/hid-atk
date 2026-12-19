# hid-atk

[![CI](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml/badge.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)
[![Kernel coverage](https://raw.githubusercontent.com/Hekzory/hid-atk/badges/coverage.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)
[![Kernel branch coverage](https://raw.githubusercontent.com/Hekzory/hid-atk/badges/branches.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)

A Linux HID driver for ATK gaming mice, including VXE models. It reports the receiver's radio link through USB and publishes a battery for recognized mice through `power_supply`. UPower and KDE Plasma can display the charge alongside other devices.

## Scope

Each feature must benefit an existing application or maintained library through a documented Linux interface. Battery reporting qualifies because UPower reads `power_supply` and KDE Plasma displays the result. Additional features are welcome when an existing consumer can use them. A private sysfs knob that would require a new client is out of scope.

For example, adding a polling-rate setting would require evidence that an existing application can discover and use the proposed interface. The ability to read or write the rate over HID alone is insufficient.

## What works

| Capability | Linux interface | Existing consumer |
| --- | --- | --- |
| Battery percentage and charging state | `power_supply` capacity and status | UPower and KDE Plasma |
| Cell voltage on A9 and F1 | `voltage_now` in µV, hwmon `in0_input` in mV | lm-sensors (`sensors -u`, in volts) |
| Receiver link, independently of mouse model | USB interface `wireless_status` | UPower uses the link to hide disconnected devices |
| Recognized wireless mouse | Battery `online` attribute | UPower restores the battery after reconnect |

Voltage in hwmon requires `CONFIG_POWER_SUPPLY_HWMON`. Link state describes connectivity, not signal strength. The receiver cannot distinguish sleep from switching the mouse off.

## Supported hardware

### Receivers

The driver reports `connected` or `disconnected` independently of the paired model. An unknown mouse retains standard HID input and link reporting. It gets no battery entry or desktop charge indicator.

- Compx Wireless mouse 8k dongle-L (`373b:11d9`) was tested on firmware 3.01, including with the mouse switched off.
- VXE 1 kHz receivers Beken (`373b:1085`) and Nordic (`3554:f58e`) are experimental. We tested both with virtual USB devices only.

### Mouse batteries

| Mouse | USB cable | 2.4 GHz receiver | CID/MID | Validation |
| --- | --- | --- | --- | --- |
| ATK Dragonfly A9 Ultimate | `373b:11b6` | `373b:11d9` | `1,3` | Tested on hardware in both modes |
| ATK F1 Ultimate 2.0 | `373b:11e4` | `373b:11d9` | `1,8` | Experimental, **hardware unverified** by this project |
| VXE Dragonfly R1 SE+ | `3554:f58f` | `373b:1085`, `3554:f58e` | `2,32` | Experimental, **hardware unverified** by this project |

The driver reports the model name `VXE R1 SE+` to UPower along with the battery percentage and charging state. It omits voltage because the extra bytes may be padding. Only the listed CID/MID is enabled. Other R1 variants can share the USB IDs. The cable and Beken receiver also match `hid-pulsar`. Only one driver can bind to a given interface at a time.

See [Acknowledgements](ACKNOWLEDGEMENTS.md) for the hardware reports and protocol research. [Reports from F1 and R1 SE+ owners](CONTRIBUTING.md#request-support) are welcome, especially the USB interface, model ID and readings while charging.

## Arch Linux and CachyOS

Version 0.6.0 checks the radio link every minute on the Compx 8K receiver while an idle mouse is still connected. Battery reads stay three minutes apart. This can help UPower hide a stale wireless entry sooner when you switch to a cable or turn the mouse off.

Install the headers that match your kernel, such as `linux-headers`, `linux-lts-headers` or `linux-cachyos-headers`. Review and install [hid-atk-dkms from the AUR](https://aur.archlinux.org/packages/hid-atk-dkms). With paru, for example:

```sh
paru -S hid-atk-dkms
```

The driver loads automatically on connection or reboot. After a first installation with a device already connected, `sudo modprobe hid-atk` loads it immediately. After an upgrade, reboot to replace a previously loaded version. A driver change can briefly interrupt mouse input. If your kernel enforces module signatures, configure DKMS signing with a trusted key before loading the module.

## Verify

Starting with v0.3.1, you can compare the module installed for the running kernel with the one currently loaded.

```sh
modinfo -F version hid-atk       # installed on disk
cat /sys/module/hid_atk/version  # loaded in memory
```

Older releases omit the version field. If the installed version is newer, reboot after a successful DKMS build. Running `modprobe` again leaves an already loaded module in place.

For receiver link status, read the USB interface on the receiver. The file appears after the first connected reply or two consecutive offline replies.

```sh
for iface in /sys/bus/hid/drivers/hid-atk/0003:*/..; do
    if [ -r "$iface/wireless_status" ]; then cat "$iface/wireless_status"; fi
done
```

For a supported mouse, wake it and allow one polling interval before checking the battery.

```sh
dkms status
cat /sys/class/power_supply/atk-*-battery/uevent
upower -e | grep '_atk_'
sensors -u | grep -A3 '^atk_'
```

The D-Bus path can change when UPower restores a device. Match the native path or model instead of assuming a fixed device category.

The battery should have `SCOPE=Device` and a capacity from 0 to 100. UPower and lm-sensors are optional. On CachyOS 7.3.8 with UPower 1.91.5 and KDE Solid 6.33, the wireless receiver reported 65% discharging and the wired mouse reported 80% charging. UPower classified both as keyboards because they also expose a keyboard interface for macros. This affects the device category.

## How it works

The module binds to the device's HID interfaces and keeps standard HID input and hidraw access. Only USB interface 1 receives queries. The driver checks for the Compx application (usage page `0xff02`, usage `0x02`) and 16-byte input and output payloads on report `0x08`. It never changes profiles, pairing or firmware. No additional daemon or hidraw permission rule is needed.

On a cable, the driver remembers the model after the first successful battery read. It checks again after a missed or invalid reply, a USB reset-resume or a new connection. Receivers can change pairings, so the driver checks the model before every wireless battery read. Unplugging either device wakes any worker waiting for a reply, avoiding the rest of the 500 ms reply timeout.

### Battery notifications

A valid `0x0A` status report with bit `0x40` set requests an early check. The driver reads the battery of a recognized mouse before publishing any change. This works across all supported transports. We observed the notification on the A9 Ultimate over USB and through the 8K receiver. Delivery on other models and on every charge change remains unverified. Periodic checks cover silent devices and missed events.

The driver groups bursts over 200 ms, waits at least one second after a normal check and spaces repeated event-driven checks at least five seconds apart. A notification during a query can schedule one follow-up. These limits also apply when firmware reports a change just after a battery read.

Starting with v0.3.1, voltage alone triggers a `power_supply` change notification once it differs by at least 25 mV from the last published value. Direct reads of `voltage_now` and hwmon still return the latest sample. Changes to capacity, charging state, connectivity or voltage availability bypass this threshold.

### Adaptive checks and USB power management

These intervals apply to battery and link queries only. The mouse's USB input rate stays unchanged.

| State while USB is active | Next scheduled check |
| --- | --- |
| Active mouse or charging battery | 60 seconds |
| Discharging with no pointer activity for at least 3 minutes, Compx 8K (`373b:11d9`) | Link every 60 seconds, battery every 3 minutes |
| Same idle state on a cable or either VXE receiver | 3 minutes |
| Fully charged over a cable | 5 minutes |
| First offline reply or transient battery query failure | 10 seconds |
| Confirmed offline receiver | 10 seconds, then 30, then 60 until it reconnects |

On the 8K receiver, the driver sends only `LINK` at 60 and 120 seconds after an idle sample. At 180 seconds it checks the link, identifies the mouse and reads its battery in one cycle. A missing intermediate reply leaves the battery deadline and the last known link state intact. A first explicit offline reply starts the usual 10-second confirmation. Recovery triggers a fresh identity and battery check.

For a mouse that stays connected and idle for an hour with no events, this schedule adds 40 receiver queries (100 total commands instead of 60). Identity and battery requests stay at 20 each. With two valid offline replies and active USB, the longest nominal wait for confirmation falls from 190 to 70 seconds. USB timing and desktop processing can add delay. Mice that sleep before the driver enters idle mode already use minute checks. These command counts do not measure battery life.

While the driver is using a longer idle or offline interval, a nonzero mouse input report requests an early check. The driver matches the pointer and battery interfaces by physical USB device, even if multiple identical receivers are connected. It stores an activity timestamp and never stores pointer coordinates. If the input interface is closed or the mouse reconnects silently, the next scheduled check picks up the change.

The driver respects the system's USB autosuspend policy. It holds an active USB device awake for the duration of a battery or link exchange. A background check never wakes a suspended USB device. The last reading can remain visible during sleep. A short runtime suspend preserves the deadlines. If only the 8K link check is overdue, the driver checks the receiver on wake and keeps the original battery deadline. System resume and reset-resume trigger a prompt full refresh. No power management rules or configuration changes are required.

### Receiver sleep and reconnect

After two explicit offline replies 10 seconds apart, the receiver reports `disconnected`. An existing battery keeps its last percentage in sysfs with `online=0` and stops reporting live voltage. A timeout alone never sets `online=0`.

Starting with 0.5.0, a single movement during an outstanding link check can trigger one early retry if the receiver still reports a disconnect or fails to answer. A successful reconnect already covers the movement. A separate power notification can still request a follow-up. Short USB sleeps preserve the 10-second confirmation interval and the five-second limit on repeated event-driven checks.

Three failed attempts to read the mouse identity or battery remove a stale battery until a valid sample arrives. A single offline reply between attempts no longer clears that failure count. A fresh reading, confirmed disconnect or change of mouse starts a new series.

On reconnect, the driver discards the offline battery and checks the new identity before publishing a fresh sample. The CID/MID must match a known model for that exact USB vendor and product, on both cable and receiver. Only recognized models receive battery requests.

## Troubleshooting

On a kernel with dynamic debug enabled and debugfs mounted, you can temporarily log query results, model detection, power events and cancellations. The driver omits raw reports. Enable tracing, reproduce the problem, then turn tracing off and inspect recent messages.

```sh
echo 'module hid_atk +p' | sudo tee /sys/kernel/debug/dynamic_debug/control
# Reproduce the issue here.
echo 'module hid_atk -p' | sudo tee /sys/kernel/debug/dynamic_debug/control
journalctl -k -b --no-pager -n 100 | grep 'hid-atk'
```

## Build and test locally

```sh
make test
make                  # use make LLVM=1 for a Clang-built kernel
sudo insmod ./hid-atk.ko
# Check the battery, pointer, buttons and scroll wheel.
sudo rmmod hid_atk
```

Use a spare input device while testing new kernel code. Loading an external module sets the kernel's out-of-tree taint flag until reboot. To remove the Arch package, unload the module and run `sudo pacman -R hid-atk-dkms`. Reconnect the receiver if the generic driver does not rebind.

## License

GPL-2.0-only. Independent project, unaffiliated with ATK or VXE.

## Warranty and support

The driver is small and only requests device information. The author does not expect problems in normal use, but kernel modules run with full system privileges. Bugs can interrupt input, destabilize the system or cause data loss. Keep a backup input device available when testing.

This software is provided **as is**, without warranty of any kind, including merchantability or fitness for a particular purpose. To the extent permitted by applicable law, the author and contributors accept no liability for damages arising from its use or inability to use it. See [GPLv2, sections 11 and 12](LICENSE).

Bug reports, patches and improvements are welcome. The maintainer will review them as time permits. No response time, fix or ongoing support is guaranteed.
