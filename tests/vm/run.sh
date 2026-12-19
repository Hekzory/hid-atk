#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")/../.."
kernel=$(realpath "${KERNEL_DIR:?set KERNEL_DIR to the test kernel tree}")
if [[ ! -s "$kernel/arch/x86/boot/bzImage" || ! -s "$kernel/Module.symvers" ]] ||
   ! grep -Fxq CONFIG_USB_DUMMY_HCD=y "$kernel/.config"; then
    echo "Expected a disposable kernel built by tests/vm/build-kernel.sh" >&2
    exit 1
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
root=$tmp/root
mkdir -p "$root"/{bin,dev,proc,sys} "$tmp/module"
cp Makefile dkms.conf atk-{protocol,poll}.h hid-atk.c "$tmp/module/"
make -C "$kernel" M="$tmp/module" W=1 GCOV_PROFILE=y modules
cp "$tmp/module/hid-atk.ko" "$root/"
sed -n 's/^PACKAGE_VERSION="\(.*\)"/\1/p' dkms.conf > "$root/version"
test -s "$root/version"
# Keep the first pass unmodified. Relink the same instrumented object so
# kernel gcov accumulates both loads under the same path and counters.
mkdir "$tmp/faults"
cp "$tmp/module/hid-atk.o" "$tmp/faults/driver.o"
# modpost follows the object's command file back to the original source.
cp "$tmp/module/.hid-atk.o.cmd" "$tmp/faults/.driver.o.cmd"
cp hid-atk.c "$tmp/faults/"
cp tests/vm/{Kbuild,faults.c,resume.c} "$tmp/faults/"
make -C "$kernel" M="$tmp/faults" W=1 modules
cp "$tmp/faults/hid-atk.ko" "$root/faults.ko"
cp "$tmp/faults/resume.ko" "$root/"
cp "$(command -v busybox)" "$root/bin/"
ln -s busybox "$root/bin/sh"
cp tests/vm/init "$root/init"
cp tests/vm/{composite,stress}.sh "$root/"
for test in receiver composite stress; do
    gcc -std=c11 -static -Wall -Wextra -Wpedantic -Werror -pthread "tests/vm/$test.c" -o "$root/$test"
done
cpus=1
if grep -qx CONFIG_KCSAN=y "$kernel/.config"; then
    cpus=2
    touch "$root/kcsan"
fi
boot() {
    (cd "$root"; find . -print0 | cpio --null -o -H newc --quiet) > "$tmp/initrd"
    timeout 900 qemu-system-x86_64 -nodefaults -display none -serial stdio \
        -no-reboot -m 768M -cpu max -smp "$cpus" "$@" \
        -kernel "$kernel/arch/x86/boot/bzImage" -initrd "$tmp/initrd" \
        -append 'console=ttyS0 panic=1 oops=panic panic_on_warn=1 kasan.fault=panic dummy_hcd.num=2 quiet' \
        | tr -d '\r' | tee "$tmp/log" | sed '/^GCOV-BEGIN$/,/^GCOV-END$/d'
    if grep -E 'BUG:|WARNING:|possible circular locking dependency|turning off the locking correctness validator' "$tmp/log"; then
        exit 1
    fi
}
# Advance the guest clock during idle periods without changing driver timers.
boot -accel tcg -icount shift=3,sleep=off
grep -qx ATK-VM-PASS "$tmp/log"
sed -n '/^GCOV-BEGIN$/,/^GCOV-END$/{ /^GCOV-/!p; }' "$tmp/log" \
    | base64 -d > "$tmp/module/hid-atk.gcda"
(cd "$tmp/module"; gcov -b -j hid-atk.gcno >/dev/null)
python3 tests/vm/coverage.py "$tmp/module/hid-atk.gcov.json.gz"
if [[ -f $root/kcsan ]]; then
    # icount cannot execute both CPUs in parallel. Boot again for the short stress test.
    touch "$root/stress-mode"
    boot -accel tcg,thread=multi
    grep -qx ATK-STRESS-PASS "$tmp/log"
fi
