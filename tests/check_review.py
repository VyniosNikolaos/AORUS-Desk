# SPDX-License-Identifier: GPL-3.0-only
"""Headless production CLI checks. Run only inside tests/run.sh's temporary tree."""
from pathlib import Path
import hashlib
import json
import os
import subprocess

root = Path(__file__).resolve().parents[1]
if not (root / "isolated-test").is_file() or (root / "Fan profiles").exists():
    raise SystemExit("Use tests/run.sh for a disposable build directory.")
snap = root / "Firmware snapshots/AORUS-v1.json"
original = json.loads(snap.read_text())
payload = {"schema": "aorus-desk.draft.v1", "baseline":original,
           "points": original["payload"]["controller"]["points"].copy()}
points = [(0,12),(30,24),(33,44),(36,63),(39,82),(42,102),(45,122),(48,143),
          (51,159),(54,183),(57,203),(60,222),(63,222),(66,222),(70,229)]
payload["points"] = [dict(index=i,temperature_c=c,duty_raw=raw,raw=c+256*raw)
                     for i,(c,raw) in enumerate(points)]
draft = root / "test-draft.json"
canonical = json.dumps(payload, sort_keys=True, separators=(",",":")).encode()
draft.write_text(json.dumps({"payload":payload, "sha256":hashlib.sha256(canonical).hexdigest()}))


def run(*args, expected=0):
    p = subprocess.run([root / "aorus-desk", *args], env={"HOME":str(root),"PATH":os.defpath},
                       capture_output=True, timeout=10)
    if p.returncode != expected:
        raise AssertionError((p.returncode, p.stderr))
    return p.stdout


review = json.loads(run("--review-file",draft,"--compare-file",snap,"--replay-file",
                        root/"Examples/Short/Short example.jsonl"))["payload"]
assert not review["hardware_apply"]
assert review["comparison"]["matches_original_points"] and not review["comparison"]["matches_draft_points"]
assert review["review"]["transition"]["ordered"] == 12 and review["review"]["transition"]["conflict_at"] == 10
assert review["simulation"]["passed"] == review["simulation"]["count"] == 169
assert review["replay"]["seconds"] == 300 and review["replay"]["time_higher_s"] == 300
assert not (root / "Fan profiles").exists()
run("--review-file",draft,"--compare-file",draft,expected=2)
run("--review-file",draft,"--replay-file",draft,expected=2)
run("--review-file",draft,"--apply","yes",expected=2)
entry = Path(run("--archive-profile","Example",draft).decode().strip())
version = json.loads(entry.read_text())
assert version["payload"]["locked"] and version["payload"]["draft"]["payload"]["points"] == payload["points"]
assert entry.stat().st_mode & 0o777 == 0o400
run("--archive-profile","EXAMPLE",draft,expected=2)
draft.write_bytes(b"{}")
run("--review-file",draft,expected=2)
print("Headless reports, replay, locked archive and invalid input checks passed.")
