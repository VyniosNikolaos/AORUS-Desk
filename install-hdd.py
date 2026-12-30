# SPDX-License-Identifier: GPL-3.0-only
"""Fresh install of the optional WD temperature service."""
import grp
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

UNIT="aorus-desk-hdd.service"
TIMER="aorus-desk-hdd.timer"
READER="hdd_reader.py"
SYSTEM=Path("/etc/systemd/system")
LIB=Path("/usr/lib/aorus-desk")
PREF=Path("/var/lib/aorus-desk/hdd-interval")


def create_preference():
    # Keep the directory and all privileged code owned and writable only by root.
    gid=grp.getgrnam("@DESK_GROUP@").gr_gid
    PREF.parent.mkdir(mode=0o755,exist_ok=True)
    if (PREF.parent.is_symlink() or PREF.parent.stat().st_uid!=0 or
            PREF.parent.stat().st_mode & 0o022):
        raise RuntimeError("Unexpected preference directory")
    with PREF.open("xb") as f:
        f.write(b"30")
        os.fchown(f.fileno(),0,gid)
        os.fchmod(f.fileno(),0o660)


def checked(src, name, digest):
    data=(src/name).read_bytes()
    if hashlib.sha256(data).hexdigest()!=digest:
        raise RuntimeError("Files changed during authorization")
    return data


def prepare(reader, template):
    scope={"__name__":"reader"}
    exec(compile(reader,READER,"exec"),scope)
    devices=scope["inventory"]()
    if set(devices)!={"Disk A","Disk B"}:
        raise RuntimeError("Connect both verified WD archives before installation")
    for label, (name,_,ref) in devices.items():
        if Path(ref).resolve(strict=True)!=Path("/dev")/name:
            raise RuntimeError("Disk attachment changed")
        template=template.replace("@ARCHIVE_"+label[-1]+"@",ref)
    return template


def preflight(unit, reader):
    # Exercise exactly the installed sandbox and command with no persistent changes.
    args=["/usr/bin/systemd-run","--system","--pipe","--wait","--collect","--quiet",
          "--unit=aorus-desk-hdd-check.service","--setenv=DESK_HDD_TEST=1"]
    for entry in unit.split("[Service]\n",1)[1].splitlines():
        if entry.startswith("Environment="):
            args.append("--setenv="+entry.split("=",1)[1].strip('"'))
        elif entry and not entry.startswith(("[","WantedBy=","Restart","ExecStart=","RuntimeDirectory","Type=")):
            args.append("--property="+entry)
    args+=["/usr/bin/python3","-I","-B","-S","-"]
    test=subprocess.run(args,input=reader,stdout=subprocess.PIPE,timeout=27)
    if test.returncode:
        raise RuntimeError("Restricted validation service failed")
    results=json.loads(test.stdout)
    print("Guarded check:",json.dumps(results),flush=True)
    if (len(results)!=2 or not any(r["state"]=="ok" for r in results.values())
            or any(r["state"] not in ("ok","low_power","idle") for r in results.values())):
        raise RuntimeError("No verified active temperature, or a guard failed. Nothing installed.")


def systemctl(*args,check=True):
    subprocess.run(["/usr/bin/systemctl",*args],check=check,timeout=30)


def write(path, data):
    if path.is_symlink() or path.parent.is_symlink() or path.parent.stat().st_uid!=0:
        raise RuntimeError("Unexpected installation path")
    with tempfile.NamedTemporaryFile(dir=path.parent,delete=False) as tmp:
        tmp.write(data)
        os.fchmod(tmp.fileno(),0o644)
    os.replace(tmp.name,path)


def install(reader, unit):
    try:
        write(LIB/READER,reader)
        write(SYSTEM/UNIT,unit)
        systemctl("daemon-reload")
        # Allow one full sample interval after the guarded check.
        time.sleep(30)
        systemctl("enable","--now",UNIT)
        for _ in range(14):
            time.sleep(1)
            target=Path("/run/aorus-desk-hdd/sample.json")
            if target.is_file() and not target.parent.is_symlink():
                readings=json.loads(target.read_bytes())
                if (readings and all(d["state"] in ("ok","idle","low_power","unknown") for d in readings.values())
                    and target.stat().st_mode & 0o777==0o640):
                    systemctl("is-active",UNIT)
                    print("Validated running reader",readings,flush=True)
                    return
        raise RuntimeError("Missing or unusable output from the WD temperature reader")
    except Exception:
        systemctl("disable","--now",UNIT,check=False)
        for path in (LIB/READER,SYSTEM/UNIT):
            path.unlink(missing_ok=True)
        systemctl("daemon-reload",check=False)
        raise


def main():
    if len(sys.argv)!=4 or os.getuid()!=0:
        raise SystemExit("Pass the Desk directory and verified reader and service hashes as administrator")
    src=Path(sys.argv[1])
    reader,template=[checked(src,n,d) for n,d in zip((READER,UNIT),sys.argv[2:])]
    unit=prepare(reader,template.decode()).encode()
    if any(p.exists() or p.is_symlink() for p in (LIB/READER, SYSTEM/UNIT, SYSTEM/TIMER, PREF)):
        raise RuntimeError("Existing reader installation detected. No changes made.")
    preflight(unit.decode(),reader)
    LIB.mkdir(mode=0o755,exist_ok=True)
    if prepare(reader,template.decode()).encode()!=unit:
        raise RuntimeError("Disk identities changed")
    create_preference()
    try:
        install(reader,unit)
    except Exception:
        PREF.unlink(missing_ok=True)
        raise


if __name__=="__main__":
    main()
