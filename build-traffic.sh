#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Optional, separate build. No kernel loading or service installation.
set -euo pipefail
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
clang -target bpf -O2 -g -Wall -Werror -fdebug-prefix-map="$PWD"=. -c traffic.bpf.c -o "$work/traffic.bpf.o"
bpftool gen skeleton "$work/traffic.bpf.o" name traffic > "$work/traffic.skel.h"
gcc -std=gnu17 -O2 -Wall -Wextra -Werror -I"$work" traffic_reader.c -o "$work/traffic-reader" $(pkg-config --cflags --libs libbpf)
install -m 755 "$work/traffic-reader" "$1"
