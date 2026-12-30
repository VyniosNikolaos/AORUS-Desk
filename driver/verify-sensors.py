"""Verify the DKMS artifact against the local, pinned signer before loading.
No firmware keys, module signing keys, controller writes or tuning operations.
"""
import hashlib
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

NAME = "aorus_desk_sensors"
VERSION = "2.1.1"
CERT = Path("/etc/aorus-desk/sensor-cert.der")
MARKER = b"~Module signature appended~\n"


def require(condition, reason):
    if not condition:
        raise SystemExit("Desk sensor check failed — " + reason)


def run(*args):
    return subprocess.check_output(args, timeout=15)


def verify_cms(data, certificate):
    require(data.endswith(MARKER), "no signature")
    header = len(data) - len(MARKER) - 12
    size = int.from_bytes(data[header + 8:header + 12], "big")
    require(header > size > 0 and data[header + 2] == 2, "invalid signed module")
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        cert = path / "pinned.pem"
        cert.write_bytes(run("/usr/bin/openssl", "x509", "-inform", "DER", "-in", str(certificate)))
        sig = path / "signature.der"
        sig.write_bytes(data[header - size:header])
        body = path / "module.ko"
        body.write_bytes(data[:header - size])
        # Only the single pinned public certificate is eligible as signer.
        # This is local verification, not a UEFI chain of trust.
        run("/usr/bin/openssl", "cms", "-verify", "-binary", "-inform", "DER",
            "-in", str(sig), "-content", str(body), "-nointern", "-certfile", str(cert),
            "-noverify", "-out", "/dev/null")


def verify(kernel):
    require(re.fullmatch(r"[0-9.]+-[0-9]+-cachyos(-lts)?", kernel), "unknown kernel family")
    require(CERT.stat().st_uid == 0 and not CERT.stat().st_mode & 0o022, "certificate owner")
    module = Path(run("/usr/bin/modinfo", "-k", kernel, "-n", NAME).decode().strip()).resolve()
    require(module.parent == Path("/usr/lib/modules") / kernel / "updates/dkms", "unexpected location")
    require(module.stat().st_uid == 0 and not module.stat().st_mode & 0o022, "module owner")
    require(module.name in (NAME + ".ko", NAME + ".ko.zst", NAME + ".ko.xz", NAME + ".ko.gz"),
            "unexpected module")
    def field(name):
        return run("/usr/bin/modinfo", "-F", name, str(module)).decode().strip()
    require(field("name") == NAME and field("version") == VERSION and
            field("vermagic").split()[0] == kernel, "wrong release or driver version")
    tool = {".zst": "zstd", ".xz": "xz", ".gz": "gzip"}.get(module.suffix)
    data = run("/usr/bin/" + tool, "-dc", str(module)) if tool else module.read_bytes()
    verify_cms(data, CERT)
    print(kernel, "verified", field("signer"), "SHA256", hashlib.sha256(data).hexdigest(), flush=True)


def main():
    active = os.uname().release
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        verify(sys.argv[2])
        return
    require(sys.argv[1:] == ["--load"], "expected --load or --check KERNEL")
    if not re.fullmatch(r"[0-9.]+-[0-9]+-cachyos", active):
        print("Leaving the fallback kernel unchanged.")
        return
    dmi = Path("/sys/class/dmi/id")
    require([(dmi / n).read_text().strip() for n in ("board_vendor", "product_name", "bios_version")]
            == ["GIGABYTE", "AORUS 16X ASG", "FF2"], "unverified board or firmware")
    require((dmi / "ec_firmware_release").read_text().strip() == "3.8", "unverified EC release")
    require(hashlib.sha256(Path("/sys/firmware/acpi/tables/DSDT").read_bytes()).hexdigest() ==
            "bc498bcabc5ea79dbc56a40fec340fdad9aee5b51deb603dd4afa5c9da13dd1c",
            "ACPI method table changed, review before loading")
    require(not Path("/sys/module/aorus_laptop").exists(), "another driver already present")
    verify(active)
    run("/usr/bin/modprobe", NAME)
    node = Path("/sys/devices/platform/aorus_laptop")
    require((Path("/sys/module") / NAME / "version").read_text().strip() == VERSION,
            "unexpected running version")
    require(all((node / f).is_file() and not (node / f).stat().st_mode & 0o222
                for f in ("controller_state", "firmware_snapshot")), "missing read-only attributes")
    require(not any((node / f).exists() for f in
                    ("fan_mode", "fan_custom_speed", "fan_curve_index", "fan_curve_data",
                     "debug_method", "gpu_boost", "charge_mode", "charge_limit")), "unexpected controls")
    hwmon = list((node / "hwmon").glob("hwmon*"))
    require(len(hwmon) == 1 and (hwmon[0] / "name").read_text().strip() == "aorus_desk",
            "unexpected monitor")
    require({p.name for p in hwmon[0].glob("pwm*")} == {"pwm1"}, "unexpected PWM endpoint")
    require(all((hwmon[0] / f).stat().st_mode & 0o777 == 0o444
                for f in ("fan1_input","fan2_input","fan3_input","pwm1")), "unexpected sensor access")
    print("AORUS Desk sensors active")


if __name__ == "__main__":
    main()
