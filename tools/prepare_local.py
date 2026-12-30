# SPDX-License-Identifier: GPL-3.0-only
"""Render launcher and monitoring templates for review. Does not install anything."""
import argparse
import grp
import os
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = Path("local.aorus-desk.desktop")


def prepare(destination, runtime, group, labels=None):
    if labels and (len(set(labels))!=2 or len(labels)!=2 or not all(
            re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]{0,47}", value) for value in labels)):
        raise ValueError("Choose two distinct, simple drive labels")
    if not re.fullmatch(r"[a-zA-Z_][a-zA-Z0-9_-]*", group):
        raise ValueError("Expected a simple local group name")
    grp.getgrnam(group)
    if not re.fullmatch(r"/[a-zA-Z0-9_./+ -]+", str(runtime)):
        raise ValueError("Choose a simple absolute runtime path without shell or desktop field codes")
    destination.mkdir(parents=True, mode=0o700, exist_ok=False)
    templates = [LAUNCHER, Path("install-hdd.py"), Path("hdd_reader.py"),
                 *(p.relative_to(ROOT) for p in sorted(ROOT.glob("aorus-desk-*.service")))]
    for path in templates:
        if not labels and path.name in ("hdd_reader.py","install-hdd.py","aorus-desk-hdd.service"):
            continue
        source = ROOT / path
        text = source.read_text().replace("@DESK_GROUP@", group)
        if path.name=="hdd_reader.py":
            mapping=dict(zip(labels,("Disk A","Disk B")))
            text=text.replace("ARCHIVES = {}", f"ARCHIVES = {mapping!r}")
        if path == LAUNCHER:
            text = text.replace("Exec=aorus-desk", f'Exec="{runtime / "aorus-desk"}"')
            text = text.replace("Icon=aorus-desk", f'Icon={runtime / "aorus-desk.svg"}')
        target = destination / path
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text)
        shutil.copymode(source, target)
    for path in ("install-energy.py", "energy_reader.py"):
        shutil.copy2(ROOT / path, destination / path)
    if (ROOT / "ram-reader").is_file():
        shutil.copy2(ROOT / "ram-reader", destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path, help="new directory for local files")
    parser.add_argument("--runtime", type=Path, default=ROOT, help="where the GUI and icons live")
    parser.add_argument("--group", default=grp.getgrgid(os.getgid()).gr_name,
                        help="existing desktop group to grant access to the sensor data")
    parser.add_argument("--drive-labels", nargs=2, metavar=("FIRST","SECOND"),
                        help="include optional WD templates for two verified volume labels")
    args = parser.parse_args()
    prepare(args.destination, args.runtime.resolve(), args.group, args.drive_labels)
