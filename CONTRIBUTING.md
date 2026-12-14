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

Remove serial numbers, hostnames and account details from logs. A short excerpt from `journalctl -k -b --no-pager -n 100` is enough. Avoid full input traces, which can contain keystrokes.

## Confirm the protocol

1. Identify the vendor interface and inspect its HID report descriptor. For the supported receiver, interface 1 uses application 0xff02/0x02 and exposes report ID `0x08` with 16-byte input and output payloads.
2. Confirm the protocol from vendor documentation or a capture of your own device's battery queries. Only use commands known to be reads for that device. A shared vendor ID or product name is insufficient evidence.
3. For the existing Compx protocol, the 17-byte frame includes the report ID. Byte 1 is the command, byte 5 the payload length and bytes 6 and 7 the first two values. All bytes sum to `0x55` modulo 256. The identity response (`0x10`) supplies CID and MID. The power response (`0x04`) supplies percent and charging flag. On the A9, bytes 8 and 9 carry big-endian millivolts despite the reported length of two. Verify these bytes against measured readings for new hardware. The receiver link reply (`0x03`) carries one byte, zero for offline and one for online. Redact RF identifiers in any unused trailing bytes.
4. Compare readings with the device utility. Include the two sanitized replies and the test results in the pull request. Identify anything you could not test.
5. Credit external measurements in [ACKNOWLEDGEMENTS.md](ACKNOWLEDGEMENTS.md). Name the contributor or project, link to the specific revision and describe what it establishes for each transport. Keep research-only devices out of the support table.

## Change the driver

- For a new model on the existing receiver, add its wired PID (zero for receiver-only support), verified CID, MID and display name to `atk_models` in `atk-protocol.h`. Only add a wired USB alias to `atk_devices` with separate evidence for that transport. Cite external measurements and mark models without local hardware validation as `hardware unverified`. Add the captured replies as fixtures in `tests/protocol.c` and update the support table in `README.md`.
- For a new receiver, add an exact VID/PID to `atk_devices` in `hid-atk.c` only after confirming compatibility. The driver binds to every HID interface on that USB ID. Check that the model IDs have the same meaning across supported receivers. If they collide, scope the lookup by receiver first.
- Keep receiver link reporting independent of the paired model. Test `wireless_status` before pairing, with an unknown model and after switching models. Keep unknown models out of the battery list. Preserve pointer, keyboard, media keys and hidraw. Keep all device commands read-only.

## Validate

Run `make test` and `make W=1` (add `LLVM=1` for a Clang kernel). Test the local module using the README instructions with a backup input device available.

Check the model, capacity and status in sysfs and UPower. Exercise movement, wheel, buttons, sleep/wake, unplug/replug and module removal. Check charging if the transport permits it. Confirm the battery disappears on receiver removal and normal input returns after unloading. Report the tested kernel and firmware, and distinguish physical tests from sample-based tests.

Submit a focused pull request explaining the hardware, change and verification. Leave release version changes to the maintainer. Contributions use GPL-2.0-only.

## Reproduce CI

Run `make sanitize CC=gcc` and `make sanitize CC=clang`. Both builds use ASan, UBSan and fatal compiler warnings.

For each kernel series, use a fresh directory on an x86-64 Linux host with GCC, standard kernel build tools, jq, curl, cpio, static BusyBox, Python 3 and QEMU system x86 installed. The kernel build script configures the directory as a disposable test kernel. Do not point it at a system kernel tree.

```sh
export KERNEL_DIR="$(mktemp -d)/linux"
tests/vm/build-kernel.sh stable   # repeat with longterm in a fresh directory
tests/vm/run.sh
```

QEMU boots a minimal kernel with dummy_hcd and USB HID gadgets for the receiver and both wired USB IDs. The test loads the real module inside the guest, checks pointer events, battery properties, hwmon voltage and link transitions, simulates bad replies and timeouts, then disconnects the device and unloads the driver. On kernels that provide `hidinput_reset_resume`, a guest helper invokes the driver's reset-resume callbacks before the pointer and battery checks. This tests callback handling without suspending the VM.

A second pass relinks the same instrumented driver object with test-only wrappers for `hid_hw_open` and `power_supply_register`. It verifies that input survives an unavailable vendor interface and battery registration recovers after an allocation failure. The wrappers and helper stay in the VM test build.

The badge reports executable lines in the module and its protocol header measured by kernel gcov on each kernel. The badge updates only after successful runs on main.
