# hid-atk

[![CI](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml/badge.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)
[![Kernel coverage](https://raw.githubusercontent.com/Hekzory/hid-atk/badges/coverage.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)

A Linux HID driver for ATK mice and the Compx 8K Dongle-L. It reports the receiver's radio link through USB and publishes a battery for recognized mice through `power_supply`. UPower and KDE Plasma can display the charge alongside other devices.

## Scope

Each feature must benefit an existing application or maintained library through a documented Linux interface. Battery reporting qualifies because UPower reads `power_supply` and KDE Plasma displays the result. Additional features are welcome when an existing consumer can use them. A private sysfs knob that would require a new client is out of scope.

For example, adding a polling-rate setting would require evidence that an existing application can discover and use the proposed interface. The ability to read or write the rate over HID alone is insufficient.

## What works

| Capability | Linux interface | Existing consumer |
| --- | --- | --- |
| Battery percentage and charging state | `power_supply` capacity and status | UPower and KDE Plasma |
| Cell voltage | `voltage_now` in µV, hwmon `in0_input` in mV | lm-sensors (`sensors -u`, in volts) |
| Receiver link, independently of mouse model | USB interface `wireless_status` | [UPower](https://gitlab.freedesktop.org/upower/upower/-/blob/v1.91.5/src/linux/up-device-supply.c#L514-536) uses the link to hide disconnected devices |
| Recognized wireless mouse | Battery `online` attribute | UPower restores the battery after reconnect |

Voltage in hwmon requires `CONFIG_POWER_SUPPLY_HWMON`. Link state describes connectivity, not signal strength. The receiver cannot distinguish sleep from switching the mouse off.

## Supported hardware

### Receiver

**Compx Wireless mouse 8k dongle-L (`373b:11d9`)** reports `connected` or `disconnected` for any paired model that uses the receiver's Compx link protocol. This was tested on receiver firmware 3.01, including with the mouse switched off. An unknown mouse retains standard HID input and link reporting. It gets no battery entry or desktop charge indicator.

### Mouse batteries

| Mouse | USB cable | 2.4 GHz receiver | CID/MID | Validation |
| --- | --- | --- | --- | --- |
| ATK Dragonfly A9 Ultimate | `373b:11b6` | `373b:11d9` | `1,3` | Tested on hardware in both modes |
| ATK F1 Ultimate 2.0 | `373b:11e4` | `373b:11d9` | `1,8` | Experimental, **hardware unverified** by this project |

The F1 uses the same charge, charging flag and voltage format. [OpenMouse](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/atk/index.ts#L1055-L1062) documents its identity on this receiver, [FerrisPulse](https://github.com/Ferris-echo/FerrisPulse/blob/457be39fddfc0f5061bd52c46db587572b35e5e5/docs/HARDWARE_PROTOCOLS.md#L94-L99) describes the power frame and [Vigil Watt](https://github.com/evren-oct/vigil-watt/blob/c97adc389b60b0e945a62cddacbaaace39887723/docs/hardware/brands/atk.md#L409-L428) reports wired and wireless observations. Our F1 tests use synthetic HID devices. Reports from F1 owners are welcome, especially the USB interface, model ID and readings while charging. See [CONTRIBUTING.md](CONTRIBUTING.md).

## Arch Linux and CachyOS

Install the headers that match your kernel, such as `linux-headers`, `linux-lts-headers` or `linux-cachyos-headers`. Review and install [hid-atk-dkms from the AUR](https://aur.archlinux.org/packages/hid-atk-dkms). With paru, for example:

```sh
paru -S hid-atk-dkms
```

The driver loads automatically on connection or reboot. After a first installation with a device already connected, `sudo modprobe hid-atk` loads it immediately. After an upgrade, reboot to replace a previously loaded version. A driver change can briefly interrupt mouse input. If your kernel enforces module signatures, configure DKMS signing with a trusted key before loading the module.

## Verify

For receiver link status, read the USB interface on the receiver. The file appears after the first connected reply or two consecutive offline replies.

```sh
for iface in /sys/bus/hid/devices/0003:373B:11D9.*/..; do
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

The module binds to the device's HID interfaces and keeps standard HID input and hidraw access. Only USB interface 1 receives queries. The driver checks for the Compx application (usage page `0xff02`, usage `0x02`) and 16-byte input and output payloads on report `0x08`. While connected, it checks the paired model and reads the battery roughly once per minute. The receiver also reports the radio link state. It never changes profiles, pairing or firmware. No additional daemon or hidraw permission rule is needed.

After two explicit offline replies 10 seconds apart, the receiver reports `disconnected`. An existing battery keeps its last percentage in sysfs with `online=0` and stops reporting live voltage. It checks for reconnection every 10 seconds. An unanswered battery or identity request triggers a retry. Three consecutive misses remove the battery until a valid sample arrives. A timeout alone never sets `online=0`.

On reconnect, the driver discards the offline battery and checks the new identity before publishing a fresh sample. A wired mouse must match both its USB product and its CID/MID. Only recognized models receive battery requests.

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

GPL-2.0-only. Independent project, unaffiliated with ATK.

## Warranty and support

The driver is small and only requests device information. The author does not expect problems in normal use, but kernel modules run with full system privileges. Bugs can interrupt input, destabilize the system or cause data loss. Keep a backup input device available when testing.

This software is provided **as is**, without warranty of any kind, including merchantability or fitness for a particular purpose. To the extent permitted by applicable law, the author and contributors accept no liability for damages arising from its use or inability to use it. See [GPLv2, sections 11 and 12](LICENSE).

Bug reports, patches and improvements are welcome. The maintainer will review them as time permits. No response time, fix or ongoing support is guaranteed.
