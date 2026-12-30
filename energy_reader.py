# SPDX-License-Identifier: GPL-3.0-only
"""Unprivileged Desk sampler. systemd supplies read-only energy FDs, no control paths."""
import fcntl
import re
import json
import os
from pathlib import Path
import time

PACKAGE = Path("/sys/class/powercap/intel-rapl:0")
OUT = Path("/run/aorus-desk-energy")


def watts(old, new, maximum, seconds):
    if (old is None or new is None or not 1 <= seconds <= 4 or
            not 0 <= old <= maximum or not 0 <= new <= maximum or maximum <= 0):
        return None
    diff = new - old
    if diff < 0:
        diff += maximum
    value = diff / (seconds * 1_000_000)
    return round(value, 2) if 0 <= value < 500 else None


def verified_pp1():
    # Avoid applying the specific uncore mapping to other processor models.
    first=Path("/proc/cpuinfo").read_text().split("\n\n",1)[0]
    fields=dict((k.strip(),v.strip()) for k,v in (line.split(":",1) for line in first.splitlines() if ":" in line))
    return (fields.get("vendor_id"),fields.get("cpu family"),fields.get("model"))==("GenuineIntel","6","183")


def load_counters():
    if os.geteuid() == 0 or os.environ.get("LISTEN_PID") != str(os.getpid()):
        raise RuntimeError("Run as the unprivileged Desk service")
    names = os.environ.get("LISTEN_FDNAMES", "").split(":")
    if len(names) != int(os.environ.get("LISTEN_FDS", "0")) or not 1 <= len(names) <= 5:
        raise RuntimeError("Invalid descriptor count")
    result = {}
    for fd, name in enumerate(names, 3):
        if fcntl.fcntl(fd, fcntl.F_GETFL) & os.O_ACCMODE != os.O_RDONLY:
            raise RuntimeError("Expected read-only descriptor")
        if name == "package":
            domain, label = PACKAGE, "package-0"
        elif re.fullmatch(r"(dram|core|uncore|psys)-[0-9]+",name):
            label,index=name.split("-")
            domain=PACKAGE.with_name(("intel-rapl:" if label=="psys" else "intel-rapl:0:")+index)
        else:
            raise RuntimeError("Unexpected counter name")
        # PrivateNetwork gives the reader a separate sysfs superblock, so
        # st_dev can differ from the manager's. Require the exact canonical
        # kernel path and kernfs inode for this read-only descriptor.
        expected = (domain / "energy_uj").resolve(strict=True)
        actual = Path(os.readlink(f"/proc/self/fd/{fd}"))
        if actual != expected or os.fstat(fd).st_ino != expected.stat().st_ino:
            raise RuntimeError(f"Unexpected counter file {actual}, expected {expected}")
        if (domain / "name").read_text().strip() != label:
            if label != "package-0":
                continue  # Subdomain order can change across kernels.
            raise RuntimeError("Package identity changed")
        if label=="uncore" and not verified_pp1():
            continue
        key={"dram":"ram_w","package-0":"package_w","core":"cores_w",
             "uncore":"igpu_w","psys":"psys_raw_w"}[label]
        if key in result:
            raise RuntimeError("Duplicate domain")
        result[key] = (
            fd, int((domain / "max_energy_range_uj").read_text()))
    if "package_w" not in result:
        raise RuntimeError("No package counter")
    return result


def read_value(fd):
    try:
        return int(os.pread(fd, 64, 0))
    except (OSError, ValueError):
        return None


def run():
    counters = load_counters()
    previous = {}
    last = None
    while True:
        t = time.clock_gettime(time.CLOCK_BOOTTIME)
        now = {k: read_value(fd) for k, (fd, _) in counters.items()}
        if last is not None:
            data = {"boot_s": round(t, 6)}
            for key, (_, maximum) in counters.items():
                data[key] = watts(previous.get(key), now[key], maximum, t - last)
            # Publish just the latest average in tmpfs. Never export raw energy counters.
            with (OUT / ".next").open("w") as f:
                json.dump(data, f, allow_nan=False)
            os.replace(OUT / ".next", OUT / "sample.json")
        previous, last = now, t
        time.sleep(2)


if __name__ == "__main__":
    run()
