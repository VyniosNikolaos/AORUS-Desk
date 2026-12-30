#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
set -euo pipefail
cd "$(dirname "$0")"
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o aorus-power power.cpp
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o aorus-power-defaults power_defaults.cpp
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o aorus-led-control lighting.cpp
./aorus-led-control --test
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o aorus-energy energy.cpp
./aorus-energy --test
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o ram-reader ram_reader.cpp
./ram-reader --test
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -fPIC -O2 -D_FORTIFY_SOURCE=3 -fstack-protector-strong -Wl,-z,now,-z,relro -o aorus-desk desk.cpp $(pkg-config --cflags --libs Qt6Widgets Qt6Network)
desktop-file-validate local.aorus-desk.desktop
python3 -IB tests/make_fixtures.py --examples .
