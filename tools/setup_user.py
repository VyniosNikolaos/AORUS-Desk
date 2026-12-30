# SPDX-License-Identifier: GPL-3.0-only
"""Check dependencies or install the desktop application for one Linux user."""
import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DESKTOP = "local.aorus-desk.desktop"
PROGRAMS = ("aorus-desk", "aorus-power", "aorus-energy", "aorus-led-control")
FILES = (*PROGRAMS, "telemetry.py", "resources.py", "components.py", "reader_quality.py", "endurance.py", "aorus-desk.svg", "chevron.svg",
         "Examples/demo.json", "Examples/Short/Short example.jsonl",
         "Examples/Long/Extended example.jsonl")
MARKER = ".desk-user-install"


def read(path):
    try:
        return path.read_text().strip()
    except (OSError, UnicodeError):
        return ""


def report(sysroot=Path("/sys")):
    dmi = sysroot / "class/dmi/id"
    product = read(dmi / "product_name")
    family = (read(dmi / "board_vendor") == "GIGABYTE" and
              product in ("AORUS 16X ASG", "AORUS 16X AKG", "AORUS 16X 9SG", "AORUS 16X 9KG"))
    verified = family and product == "AORUS 16X ASG" and all(
        read(dmi / field) == value for field, value in
        (("bios_version", "FF2"), ("bios_date", "01/29/2026"), ("ec_firmware_release", "3.8")))
    print("Device   ", product if family else "Other or unidentified Linux laptop")
    print("Desktop   Monitoring and offline tools available with supported Linux sensors.")
    print("Controls ", "Candidate ASG / FF2. Each helper checks its own prerequisites."
          if verified else "Preview only. Firmware-specific controls unavailable.")
    loaded = verified and read(sysroot / "module/aorus_desk_sensors/version") == "2.1.1"
    print("Fan RPM  ", "Desk driver detected." if loaded else "Optional matching sensor driver unavailable.")
    return verified


def check():
    required = ("g++", "pkg-config", "desktop-file-validate", "bash")
    missing = [exe for exe in required if not shutil.which(exe)]
    if "pkg-config" not in missing and subprocess.run(
            ["pkg-config", "--exists", "Qt6Widgets", "Qt6Network"]).returncode:
        missing.append("Qt 6 Widgets and Network development files")
    if not shutil.which("findmnt"):
        print("Storage   Install util-linux for drive detection.")
    print("Build    ", "Missing " + ", ".join(missing) if missing else "Toolchain and Qt detected.")
    if not importlib.util.find_spec("dbus") or not shutil.which("udisksctl"):
        print("SSD       Install Python D-Bus and UDisks2 for NVMe health.")
    if not shutil.which("pkexec"):
        print("Polkit    Optional controls need pkexec and a desktop authorization agent.")
    report()
    return not missing


def current_release(runtime,entry):
    """Recognize the original flat layout and launchers produced by this installer."""
    first=next((s for s in read(entry).splitlines() if s.startswith("Exec=")),"")
    if first==f'Exec="{runtime / "aorus-desk"}"':return runtime
    prefix=f'Exec="{runtime / "releases"}/'
    if first.startswith(prefix):
        match=re.fullmatch(r'([a-f0-9]{64})/aorus-desk"',first[len(prefix):])
        if match:
            release=runtime/"releases"/match[1]
            if not release.is_symlink() and read(release/".desk-release")==match[1]:
                return release
    raise ValueError("An existing launcher points elsewhere. Use ./setup.sh --run to try the checkout.")


def destinations(data):
    runtime=data/"aorus-desk"
    entry=data/"applications"/DESKTOP
    if not re.fullmatch(r"/[\w./+ -]+",str(runtime)):
        raise ValueError("Choose an absolute data directory without desktop field codes or shell characters.")
    if any(p.is_symlink() for p in (entry,runtime,runtime/MARKER,runtime/"releases")):
        raise ValueError("Refusing to replace a linked installation.")
    if runtime.exists() and read(runtime/MARKER)!="1":
        raise ValueError("Another installation owns the runtime folder. No files replaced.")
    if entry.exists():
        if not (runtime/MARKER).is_file():raise ValueError("An existing launcher belongs to another installation.")
        current_release(runtime,entry)
    return runtime,entry


def fsync_path(path):
    fd=os.open(path,os.O_RDONLY)
    try:os.fsync(fd)
    finally:os.close(fd)


def manifest(root):
    digest=hashlib.sha256()
    for name in FILES:
        path=root/name
        if not path.is_file() or path.is_symlink() or path.resolve()!=root.resolve()/name:
            raise ValueError(f"Missing or linked application file {name}")
        if name in PROGRAMS and not os.access(path,os.X_OK):
            raise ValueError(f"{name} is not executable. Check your mount options.")
        digest.update(name.encode()+b"\0"+hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def deploy(source,data):
    data.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=data) as tmp:
        stage=Path(tmp)
        runtime,entry=destinations(data)
        old=entry.read_bytes() if entry.exists() else None
        identity=manifest(source)
        bundle=stage/"payload"
        for name in FILES:
            target=bundle/name
            target.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy2(source/name,target)
            fsync_path(target)
        if manifest(bundle)!=identity:raise ValueError("Staged application did not verify.")
        (bundle/".desk-release").write_text(identity+"\n")
        fsync_path(bundle/".desk-release")
        for folder in sorted((p for p in bundle.rglob("*") if p.is_dir()),reverse=True):fsync_path(folder)
        fsync_path(bundle)
        releases=runtime/"releases"
        release=releases/identity
        text=(source/DESKTOP).read_text()
        text=text.replace("Exec=aorus-desk",f'Exec="{release / "aorus-desk"}"')
        text=text.replace("Icon=aorus-desk",f'Icon={release / "aorus-desk.svg"}')
        launcher=stage/DESKTOP
        launcher.write_text(text)
        subprocess.run(["desktop-file-validate",launcher],check=True)
        fsync_path(launcher)
        if not runtime.exists():
            initial=stage/"root"
            initial.mkdir(mode=0o700)
            (initial/MARKER).write_text("1\n")
            fsync_path(initial/MARKER)
            fsync_path(initial)
            os.rename(initial,runtime)
            fsync_path(data)
        releases.mkdir(mode=0o700,exist_ok=True)
        fsync_path(runtime)
        if release.is_symlink():raise ValueError("Refusing to replace a linked release.")
        if not release.exists():
            os.rename(bundle,release)
            fsync_path(releases)
        if read(release/".desk-release")!=identity or manifest(release)!=identity:
            raise ValueError("Installed application failed verification. Existing launcher preserved.")
        entry.parent.mkdir(parents=True,exist_ok=True)
        destinations(data)
        if (entry.read_bytes() if entry.exists() else None)!=old:
            raise ValueError("Launcher changed during setup. Retry after reviewing the installation.")
        # The launcher is the only commit point. Older processes keep their own assets.
        os.replace(launcher,entry)
        fsync_path(entry.parent)
    print("Installed. Open AORUS Desk from the application menu.")
    print("Runtime  ",release)
    return release



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--check", action="store_true", help="inspect dependencies and compatibility only")
    modes.add_argument("--install", action="store_true", help="build and install for this user")
    modes.add_argument("--run", action="store_true", help="build and launch from this checkout")
    args = parser.parse_args()
    if not check():
        return 1
    if not (args.install or args.run):
        return 0
    if os.getuid() == 0:
        raise ValueError("Run desktop setup from a normal user account.")
    data = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    if args.install:
        destinations(data)
    subprocess.run(["bash", "build.sh"], cwd=ROOT, check=True)
    if args.install:
        deploy(ROOT, data)
    else:
        os.execv(ROOT / "aorus-desk", ["aorus-desk","--overview"])
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"Setup stopped. {error}")
