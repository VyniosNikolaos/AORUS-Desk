# SPDX-License-Identifier: GPL-3.0-only
"""Read the installed FF2 sensor artifacts. Never request a module load or a firmware call."""
from pathlib import Path
import hashlib
import runpy
import subprocess


def require(ok, message):
    if not ok:
        raise SystemExit(message)


root = Path(__file__).resolve().parents[1]
src = root / "driver"
verifier = Path("/usr/lib/aorus-desk/verify-sensors.py")
for installed, name in ((verifier, "verify-sensors.py"),
                        (Path("/usr/lib/systemd/system/aorus-desk-sensors.service"), "aorus-desk-sensors.service"),
                        (Path("/usr/src/aorus-desk-sensors-2.1.1/aorus_desk_sensors.c"), "aorus_desk_sensors.c"),
                        (Path("/usr/src/aorus-desk-sensors-2.1.1/dkms.conf"), "dkms.conf"),
                        (Path("/usr/src/aorus-desk-sensors-2.1.1/Makefile"), "Makefile")):
    require(installed.read_bytes() == (src / name).read_bytes(), f"Different installed {name}")
print("Installed source, DKMS files, verifier and unit match the reviewed files.")
api = runpy.run_path(str(verifier))
cert = api["CERT"]
print("Pinned public certificate SHA-256",hashlib.sha256(cert.read_bytes()).hexdigest())
for k in sorted(Path("/usr/lib/modules").iterdir()):
    if not k.name.endswith(("-cachyos", "-cachyos-lts")):
        continue
    path = k / "updates/dkms/aorus_desk_sensors.ko.zst"
    require(path.is_file(), f"Missing artifact for {k.name}")
    data = subprocess.check_output(["/usr/bin/zstd", "-dc", str(path)])
    api["verify_cms"](data,cert)
    print(k.name,hashlib.sha256(data).hexdigest(),"valid signature")
    # Change private in-memory copies only. Nothing here loads a module.
    altered = bytearray(data)
    altered[len(data)//2] ^= 1
    for kind, copy in (("bad payload", altered), ("missing signature", data[:-len(api["MARKER"])])):
        try:
            api["verify_cms"](copy,cert)
        except (SystemExit,subprocess.CalledProcessError):
            print(k.name,"rejected",kind)
        else:
            raise SystemExit("A damaged module passed verification")
base = Path("/sys/devices/platform/aorus_laptop")
hw = next(h for h in (base/"hwmon").glob("hwmon*") if (h/"name").read_text().strip()=="aorus_desk")
require({p.name for p in hw.glob("pwm*")} == {"pwm1"}, "unexpected PWM endpoint")
print("PWM 2 absent")
for path in ([base/"controller_state",base/"firmware_snapshot"]+
             [hw/name for name in ("fan1_input","fan2_input","fan3_input","pwm1")]):
    require(path.is_file() and (path.stat().st_mode & 0o777)==0o444, f"Unexpected permissions on {path}")
    print(path.name,"0444")
for name in ("fan_mode", "fan_custom_speed", "fan_curve_index", "fan_curve_data",
             "debug_method", "gpu_boost", "charge_mode", "charge_limit"):
    require(not (base/name).exists(),f"Found control {name}")
print("No fan, charge or GPU control endpoint detected.")
