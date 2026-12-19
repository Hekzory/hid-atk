#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Both gadgets are disconnected. f_hid has only four minors, so temporarily
# borrow the second gadget's vendor slot for the macro keyboard.
set -eu
cat functions/hid.vendor/report_desc > /vendor.desc
rm ../other/configs/c.1/hid.vendor
rmdir ../other/functions/hid.vendor
mkdir functions/hid.keyboard
# Leave room for each report so f_hid never queues a trailing zero packet.
echo 64 > functions/hid.keyboard/report_length
echo 1 > functions/hid.keyboard/no_out_endpoint
echo 0x373b > idVendor
echo 0x11d9 > idProduct
rm configs/c.1/hid.mouse configs/c.1/hid.vendor
echo 64 > functions/hid.mouse/report_length
echo 64 > functions/hid.vendor/report_length

for mode in page size index normal; do
    echo "ATK: composite 373b:11d9 ($mode)"
    /composite "$mode"
    ln -s functions/hid.mouse configs/c.1/
    if [ "$mode" = index ]; then
        ln -s functions/hid.keyboard configs/c.1/
        ln -s functions/hid.vendor configs/c.1/
    else
        ln -s functions/hid.vendor configs/c.1/
        ln -s functions/hid.keyboard configs/c.1/
    fi
    echo dummy_udc.0 > UDC
    sleep 1
    if [ "$mode" = normal ]; then /composite check; else /composite reject; fi
    echo '' > UDC
    sleep 1
    rm configs/c.1/hid.mouse configs/c.1/hid.vendor configs/c.1/hid.keyboard
done

rmdir functions/hid.keyboard
mkdir ../other/functions/hid.vendor
echo 1 > ../other/functions/hid.vendor/no_out_endpoint
echo 3 > functions/hid.mouse/report_length
cat ../other/functions/hid.mouse/report_desc > functions/hid.mouse/report_desc
ln -s functions/hid.mouse configs/c.1/
for gadget in . ../other; do
    (
        cd "$gadget"
        echo 17 > functions/hid.vendor/report_length
        cat /vendor.desc > functions/hid.vendor/report_desc
        ln -s functions/hid.vendor configs/c.1/
    )
done
