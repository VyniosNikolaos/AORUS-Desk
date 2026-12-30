#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Optional compilation check. No DKMS registration, signing or loading.
set -euo pipefail
cd "$(dirname "$0")/../driver"
source ./PKGBUILD
for i in "${!source[@]}"; do
    printf '%s  %s\n' "${sha256sums[i]}" "${source[i]}"
done | sha256sum --check -
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
built=0
for headers in /usr/lib/modules/*-cachyos{,-lts}/build; do
    [[ -e "$headers/Makefile" ]] || continue
    release=$(basename "$(dirname "$headers")")
    out="$work/$release"
    mkdir "$out"
    cp Makefile aorus_desk_sensors.c "$out/"
    flags=()
    if grep -qs '^CONFIG_CC_IS_CLANG=y' "$headers/.config"; then
        flags+=(LLVM=1)
    fi
    make -s -C "$headers" M="$out" "${flags[@]}" modules
    test -s "$out/aorus_desk_sensors.ko"
    printf 'Built sensor module for %s\n' "$release"
    ((built+=1))
done
if ((built == 0)); then
    echo 'No matching CachyOS headers found.' >&2
    exit 1
fi
