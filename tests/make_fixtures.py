# SPDX-License-Identifier: GPL-3.0-only
"""Generate offline examples for the editor and disposable tests."""
import hashlib
import json
import os
from pathlib import Path
import sys

# Synthetic values with a distinct hot end for regression tests.
POINTS = [(0, 52), (50, 66), (53, 78), (56, 90), (59, 102),
          (62, 114), (65, 126), (68, 138), (71, 150), (74, 162),
          (77, 174), (80, 186), (83, 198), (86, 210), (89, 228)]


def snapshot(version):
    identity = dict(board_vendor="GIGABYTE", product_name="AORUS 16X ASG",
                    bios_version="FF2", bios_date="01/29/2026",
                    kernel="test-kernel", driver="aorus_desk_sensors",
                    version="2.1.0" if version == 1 else "2.1.1", srcversion="fixture",
                    upstream="0fe01a8b836122b75479a0e20d579e7414be61b5")
    controller = dict(charge_mode=1, charge_mode_raw=4, charge_limit=60,
                      points=[dict(index=i, temperature_c=c, duty_raw=d, raw=c+256*d)
                              for i, (c, d) in enumerate(POINTS)])
    if version == 1:
        controller.update(mode="Auto", mode_code=4, auto_parameter_raw=0)
    else:
        identity.update(ec_firmware_release="3.8")
        controller.update(mode="Custom family", mode_code=6, submode_verified=False,
                          fan1_raw=0, flags=dict(CRAF=0, FANB=0, TENF=1, ADJF=0, TFAN=0, GFAN=0))
    payload = dict(schema=f"aorus-desk.firmware.v{version}", identity=identity,
                   controller=controller, captured_at=f"2026-02-0{version}T12:00:00Z",
                   curve_valid=True, matching_reads=True, observations=[1, 2],
                   context=dict(ac_online=1, turbo_disabled=0, profile="balanced",
                                rpm=dict(fan1=3000, fan2=2900)))
    canonical = json.dumps(payload, sort_keys=True, separators=(",", ":")).encode()
    return json.dumps(dict(payload=payload, sha256=hashlib.sha256(canonical).hexdigest()))


def generate_snapshots(root):
    folder = root / "Firmware snapshots"
    folder.mkdir()
    for version in (1, 2):
        file = folder / f"AORUS-v{version}.json"
        file.write_text(snapshot(version))
        # The editor opens the most recent snapshot by mtime.
        os.utime(file, (version * 60, version * 60))


def generate_examples(root):
    (root/"Examples").mkdir(exist_ok=True)
    (root/"Examples/demo.json").write_text(snapshot(2))
    for directory, name, seconds in (("Examples/Short", "Short example", 300),
                                     ("Examples/Long", "Extended example", 600)):
        (root / directory).mkdir(parents=True,exist_ok=True)
        with (root / directory / (name + ".jsonl")).open("w") as stream:
            for t in range(0, seconds + 1, 2):
                temperature = 74 - abs(t % 32 - 16)
                print(json.dumps(dict(boot_s=t, thermal=dict(package_c=temperature))), file=stream)


if __name__ == "__main__":
    if sys.argv[1]=="--examples":
        generate_examples(Path(sys.argv[2]))
    else:
        generate_snapshots(Path(sys.argv[1]))
