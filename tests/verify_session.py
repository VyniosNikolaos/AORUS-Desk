# SPDX-License-Identifier: GPL-3.0-only
"""Summarize a paired RPM run and compare two Desk archives. Reads files only."""
from pathlib import Path
import argparse
from collections import Counter
import csv
import hashlib
import json
from statistics import median


def require(ok, message):
    if not ok:
        raise ValueError(message)


def snapshot(path):
    item = json.loads(path.read_bytes())
    p = item["payload"]
    binary = json.dumps(p, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()
    require(item["sha256"] == hashlib.sha256(binary).hexdigest(), "Checksum mismatch")
    require(p["schema"] in ("aorus-desk.firmware.v1","aorus-desk.firmware.v2"), "Unexpected schema")
    a,b = p["observations"]
    require(0 < a < b and p["matching_reads"] and p["curve_valid"], "Unverified snapshot")
    rows = p["controller"]["points"]
    require(len(rows) == 15, "Incomplete table")
    for i, row in enumerate(rows):
        require(row["index"] == i and row["raw"] == row["temperature_c"] + row["duty_raw"]*256,
                "Invalid raw value")
    return p


def compare(first, last):
    a, b = snapshot(first), snapshot(last)
    equal = {}
    for key in ("identity", "controller"):
        equal[key] = a[key] == b[key]
    for key in ("min_perf_pct", "max_perf_pct", "turbo_disabled", "dynamic_boost", "policies",
                "package_limits_w", "profile"):
        v = a["context"][key]
        equal[key] = v is not None and v == b["context"][key]
    return {"start":a["captured_at"], "end":b["captured_at"], "matched":equal}


def analyze(path, minutes):
    with path.open(newline="") as stream:
        samples = list(csv.DictReader(stream))
    require(len(samples) >= 2, "Two or more samples required")
    times = [float(s["elapsed_s"]) for s in samples]
    intervals = [y-x for x,y in zip(times,times[1:])]
    def good(s):
        return all(s[k].isdecimal() and int(s[k]) <= 15000 for k in ("fan1_rpm","fan2_rpm"))
    valid = [s for s in samples if good(s)]
    expected = minutes*30 + 1
    duration = times[-1] - times[0]
    gaps = sum(not 0.25 <= dt <= 5.5 for dt in intervals)
    result = {"first":samples[0]["time"], "last":samples[-1]["time"],
              "duration_s":round(duration,2), "rows":len(samples), "expected":expected,
              "paired":len(valid), "paired_pct":round(100*len(valid)/max(expected,len(samples)),3),
              "invalid_times":[s["time"] for s in samples if not good(s)],
              "longest_interval_s":round(max(intervals),2), "gaps":gaps,
              "ac":dict(Counter(s["ac_online"] for s in samples)),
              "gpu_runtime":dict(Counter(s["gpu_runtime"] for s in samples)),
              "suspends_since_boot":sorted(set(s["suspends"] for s in samples))}
    for key in ("fan1_rpm","fan2_rpm"):
        values = [int(s[key]) for s in valid]
        result[key] = {"min":min(values), "median":median(values), "max":max(values),
                       "zero":values.count(0)} if values else None
    result["passed"] = (duration >= minutes*60-1 and not gaps and
                        len(valid) >= 0.99*max(expected,len(samples)) and
                        list(result["ac"]) == ["1"] and len(result["suspends_since_boot"]) == 1
                        and result["suspends_since_boot"][0].isdecimal())
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("session", type=Path)
    parser.add_argument("--minutes", type=int, default=30, choices=range(1,61))
    parser.add_argument("--compare", nargs=2, type=Path, metavar=("BEFORE", "AFTER"))
    args = parser.parse_args()
    report = analyze(args.session, args.minutes)
    if args.compare:
        report["snapshot_check"] = compare(*args.compare)
        report["passed"] &= all(report["snapshot_check"]["matched"].values())
    print(json.dumps(report,indent=2))
    raise SystemExit(0 if report["passed"] else 1)
