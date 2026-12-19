#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Run only in the two-CPU guest, from the configured, disconnected gadget.
set -eu
echo 0x373b > idVendor
echo 0x11d9 > idProduct
for cycle in 1 2 3; do
    echo "ATK: parallel receiver stress, connection $cycle"
    echo dummy_udc.0 > UDC
    /stress
    echo '' > UDC
    # The host processes a disconnect asynchronously after the UDC unbind.
    sleep 1
    for path in /sys/class/power_supply/atk-*-battery; do
        if [ -e "$path" ]; then echo 'Battery survived disconnect'; exit 1; fi
    done
done
for cmd in 03 10 04; do
    dmesg | grep -F "cancelling query 0x$cmd"
done
