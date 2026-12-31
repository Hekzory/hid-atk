# Contributing to hid-atk

## Propose a capability

For a new capability, include all of the following in the issue or pull request:

- Name an existing, maintained application or library and the user-visible benefit. Link to the relevant documentation or code.
- Identify the Linux interface and units it already consumes. Explain how the application discovers the device and the property.
- Provide reproducible steps and results with that application or library, including its version. Verify the actual behavior beyond the presence of a sysfs file.
- Describe the hardware and transport tested, failure behavior and interaction with other HID clients.

For example, `POWER_SUPPLY_PROP_CAPACITY` feeds UPower and the Plasma battery panel. A new vendor-specific attribute with no existing consumer does not qualify. If the consumer also needs a change, establish support there first.


## Request support

Open a GitHub issue with the model printed on the mouse, the connection mode, `uname -r`, the relevant line from `lsusb`, and the battery reading from the manufacturer's utility if available. Include the mouse and receiver firmware versions if known. Treat wired USB, wireless receivers and Bluetooth as separate transports.

Include the loaded version from `/sys/module/hid_atk/version` if available. See [Troubleshooting](README.md#troubleshooting) for optional dynamic debug logging. Remove serial numbers, hostnames and account details from logs. A short excerpt from `journalctl -k -b --no-pager -n 100` is enough. Avoid full input traces, which can contain keystrokes.

## Confirm the protocol

1. Identify the vendor interface and inspect its HID report descriptor. For the supported receivers, interface 1 uses application 0xff02/0x02 and exposes report ID `0x08` with 16-byte input and output payloads.
2. Confirm the protocol from vendor documentation or a capture of your own device's battery queries. Only use commands known to be reads for that device. A shared vendor ID or product name is insufficient evidence.
3. For the existing Compx protocol, the 17-byte frame includes the report ID. Byte 1 is the command, byte 5 the payload length and bytes 6 and 7 the first two values. All bytes sum to `0x55` modulo 256. The identity response (`0x10`) supplies CID and MID. The power response (`0x04`) supplies percent and charging flag. On the A9, bytes 8 and 9 carry big-endian millivolts despite the reported length of two. Verify these bytes against measured readings for new hardware. The receiver link reply (`0x03`) starts with zero for offline or one for online. Record the declared length and redact any trailing RF identifier.
4. Compare readings with the device utility. Include the two sanitized replies and the test results in the pull request. Identify anything you could not test.
5. Credit external measurements in [ACKNOWLEDGEMENTS.md](ACKNOWLEDGEMENTS.md). Name the contributor or project, link to the specific revision and describe what it establishes for each transport. Keep research-only devices out of the support table.

## Change the driver

- Add the supported transport flags, verified CID, MID and display name to `atk_models` in `atk-protocol.h`. Enable `has_voltage` only with measurements for every listed transport. Mark models without local hardware validation as `hardware unverified`. Add protocol fixtures to `tests/protocol.c`, exercise each transport in `tests/vm` and update the support table in `README.md`.
- Give each new USB VID/PID its own `atk_transport` flag and map it in `atk_devices` in `hid-atk.c` only after confirming compatibility. Include receivers in `ATK_RECEIVERS`. The driver binds to every HID interface on that USB ID. Test that unrelated models sharing the USB ID or CID/MID do not receive power queries.
- Keep receiver link reporting independent of the paired model. Test `wireless_status` before pairing, with an unknown model and after switching models. Keep unknown models out of the battery list. Preserve pointer, keyboard, media keys and hidraw. Keep all device commands read-only.
- Enable independent idle link checks per receiver transport. Include evidence that it answers `LINK` with the mouse switched off, check natural sleep and reconnect on hardware, and test the command sequence in QEMU. Only `373b:11d9` currently qualifies. Both VXE receivers keep combined checks.

## Handle protocol differences

Power notifications are handled by the shared protocol code. Adding a model requires no separate proof that it sends events. A device that stays silent continues to work through polling. For status command `0x0A`, treat the first payload byte (`p[6]`) as a bitmask and schedule a check only when its power bit (`0x40`) is set. Keep the normal identity checks, retry timing and battery query.

Use `ignore_power_events` only for a demonstrated incompatibility. Include the affected VID/PID, CID/MID, transport, firmware, a sanitized exchange and a regression test. Limit the exception to the affected hardware. If only one transport or firmware is affected, narrow the match accordingly. Keep the common behavior for all other devices.

## Validate

Run `make test` and `make W=1` (add `LLVM=1` for a Clang kernel). Test the local module using the README instructions with a backup input device available.

Check the model, capacity and status in sysfs and UPower. Exercise movement, wheel, buttons, sleep/wake, unplug/replug and module removal. Check charging if the transport permits it. Confirm the battery disappears on receiver removal and normal input returns after unloading. Report the tested kernel and firmware, and distinguish physical tests from sample-based tests.

Submit a focused pull request explaining the hardware, change and verification. Leave release version changes to the maintainer. Contributions use GPL-2.0-only.

## Reproduce CI

Run `make sanitize CC=gcc` and `make sanitize CC=clang`. Both builds use ASan, UBSan and fatal compiler warnings. They check protocol frames and exercise the idle scheduler with simulated time around counter wrap, late replies and coincident deadlines.

For each kernel series, use a fresh directory on an x86-64 Linux host with GCC, standard kernel build tools, jq, curl, cpio, static BusyBox, Python 3 and QEMU system x86 installed. The kernel build script configures the directory as a disposable test kernel. Do not point it at a system kernel tree.

```sh
export KERNEL_DIR="$(mktemp -d)/linux"
tests/vm/build-kernel.sh stable   # repeat with longterm in a fresh directory
COVERAGE_GATE=1 make integration
```

Use an explicit `KERNEL_DIR` for integration tests. The installed headers used by `make` do not contain the bootable guest kernel. To repeat the stable run with KASAN and lockdep, use `SANITIZE_KERNEL=1 tests/vm/build-kernel.sh stable` in a fresh kernel directory, then run `make integration` without the coverage gate. Use another fresh directory with `SANITIZE_KERNEL=kcsan` for the two-CPU race detection job. The guest enables KCSAN through debugfs and verifies its status before loading the driver.

The KCSAN job boots twice. The first pass uses QEMU instruction counting to accelerate long waits. The second runs a shorter stress test on two parallel TCG threads without instruction counting. It exercises pointer input and sysfs reads while unbinding and rebinding the vendor interface during link, identity and battery requests.

CI also builds the module on two older LTS branches, the current mainline tag and stable ARM64. These checks stop after compilation and linking. Use a separate directory for each command. The first check requires Sparse and the ARM64 build uses Clang, LLD and LLVM tools.

```sh
KERNEL_DIR="$(mktemp -d)/linux" BUILD_ONLY=1 SPARSE=1 tests/vm/build-kernel.sh 6.6
KERNEL_DIR="$(mktemp -d)/linux" BUILD_ONLY=1 tests/vm/build-kernel.sh 6.12
KERNEL_DIR="$(mktemp -d)/linux" BUILD_ONLY=1 tests/vm/build-kernel.sh mainline
KERNEL_DIR="$(mktemp -d)/linux" BUILD_ONLY=1 ARCH=arm64 LLVM=1 tests/vm/build-kernel.sh stable
```

QEMU boots a minimal kernel with dummy_hcd and USB HID gadgets for all supported receivers and wired USB IDs. The test loads the real module inside the guest, checks pointer events, battery properties, hwmon voltage and link transitions, simulates bad replies and timeouts, then disconnects the device and unloads the driver. A guest helper invokes the driver's reset-resume callbacks and verifies that the next wired check requests a fresh identity. This tests callback handling without suspending the VM.

The guest replays [the A9 event](tests/power-event.h) and synthetic combined flags. It tests bursts, malformed reports, events during an outstanding query, the fallback interval, offline confirmation and unplugging with a refresh queued. It also verifies the loaded module version and checks the dynamic debug log for cancellation when unplugged during a query.

The runtime PM tests allow autosuspend during a pending request, check short and extended sleeps and verify that notifications cannot shorten the retry limits after resume. The guest helper exercises the system suspend and resume callbacks during a pending request. The suite checks the idle and full-charge intervals, intermittent link loss between failed reads, movement during a link request, receiver backoff and isolation between two identical receivers. A synthetic burst checks that exactly 8,000 pointer callbacks run without extra polling. It does not measure real input latency.

The 8K idle test verifies two complete cycles of link-only checks at 60 and 120 seconds and a combined check at 180 seconds. It crosses a link deadline during USB sleep, drops a reply, injects power and motion reports during a link query and changes the paired model after a disconnect. Fault injection also checks that an inactive USB device cannot turn an event-driven battery retry into a link-only check.

The three-interface 8K receiver fixture uses static report descriptors from a physical `373b:11d9` and synthetic input. It checks both pointer reports, 16-bit motion, both scroll axes, side buttons, macro and media keys and hidraw delivery. A wrong vendor page, report size or interface number must prevent vendor requests while preserving pointer input.

A second pass relinks the same instrumented driver object with test-only wrappers for `hid_hw_open`, `pm_runtime_get_if_active`, `power_supply_register` and `power_supply_changed`. It verifies that input survives an unavailable vendor interface, an inactive USB device skips a poll and battery registration recovers after an allocation failure. It counts change notifications across the 25 mV threshold and checks exact readings in sysfs and hwmon. The wrappers and helper stay in the VM test build.

The badges report executable lines and branch outcomes measured by kernel gcov in the driver and the protocol and polling headers. Standard stable and longterm builds require 100% line coverage and at least 80% branch coverage before rounding. Branch totals vary with compiler and kernel macros. Sanitizer builds report coverage separately. Both badges update only after successful runs on main.

The Arch Linux job runs `tests/dkms.sh` as root inside a disposable `archlinux:base-devel` container with `dkms` and `linux-headers`. It stages the source files shipped in the AUR package, builds against the installed headers, installs into a temporary module tree, checks version and HID aliases, then uninstalls and removes the module. Keep the expected alias list in sync when adding USB IDs. The test does not load the module.
