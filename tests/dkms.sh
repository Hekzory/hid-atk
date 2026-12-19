#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run in a disposable Arch Linux container with dkms and linux-headers.
set -euo pipefail
cd "$(dirname "$0")/.."
export LC_ALL=C

# The running kernel belongs to the container host. Target the headers instead.
releases=(/usr/lib/modules/*/build/include/config/kernel.release)
if [[ ${#releases[@]} != 1 || ! -f ${releases[0]} ]]; then
    echo "Expected exactly one installed kernel header tree" >&2
    exit 1
fi
kernel=$(<"${releases[0]}")
version=$(sed -n 's/^PACKAGE_VERSION="\([^"]*\)"/\1/p' dkms.conf)
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]

root=$(mktemp -d)
trap 'rm -rf "$root"' EXIT
modules=$root/lib/modules/$kernel
mkdir -p "$root/dkms" "$modules"
touch "$modules"/modules.{order,builtin,builtin.modinfo}
# Keep this list in sync with the DKMS sources in the AUR package.
install -Dm644 -t "$root/src/hid-atk-$version" Makefile dkms.conf hid-atk.c atk-{protocol,poll}.h

test_dkms() {
    try_sign_modules=false dkms "$@" -m hid-atk -v "$version" -k "$kernel" \
        --dkmstree "$root/dkms" --sourcetree "$root/src" --installtree "$root/lib/modules" \
        --kernelsourcedir "/usr/lib/modules/$kernel/build" --no-depmod
}

test_dkms add
test_dkms build
test_dkms install
test_dkms status | grep -F "hid-atk/$version, $kernel, x86_64: installed"

# Index the staged installation and resolve the module by name without loading it.
depmod -b "$root" "$kernel"
info=(modinfo -b "$root" -k "$kernel")
"${info[@]}" -F version hid-atk | grep -Fx "$version"
"${info[@]}" -F alias hid-atk | sort > "$root/aliases"
diff -u - "$root/aliases" <<'EOF'
hid:b0003g*v00003554p0000F58E
hid:b0003g*v00003554p0000F58F
hid:b0003g*v0000373Bp00001085
hid:b0003g*v0000373Bp000011B6
hid:b0003g*v0000373Bp000011D9
hid:b0003g*v0000373Bp000011E4
EOF

test_dkms uninstall
depmod -b "$root" "$kernel"
if "${info[@]}" hid-atk 2>/dev/null; then
    echo "Module survived DKMS uninstall" >&2
    exit 1
fi
test_dkms remove
[[ ! -e $root/dkms/hid-atk/$version ]]
