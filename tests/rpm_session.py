# SPDX-License-Identifier: GPL-3.0-only
"""Record a bounded fan-quality check without opening a controller or polling its curve."""
from pathlib import Path
from datetime import datetime
import csv
import time
import sys
import argparse

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--minutes", type=int, default=30, choices=range(1, 61))
args = parser.parse_args()
clock = lambda: time.clock_gettime(time.CLOCK_BOOTTIME)

def read(path):
    try:
        return path.read_text().strip()
    except OSError:
        return ""

root = Path("/sys/devices/platform/aorus_laptop/hwmon")
gpu = Path("/sys/bus/pci/devices/0000:01:00.0/power")
out = csv.writer(sys.stdout)
out.writerow(("time","elapsed_s","fan1_rpm","fan2_rpm","gpu_runtime","gpu_active_ms","ac_online","suspends"))
start = clock()
for i in range(args.minutes*30+1):
    time.sleep(max(0,start+2*i-clock()))
    dt = clock()-start
    if dt > args.minutes*60+2:
        break
    h = next((h for h in root.glob("hwmon*") if read(h/"name") == "aorus_desk"), root)
    out.writerow((datetime.now().astimezone().isoformat(timespec="seconds"), round(dt,2),
                  read(h/"fan1_input"), read(h/"fan2_input"), read(gpu/"runtime_status"),
                  read(gpu/"runtime_active_time"), read(Path("/sys/class/power_supply/ADP1/online")),
                  read(Path("/sys/power/suspend_stats/success"))))
    sys.stdout.flush()
