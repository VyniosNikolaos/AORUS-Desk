#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
out=$(mktemp -d)
trap 'rm -rf -- "$out"' EXIT
g++ -std=c++20 -Wall -Wextra -Werror -O2 limits_reader.cpp -o "$out/limits-reader"
"$out/limits-reader" --test
if command -v clang >/dev/null && command -v bpftool >/dev/null && pkg-config --exists libbpf; then
    bash build-traffic.sh "$out/traffic-reader"
    echo "Network accounting helper compiled without loading hooks."
else
    echo "Skipped optional traffic reader build. Requires clang, bpftool and libbpf."
fi
