# SPDX-License-Identifier: GPL-3.0-only
"""Inspect local Arch archives and exercise extracted files without host installation."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET


def check(ok,reason):
    if not ok:raise RuntimeError(reason)


def run(*args):
    return subprocess.check_output(args,env=dict(os.environ,QT_QPA_PLATFORM="offscreen"),text=True)


def verify(out,root):
    packages={}
    for path in sorted([*out.glob("*.pkg.tar.*"),*(out/"driver").glob("*.pkg.tar.*")]):
        name=run("pacman","-Qp","--",path).split()[0]
        check(name not in packages,"Duplicate package")
        packages[name]=path
        entries=run("bsdtar","-tf",path).splitlines()
        check(all((p.startswith("usr/") or p in (".BUILDINFO",".MTREE",".PKGINFO"))
                  and ".." not in Path(p).parts for p in entries),"Unexpected package path")
    check(set(packages)=={"aorus-desk","aorus-desk-storage","aorus-desk-monitoring",
                         "aorus-desk-sensors-dkms"},"Unexpected package set")
    def extract(name):
        run("bsdtar","-xf",packages[name],"-C",root,"usr")
    extract("aorus-desk")
    ui=root/"usr/lib/aorus-desk-ui"
    exe=root/"usr/bin/aorus-desk"
    check(exe.resolve()==ui/"aorus-desk","Broken launcher")
    check(run(exe,"--version").strip()=="AORUS Desk 4.5.1","Mismatched UI version")
    run("desktop-file-validate",root/"usr/share/applications/local.aorus-desk.desktop")
    base=root/"usr/lib/aorus-desk-management"
    check(not base.exists(),"Core package has optional components")
    for p in ("reader_quality.py","resources.py","telemetry.py","endurance.py","components.py","aorus-led-control",
              "aorus-energy","aorus-power","chevron.svg","aorus-desk.svg",".native-package"):
        check((ui/p).is_file(),"Missing application file "+p)
    extract("aorus-desk-monitoring")
    check(not (base/"payload/hdd_reader.py").exists(),"Unexpected storage reader")
    xml=ET.parse(root/"usr/share/polkit-1/actions/org.aorusdesk.monitor.policy")
    action=xml.find("action")
    check(action.findtext("defaults/allow_active")=="auth_admin" and
          action.findtext("annotate")=="/usr/lib/aorus-desk-management/manage","Authorization policy")
    check((ui/"components.py").read_bytes()==(base/"components.py").read_bytes(),"Inventory mismatch")
    check((ui/"reader_quality.py").read_bytes()==(base/"reader_quality.py").read_bytes(),"Reader rules mismatch")
    for name in ("manage","upgrade"):
        p=base/name
        check(os.access(p,os.X_OK) and p.read_bytes().startswith(b"#!/usr/bin/python3 -IBS\n"),"Helper interpreter")
        check(subprocess.run([p],capture_output=True,timeout=4).returncode==1,"Helper accepted uninstalled execution")
    run(base/"payload/limits-reader","--test")
    run(base/"payload/ram-reader","--test")
    extract("aorus-desk-storage")
    admin=runpy.run_path(str(base/"manage"))
    scan=runpy.run_path(str(base/"components.py"))
    for key,file in admin["FILES"].items():
        check(scan["bundle_info"](base,key,scan["VERSION"])["revision"]>0,"Release marker missing")
        check((base/"payload"/file).is_file(),"Missing reader")
        unit=(base/"payload"/scan["unit"](key,"")).read_text()
        check("@DESK_GROUP@" in unit and "NoNewPrivileges=yes" in unit and
              "/usr/lib/aorus-desk/"+file in unit,"Invalid unit template "+key)
    check(not (root/"usr/lib/systemd/system").exists(),"Reader units must be inactive payloads")
    extract("aorus-desk-sensors-dkms")
    check((root/"usr/lib/systemd/system/aorus-desk-sensors.service").exists(),"Missing DKMS loader")
    check(not list(root.rglob("*.wants")) and not list(root.rglob("*.der")),"Unexpected activation or keys")
    for file in root.rglob("*"):
        if not file.is_file():continue
        check(not file.stat().st_mode&0o6022,"Unsafe file mode "+str(file))
        check(str(out).encode() not in file.read_bytes(),"Build path embedded in "+file.name)
    # Rehearse a failed middle install and a successful retry using the actual
    # extracted helper and binaries. Replace only systemd and live sensor I/O.
    fake=runpy.run_path(str(Path(__file__).with_name("test_manager.py")))["Sandbox"]
    class Staged(admin["Manager"]):
        ctl=fake.ctl
        show=fake.show
        validate=fake.validate
    with tempfile.TemporaryDirectory() as work:
        fixture=fake(Path(work))
        reader=object.__new__(Staged)
        reader.__dict__.update(vars(fixture))
        reader.bundle=base
        reader.scan=scan
        reader.scan["capabilities"]=lambda root,uid:{k:"" for k in admin["FILES"]}
        reader.broken.add("energy")
        result=reader.batch("install",["limits","energy","network"])
        check([r["ok"] for r in result.values()]==[True,False,True],"Failed install isolation")
        check(not (reader.lib/"energy_reader.py").exists(),"Rollback incomplete")
        reader.broken.clear()
        reader.process("install","energy")
        reader.process("install","ram")
        for key in ("limits","energy","network","ram"):
            file=admin["FILES"][key]
            check((reader.lib/file).read_bytes()==(base/"payload"/file).read_bytes(),"Payload mismatch")
            reader.process("disable",key)
            reader.process("enable",key)
            reader.process("remove",key)
        check(not any(reader.lib.iterdir()) and not any(reader.state.iterdir()) and
              not any(reader.etc.iterdir()),"Managed files left after removal")
    print("Extracted manager installation, rollback, retry and removal rehearsal passed.")

    print("Core, monitoring, storage and DKMS archives checked in a disposable root.")


if __name__=="__main__":
    with tempfile.TemporaryDirectory() as root:
        verify(Path(sys.argv[1]).resolve(),Path(root))
