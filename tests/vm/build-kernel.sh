#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tree=$(realpath -m "${KERNEL_DIR:?set KERNEL_DIR to a disposable kernel source directory}")
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
if [[ ! -e "$tree/Makefile" ]]; then
    series=${1:?kernel series}
    case $series in
        stable|longterm|6.6|6.12|mainline) ;;
        *) exit 2 ;;
    esac
    curl -fsSL --retry 3 https://www.kernel.org/releases.json > "$tmp/releases.json"
    if [[ $series = mainline ]]; then
        version=$(jq -er '.releases[] | select(.moniker == "mainline") | .version' "$tmp/releases.json")
        [[ $version =~ ^[0-9]+\.[0-9]+(-rc[0-9]+)?$ ]]
        echo "Building mainline Linux $version"
        curl -fsSL --retry 3 "https://github.com/torvalds/linux/archive/refs/tags/v$version.tar.gz" > "$tmp/mainline.tar.gz"
        mkdir -p "$tree"
        tar -xzf "$tmp/mainline.tar.gz" --strip-components=1 -C "$tree"
    else
        version=$(jq -er --arg series "$series" '
            [.releases[] | select(.iseol != true and
              (.moniker == $series or (.version | startswith($series + "."))))
            | .version | split(".") | map(tonumber)] | max | join(".")
        ' "$tmp/releases.json")
        [[ $version =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]]
        echo "Building $series Linux $version"
        base="https://cdn.kernel.org/pub/linux/kernel/v${version%%.*}.x"
        archive="linux-$version.tar.xz"
        curl -fsSL --retry 3 "$base/sha256sums.asc" > "$tmp/checksums"
        # A new archive can reach the CDN before its checksum index.
        if ! grep -Fq "  $archive" "$tmp/checksums"; then
            curl -fsSL --retry 3 "https://mirrors.edge.kernel.org/pub/linux/kernel/v${version%%.*}.x/sha256sums.asc" > "$tmp/checksums"
        fi
        grep -Fq "  $archive" "$tmp/checksums" || { echo "Missing checksum for $archive" >&2; exit 1; }
        curl -fsSL --retry 3 "$base/$archive" > "$tmp/$archive"
        (cd "$tmp"; awk -v a="$archive" '$2 == a {print}' checksums | sha256sum -c -)
        mkdir -p "$tree"
        tar -xJf "$tmp/$archive" --strip-components=1 -C "$tree"
    fi
fi
config="$tmp/required.config"
if [[ ${BUILD_ONLY:-0} = 1 ]]; then
    printf '%s\n' CONFIG_64BIT=y CONFIG_MODULES=y CONFIG_INPUT=y CONFIG_HID_SUPPORT=y \
        CONFIG_HID=y CONFIG_POWER_SUPPLY=y CONFIG_USB_SUPPORT=y CONFIG_USB=y \
        CONFIG_USB_HID=y CONFIG_SYSFS=y > "$config"
else
    cp kernel.config "$config"
fi
if [[ ${SANITIZE_KERNEL:-0} = 1 ]]; then
    printf '%s\n' CONFIG_KASAN=y CONFIG_KASAN_GENERIC=y CONFIG_PROVE_LOCKING=y CONFIG_LOCKDEP=y >> "$config"
elif [[ ${SANITIZE_KERNEL:-0} = kcsan ]]; then
    printf '%s\n' CONFIG_KCSAN=y CONFIG_SMP=y CONFIG_ACPI=y CONFIG_PCI=y >> "$config"
fi
make -C "$tree" KCONFIG_ALLCONFIG="$config" allnoconfig
if grep -Fxvf "$tree/.config" "$config"; then
    echo "Missing required kernel options" >&2
    exit 1
fi
if [[ ${BUILD_ONLY:-0} = 1 ]]; then
    make -C "$tree" -s -j"${JOBS:-$(nproc)}" vmlinux modules
    mkdir "$tmp/module"
    cp ../../{Makefile,dkms.conf,hid-atk.c,atk-protocol.h} "$tmp/module/"
    flags=()
    if [[ ${SPARSE:-0} = 1 ]]; then
        flags+=(C=2 CF=-Wsparse-error)
    fi
    make -C "$tree" M="$tmp/module" W=1 "${flags[@]}" modules | tee "$tmp/build.log"
    if [[ ${SPARSE:-0} = 1 ]]; then
        grep -Eq 'CHECK +.*hid-atk\.c' "$tmp/build.log"
    fi
    if [[ ${ARCH:-} = arm64 ]]; then
        readelf -h "$tmp/module/hid-atk.ko" | grep AArch64
    fi
else
    make -C "$tree" -s -j"${JOBS:-$(nproc)}" bzImage modules
fi
