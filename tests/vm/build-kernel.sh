#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
cd "$(dirname "$0")"
tree=$(realpath -m "${KERNEL_DIR:?set KERNEL_DIR to a disposable kernel source directory}")
if [[ ! -e "$tree/Makefile" ]]; then
    case ${1:?stable or longterm} in
        stable|longterm) series=$1 ;;
        *) exit 2 ;;
    esac
    tmp=$(mktemp -d)
    trap 'rm -rf "$tmp"' EXIT
    curl -fsSL --retry 3 https://www.kernel.org/releases.json > "$tmp/releases.json"
    version=$(jq -er --arg series "$series" '
        [.releases[] | select(.moniker == $series and .iseol != true)
        | .version | split(".") | map(tonumber)] | max | join(".")
    ' "$tmp/releases.json")
    [[ $version =~ ^[0-9]+\.[0-9]+(\.[0-9]+)?$ ]]
    echo "Building $series Linux $version"
    base="https://cdn.kernel.org/pub/linux/kernel/v${version%%.*}.x"
    archive="linux-$version.tar.xz"
    curl -fsSL --retry 3 "$base/sha256sums.asc" > "$tmp/checksums"
    curl -fsSL --retry 3 "$base/$archive" > "$tmp/$archive"
    (cd "$tmp"; awk -v a="$archive" '$2 == a {print}' checksums | sha256sum -c -)
    mkdir -p "$tree"
    tar -xJf "$tmp/$archive" --strip-components=1 -C "$tree"
fi
make -C "$tree" KCONFIG_ALLCONFIG="$PWD/kernel.config" allnoconfig
if grep -Fxvf "$tree/.config" kernel.config; then
    echo "Missing required kernel options" >&2
    exit 1
fi
make -C "$tree" -s -j"${JOBS:-$(nproc)}" bzImage modules
