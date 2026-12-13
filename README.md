# hid-atk

[![CI](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml/badge.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)
[![Kernel coverage](https://raw.githubusercontent.com/Hekzory/hid-atk/badges/coverage.svg)](https://github.com/Hekzory/hid-atk/actions/workflows/ci.yml)

A Linux HID driver that exposes the charge level, charging state, battery voltage and wireless link state of supported ATK mice through the kernel's `power_supply` interface. UPower and desktops such as KDE Plasma can then display the battery alongside other devices.

## Scope

Each feature must benefit an existing application or maintained library through a documented Linux interface. Battery reporting qualifies because UPower reads `power_supply` and KDE Plasma displays the result. Additional features are welcome when an existing consumer can use them. A private sysfs knob that would require a new client is out of scope.

For example, adding a polling-rate setting would require evidence that an existing application can discover and use the proposed interface. The ability to read or write the rate over HID alone is insufficient.

## What works

| Capability | Linux interface | Existing consumer |
| --- | --- | --- |
| Battery percentage and charging state | `power_supply` capacity and status | UPower and KDE Plasma |
| Cell voltage | `voltage_now` in µV, hwmon `in0_input` in mV | lm-sensors (`sensors -u`, in volts) |
| Wireless link | Receiver battery's `online` attribute | UPower hides disconnected devices and restores them on reconnect |

Voltage in hwmon requires `CONFIG_POWER_SUPPLY_HWMON`. Link state describes connectivity, not signal strength. The receiver cannot distinguish sleep from switching the mouse off.

## Supported hardware

| Mouse | Connection | USB VID:PID | CID/MID |
| --- | --- | --- | --- |
| ATK Dragonfly A9 Ultimate | USB cable | `373b:11b6` | `1,3` |
| ATK Dragonfly A9 Ultimate | Compx Wireless mouse 8k dongle-L, 2.4 GHz | `373b:11d9` | `1,3` |

Several mice share this receiver ID. The driver checks the paired model before reporting a battery. Both listed connections have been tested on hardware. See [CONTRIBUTING.md](CONTRIBUTING.md) to request or add a model.

## Arch Linux and CachyOS

Install the headers that match your kernel, such as `linux-headers`, `linux-lts-headers` or `linux-cachyos-headers`. Review and install [hid-atk-dkms from the AUR](https://aur.archlinux.org/packages/hid-atk-dkms). With paru, for example:

```sh
paru -S hid-atk-dkms
sudo modprobe hid-atk
```

The USB ID alias enables automatic loading when you connect a supported device. A driver change can briefly interrupt mouse input. If your kernel enforces module signatures, configure DKMS signing with a trusted key before loading the module.

## Verify

Wake the mouse, wait a few seconds, then run:

```sh
dkms status
cat /sys/class/power_supply/atk-*-battery/uevent
upower -e | grep '_atk_'
sensors -u | grep -A3 '^atk_'
```

The D-Bus path can change when UPower restores a device. Match the native path or model instead of assuming a fixed device category.

The battery should have `SCOPE=Device` and a capacity from 0 to 100. UPower and lm-sensors are optional. On CachyOS 7.3.8 with UPower 1.91.5 and KDE Solid 6.33, the wireless receiver reported 65% discharging and the wired mouse reported 80% charging. UPower classified both as keyboards because they also expose a keyboard interface for macros. This affects the device category.

## How it works

The module binds to the device's HID interfaces and keeps standard HID input and hidraw access. Only USB interface 1 receives queries. The driver checks for 16-byte input and output payloads on report `0x08`. While connected, it checks the paired model and reads the battery roughly once per minute. The receiver also reports the radio link state. It never changes profiles, pairing or firmware. No additional daemon or hidraw permission rule is needed.

After two explicit offline replies 10 seconds apart, the driver sets `online=0`, keeps the last charge percentage in sysfs and stops reporting live voltage. It checks for reconnection every 10 seconds. An unanswered battery or identity request triggers a retry. Three consecutive misses remove the battery until a valid sample arrives. A timeout alone never sets `online=0`.

An unsupported mouse on a matching receiver will still use this driver's standard HID input path.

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
