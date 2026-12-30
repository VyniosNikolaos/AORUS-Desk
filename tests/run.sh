#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Non-interactive checks. Use disposable storage fixtures and the offscreen Qt backend.
set -euo pipefail
cd "$(dirname "$0")/.."
ulimit -c 0
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
/usr/bin/python3 -I -B tests/test_telemetry.py
/usr/bin/python3 -I -B tests/test_zram.py
/usr/bin/python3 -I -B tests/test_resources.py
/usr/bin/python3 -IB tests/test_components.py
/usr/bin/python3 -IB tests/test_manager.py
/usr/bin/python3 -IB tests/test_devices.py
bash tests/test_optional.sh
/usr/bin/python3 -I -B tests/test_hdd.py
/usr/bin/python3 -I -B tests/test_endurance.py
/usr/bin/python3 -I -B tests/test_base_cap.py
/usr/bin/python3 -I -B tests/test_setup.py
cp ./*.cpp ./*.h ./*.svg ./*.desktop build.sh telemetry.py resources.py reader_quality.py components.py energy_reader.py "$work/"
cp -r tests "$work/"
/usr/bin/python3 -I -B tests/make_fixtures.py "$work"
cd "$work"
/usr/bin/g++ -std=c++20 -Wall -Wextra -Wpedantic -O1 -DDESK_TEST -o power-session-test tests/power-session.cpp
./power-session-test
python3 -I -B tests/test_power_pipe.py ./power-session-test
bash build.sh
touch isolated-test
python3 -I -B tests/check_review.py
printf '%s\n' 'print("[{\"name\":\"Test drive\",\"model\":\"Fixture\",\"device\":\"nvme0\",\"percent_used\":7,\"temperature\":35}]")' > endurance.py
/usr/bin/g++ -DDESK_TEST -std=c++20 -Wall -Wextra -Wpedantic -O0 -fPIC -o desk-test desk.cpp $(pkg-config --cflags --libs Qt6Widgets Qt6Network Qt6Test)
export HOME="$work" XDG_CONFIG_HOME="$work/.config" XDG_DATA_HOME="$work/.local/share" QT_QPA_PLATFORM=offscreen QT_STYLE_OVERRIDE=Fusion QT_FORCE_STDERR_LOGGING=1
unset DESK_READ_FF2 DESK_COMPARE_FF2 DESK_DARK DESK_WAIT_MS DESK_INTERVAL_TEST
timeout 30 ./desk-test
DESK_DARK=1 timeout 30 ./desk-test
echo "Desk smoke tests passed."
