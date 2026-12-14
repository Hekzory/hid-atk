# Acknowledgements

Thanks to the people who captured HID reports, identified devices and published their findings. We used these technical observations to develop and check our own implementation. The [support table](README.md#supported-hardware) lists the devices the driver handles.

## ATK Dragonfly A9 Ultimate and Compx 8K Dongle-L

We tested the A9 Ultimate on USB (`373b:11b6`) and through the receiver (`373b:11d9`). The [protocol test frames](tests/protocol.c) come from this mouse. With the mouse switched off, the receiver still answered the link query (`0x03`) while the mouse identity and battery queries timed out.

- **ATK HUB 3.2.35** and the **OpenMouse** contributors' [device catalog](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/device-catalog.generated.ts#L1158-L1167) helped us check the wired product ID and CID/MID `1,3`.
- **@ertutio** documented [A9 identification in FerrisPulse](https://github.com/Ferris-echo/FerrisPulse/blob/457be39fddfc0f5061bd52c46db587572b35e5e5/docs/HARDWARE_PROTOCOLS.md#L98-L99) using command `0x10` to distinguish mice sharing the receiver.
- The [Linux HID++ driver](https://github.com/torvalds/linux/blob/0c2bc7e77f8a46125d6da37a048612fe7dd4be24/drivers/hid/hid-logitech-hidpp.c#L532-L541) shows how to publish the USB link state. [UPower 1.91.5](https://gitlab.freedesktop.org/upower/upower/-/blob/v1.91.5/src/linux/up-device-supply.c#L514-536) shows how a desktop power service uses `wireless_status`.

### Power notifications

We recorded the [same 17-byte status event](tests/power-event.h) on the A9 Ultimate cable (3.03) and the 8K receiver (3.01). We compared USB input reports against outgoing requests while hid-atk 0.2.0 was polling. Neither event had a matching request. One arrived on wireless wake, the other 63 ms after a wired battery reply. Several other reconnects produced no event. All 35 link reports on this receiver followed an explicit query.

- [ATK HUB 3.2.36](https://bpcdn.atkgear.com/hub-v3/production/3.2.36/static/filter-QV_QQ2H9.js) names command `0x0A` `ReportMouseStatus`. Its `mouseStatusChanged` decoder assigns bit `0x40` to `batteryLevel`, which can accompany other flags.
- **Nikolas Koesling** identified the [power notification in hid-pulsar](https://gitlab.com/NikolasK-source/hid-pulsar/-/blob/9a260ba33f3b16a672f4cd1b9c96fe3177155917/hid-pulsar.c#L452-454). Our samples also carried `0x40` and ended in `0xF9`. The checksum depends on the full report, so we validate the sum even for combined flags.
- **Vigil Watt** [observed an unsolicited link report](https://github.com/evren-oct/vigil-watt/blob/c97adc389b60b0e945a62cddacbaaace39887723/docs/hardware/brands/atk.md#L92-L103) on a different receiver (`373b:1278`). We keep `0x03` as a solicited link check.

## ATK F1 Ultimate 2.0

**Experimental since v0.2.0. Hardware unverified by this project.** We tested both transports with synthetic HID devices in QEMU.

| Contributor | Evidence used |
| --- | --- |
| OpenMouse contributors | [Hardware observations](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/atk/index.ts#L1055-L1062) identify CID/MID `1,8` on `373b:11d9`. The [catalog](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/device-catalog.generated.ts#L1242-L1251) lists the wired PID `11e4`. |
| 好的很, credited by FerrisPulse | The [F1 power report](https://github.com/Ferris-echo/FerrisPulse/blob/457be39fddfc0f5061bd52c46db587572b35e5e5/docs/HARDWARE_PROTOCOLS.md#L94-L99) documents the 17-byte frame, charge percentage, charging flag and big-endian millivolts returned by command `0x04`. |
| [Gpan666](https://github.com/evren-oct/vigil-watt/blob/c97adc389b60b0e945a62cddacbaaace39887723/CONTRIBUTORS.md#L22) and the Vigil Watt contributors | [Device mapping](https://github.com/evren-oct/vigil-watt/blob/c97adc389b60b0e945a62cddacbaaace39887723/docs/hardware/brands/atk.md#L354) and [charging observations](https://github.com/evren-oct/vigil-watt/blob/c97adc389b60b0e945a62cddacbaaace39887723/docs/hardware/brands/atk.md#L409-L428) distinguish the wired mouse from its receiver when the cable is plugged in. |

## VXE R1 SE+

**Experimental since v0.3.0. Hardware unverified by this project.** Our QEMU tests use synthetic reports for the cable and both 1 kHz receivers. We use the existing read-only `0x10` identity query and require CID/MID `2,32` on one of the three listed USB IDs.

- **Nikolas Koesling** lists the [wired mouse `3554:f58f` and 1 kHz receiver `373b:1085`](https://gitlab.com/NikolasK-source/hid-pulsar/-/blob/9a260ba33f3b16a672f4cd1b9c96fe3177155917/hid-ids.h#L13-17) in **hid-pulsar**. His driver identifies the [R1 SE+ as `0x0220`](https://gitlab.com/NikolasK-source/hid-pulsar/-/blob/9a260ba33f3b16a672f4cd1b9c96fe3177155917/hid-pulsar.c#L549-553) and handles [link, battery and power events](https://gitlab.com/NikolasK-source/hid-pulsar/-/blob/9a260ba33f3b16a672f4cd1b9c96fe3177155917/hid-pulsar.c#L44-53). It uses `0x01` for device information. Our existing mouse identification uses `0x10`.
- **OpenMouse** contributors [measured the wired R1 SE+](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/docs/atk-testing.md#L215-L227) with CID/MID `2,32` and observed 95% while charging. Their [wired test](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/hid.test.ts#L614-L619) pairs the `0x10` identity with the `0x04` power bytes `5f 01`. Their [catalog](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/device-catalog.generated.ts#L305-L388) and [identity lookup](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/hid.ts#L2163-L2178) explain why both USB ID and CID/MID matter.
- OpenMouse [identifies the Beken receiver](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/hid.ts#L82-L89) as `373b:1085`. Its [synthetic test](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/src/drivers/atk/hid.test.ts#L210-L227) uses `0x10` and a four-byte link payload. We accept a status byte alone or with three ignored RF identifier bytes on this receiver.
- OpenMouse [tested the Nordic receiver](https://github.com/OpenMouse-Project/mouse-protocol/blob/c92c3d219ecffb06d70fefba18c704796b1fc600/docs/atk-testing.md#L340-L366) (`3554:f58e`) with the R1 SE+. Its link reply declares one status byte. The wireless battery tests apply the wired power format after a matching identity. We have no independent battery capture for either receiver.

Voltage remains an open question. [hid-pulsar](https://gitlab.com/NikolasK-source/hid-pulsar/-/blob/9a260ba33f3b16a672f4cd1b9c96fe3177155917/hid-pulsar.c#L334-336) interprets bytes 8 and 9 as millivolts. OpenMouse treats those bytes as padding in the wired capture. Each transport needs a voltage measurement before we can rely on that interpretation.
