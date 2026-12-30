#!/usr/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Build from a fixed list in a new directory. No dependency installs or network fetches.
set -euo pipefail
cd "$(dirname "$0")/.."
if (( EUID == 0 || $# != 1 )) || [[ "$1" != /* || -e "$1" || -L "$1" ]]; then
    echo "Run unprivileged with an absolute, new output directory." >&2
    exit 2
fi
out=$1
mkdir -m 700 -- "$out"
out=$(realpath -- "$out")
files=(
    desk.cpp energy.cpp lighting.cpp limits_reader.cpp power.cpp power_defaults.cpp ram_reader.cpp
    components.h cooling.h curve.h curve_audit.h curve_data.h curve_dialogs.h curve_plot.h
    curve_review.h diagnostics.h history.h incident.h overview.h power_channel.h power_default.h
    power_editor.h power_page.h power_plan.h power_session.h power_stats.h power_sys.h profiles.h
    rehearsal.h replay.h resources.h sampling.h tray_status.h zram.h aorus-desk.svg chevron.svg
    local.aorus-desk.desktop build.sh build-traffic.sh reader_quality.py components.py telemetry.py resources.py
    endurance.py component_admin.py component_upgrade.py install-energy.py hdd_reader.py
    energy_reader.py traffic.bpf.c traffic_reader.c aorus-desk-energy.service aorus-desk-hdd.service
    aorus-desk-limits.service aorus-desk-network@.service aorus-desk-ram.service
    tests/test_components.py tests/test_manager.py tests/test_devices.py tests/test_packages.py
    org.aorusdesk.monitor.policy 95-aorus-desk.hook COMPONENTS.md desk_platform.h power_topology.h
    tests/make_fixtures.py LICENSE NOTICE.md
)
mkdir -p "$out/source/desk" "$out/home" "$out/driver"
for file in "${files[@]}"; do
    [[ -f $file && ! -L $file && $(realpath -- "$file") == "$PWD/$file" ]]
    install -Dm644 "$file" "$out/source/desk/$file"
done
for file in PKGBUILD aorus_desk_sensors.c Makefile dkms.conf verify-sensors.py aorus-desk-sensors.service COPYING; do
    [[ -f driver/$file && ! -L driver/$file ]]
    install -Dm644 "driver/$file" "$out/driver/$file"
done
tar -C "$out/source" --sort=name --numeric-owner --owner=0 --group=0 --mtime=@0 -czf "$out/desk-source.tar.gz" desk
checksum=$(sha256sum < "$out/desk-source.tar.gz" | cut -d' ' -f1)
sed "s/@SOURCE_SHA256@/$checksum/" PKGBUILD.in > "$out/PKGBUILD"
cd "$out"
unset MAKEPKG_CONF BUILDDIR PKGDEST SRCPKGDEST SRCDEST LOGDEST PKGEXT GNUPGHOME
export HOME=$out/home XDG_CONFIG_HOME=$out/home/.config XDG_CACHE_HOME=$out/home/.cache
export XDG_DATA_HOME=$out/home/.local/share PACKAGER="Local AORUS Desk build <local@desk.invalid>" LC_ALL=C
makepkg --noconfirm --nosign --check
(cd driver && makepkg --noconfirm --nosign)
python3 -IB source/desk/tests/test_packages.py "$out"
sha256sum ./*.pkg.tar.* driver/*.pkg.tar.* > SHA256SUMS
sha256sum -c SHA256SUMS
echo "Local packages verified in $out"
