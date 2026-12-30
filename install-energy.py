# SPDX-License-Identifier: GPL-3.0-only
"""Install the Desk energy meter, or the two-sensor DDR5 reader with --ram."""
from pathlib import Path
import hashlib
import os
import subprocess
import sys
import tempfile

UNIT = "aorus-desk-energy.service"
DEST = Path("/etc/systemd/system") / UNIT
READER = Path("/usr/lib/aorus-desk/energy_reader.py")
RAPL = Path("/sys/class/powercap")


def service_bytes(template, root=RAPL):
    if (root / "intel-rapl:0/name").read_text().strip() != "package-0":
        raise RuntimeError("Intel package counter unavailable")
    options=[]
    for zone in sorted(root.glob("intel-rapl:*")):
        fields=zone.name.split(":")[1:]
        if not all(i.isdecimal() for i in fields):
            continue
        try:
            label=(zone/"name").read_text().strip()
        except OSError:
            continue
        if len(fields)==2 and fields[0]=="0" and label in ("dram","core","uncore"):
            name=label+"-"+fields[1]
        elif len(fields)==1 and label=="psys":
            name="psys-"+fields[0]
        else:
            continue
        path=zone.name.replace(":",r"\x3a")
        options.append(f"OpenFile=/sys/class/powercap/{path}/energy_uj:{name}:read-only,graceful\n")
    return template.replace(b"[Service]\n",b"[Service]\n"+"".join(options).encode())


def install(path, data, mode=0o644):
    if path.is_symlink() or path.parent.is_symlink() or path.parent.stat().st_uid != 0:
        raise RuntimeError(f"Unexpected installation location {path}")
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as fd:
        fd.write(data)
        os.fchmod(fd.fileno(), mode)
    os.replace(fd.name, path)


def main():
    if os.getuid() != 0 or len(sys.argv) != 4:
        raise SystemExit("Pass the Desk directory and SHA256 hashes of the reader and unit to the privileged installer")
    src = Path(sys.argv[1])
    reader, template = [(src / name).read_bytes() for name in (READER.name, UNIT)]
    if [hashlib.sha256(data).hexdigest() for data in (reader, template)] != sys.argv[2:]:
        raise RuntimeError("Source changed during authorization")
    unit = template if ram else service_bytes(template)
    READER.parent.mkdir(mode=0o755, exist_ok=True)
    if ram:
        if (Path("/sys/class/dmi/id/board_vendor").read_text().strip() != "GIGABYTE"
                or Path("/sys/class/dmi/id/bios_date").read_text().strip() != "01/29/2026"
                or Path("/sys/class/dmi/id/ec_firmware_release").read_text().strip() != "3.8"
                or Path("/sys/class/dmi/id/product_name").read_text().strip() != "AORUS 16X ASG"
                or Path("/sys/class/dmi/id/bios_version").read_text().strip() != "FF2"
                or any((Path("/sys/bus/i2c/devices")/key/"name").read_text().strip() != "spd5118"
                       for key in ("1-0050", "1-0052"))):
            raise RuntimeError("The two verified DDR5 sensors are required")
        conf = Path("/etc/modules-load.d/aorus-desk-memory.conf")
        if conf.exists() and conf.read_bytes() != b"spd5118\n":
            raise RuntimeError("Different module list already present")
        install(conf, b"spd5118\n")
    install(READER, reader, 0o755 if ram else 0o644)
    install(DEST, unit)
    def systemctl(*args):
        subprocess.run(["/usr/bin/systemctl", *args], check=True)
    systemctl("daemon-reload")
    systemctl("enable", UNIT)
    systemctl("restart", UNIT)


if __name__ == "__main__":
    ram = sys.argv[1:2] == ["--ram"]
    if ram:
        del sys.argv[1]
        UNIT = "aorus-desk-ram.service"
        DEST = DEST.with_name(UNIT)
        READER = READER.with_name("ram-reader")
    main()
