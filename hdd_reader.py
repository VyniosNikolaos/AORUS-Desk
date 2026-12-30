# SPDX-License-Identifier: GPL-3.0-only
"""WD archive SMART reader. The GUI only reads its small result in /run."""
import json
import os
from pathlib import Path
import re
import subprocess
import time

BLOCK = Path("/sys/class/block")
UDEV = Path("/run/udev/data")
OUT = Path("/run/aorus-desk-hdd")
SMARTCTL = "/usr/bin/smartctl"
ARCHIVES = {}  # Filled only in the rendered local reader.
INTERVAL = Path("/var/lib/aorus-desk/hdd-interval")


def poll_seconds(path=INTERVAL):
    # Only the two digits are writable by the desktop group. Never parse a
    # command, filename or device from this preference.
    try:
        with path.open("rb") as f:
            return {b"10":10,b"30":30,b"60":60}.get(f.read(3),30)
    except OSError:
        return 30


def udev(node):
    address = (node / "dev").read_text().strip()
    if not re.fullmatch(r"\d+:\d+", address):
        raise ValueError("Invalid address")
    data = (UDEV / ("b"+address)).read_text(errors="replace")
    return dict(re.findall(r"^E:([A-Z0-9_]+)=(.*)$", data, re.M))


def inventory():
    found = {}
    for node in BLOCK.glob("sd*"):
        if not re.fullmatch(r"sd[a-z]+", node.name):
            continue
        try:
            seq = int((node/"diskseq").read_text())
            dev = udev(node)
            if (dev.get("ID_MODEL") != "WDC_WD60NDZW-11C8XS0" or
                    dev.get("ID_USB_VENDOR_ID") != "1058" or dev.get("ID_USB_MODEL_ID") != "2621" or
                    dev.get("ID_ATA_FEATURE_SET_SMART_ENABLED") != "1" or
                    (node/"queue/rotational").read_text().strip() != "1"):
                continue
            identity = dev["ID_SERIAL"]
            if not re.fullmatch(r"WDC_WD60NDZW-11C8XS0_[A-Za-z0-9_.-]{1,60}", identity):
                continue
            labels = [udev(part).get("ID_FS_LABEL") for part in node.glob(node.name+"[0-9]*")]
            labels = [ARCHIVES[label] for label in labels if label in ARCHIVES]
            if len(labels)!=1 or seq<=0 or int((node/"diskseq").read_text())!=seq:
                continue
            ref = "/dev/disk/by-id/ata-"+identity
            label = labels[0]
            found[label] = (node.name, seq, ref) if label not in found else None
        except (OSError, ValueError, KeyError):
            continue
    return {key:v for key,v in found.items() if v}


def activity(device):
    name,seq,_ = device
    node = BLOCK/name
    try:
        if ((node/"device/power/runtime_status").read_text().strip()!="active" or
                int((node/"diskseq").read_text())!=seq):
            return None
        values = list(map(int,(node/"stat").read_text().split()))
        return values[2], values[6], values[8]
    except (OSError, ValueError, IndexError):
        return None


def busy(before, after):
    return before is not None and after is not None and (
        after[2]>0 or before[:2]!=after[:2])


def decode(code, raw):
    if code in (3,5):
        return {"state":"low_power" if code==3 else "unknown"}
    if code<0 or code & 7:
        return {"state":"error"}
    try:
        data=json.loads(raw)
        value=data["temperature"]["current"]
        if (type(value) in (float,int) and -20<=value<=100 and
                data["smartctl"]["exit_status"]==code and data["device"]["protocol"]=="ATA"):
            return {"state":"ok","c":value}
    except (KeyError,ValueError,TypeError):
        pass
    return {"state":"unavailable"}


def query(device):
    name,seq,ref = device
    try:
        if Path(ref).resolve(strict=True)!=Path("/dev")/name or activity(device) is None:
            return {"state":"unknown"}
        result=subprocess.run([SMARTCTL,"-d","sat","-n","idle,3,5","-A","-j",ref],
            stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            timeout=6, env={"LC_ALL":"C","PATH":"/usr/bin"})
        return decode(result.returncode,result.stdout)
    except (OSError,subprocess.TimeoutExpired):
        return {"state":"error"}


def now():
    return time.clock_gettime(time.CLOCK_BOOTTIME)


def measure(allowed, previous=None, attached=None, preference=INTERVAL):
    # The kernel's block counters reflect ordinary transfers. Reading these
    # counters never opens either device or any file on the archives.
    selection = {k:v for k,v in inventory().items() if v[2] in allowed}
    if attached is not None and selection!=attached:
        # Reopen the device allow list on hotplug, even if Linux reused a name.
        raise SystemExit(0)
    start = now()
    before = {k:activity(v) for k,v in selection.items()}
    time.sleep(2)
    after = {k:activity(v) for k,v in selection.items()}
    contiguous = 0.8 <= now() - start <= 3.5
    period = poll_seconds(preference)
    readings = {}
    for label,dev in sorted(selection.items()):
        name,seq,_ = dev
        if not contiguous or inventory().get(label)!=dev:
            continue
        last=(previous or {}).get(name)
        if last and last["diskseq"]==seq and last["state"]!="idle" and now()-last["boot_s"]<period:
            readings[name]=dict(last,poll_s=period)
            continue
        if before[label] is None or after[label] is None:
            result = {"state":"unknown"}
        elif not busy(before[label],after[label]):
            result = {"state":"idle"}
        else:
            result = query(dev)
        if inventory().get(label)==dev:
            readings[name] = dict(result, label=label, diskseq=seq, boot_s=round(now(),3),poll_s=period)
    return readings


def run():
    # The service pins the exact two by-id links. No command-line input or IPC.
    allowed = frozenset(os.environ["DESK_ARCHIVE_IDS"].split())
    if len(allowed)!=2 or not all(re.fullmatch(
            r"/dev/disk/by-id/ata-WDC_WD60NDZW-11C8XS0_[A-Za-z0-9_.-]{1,60}",k)
            for k in allowed):
        raise SystemExit("Two pinned WD archives are required")
    if os.environ.get("DESK_HDD_TEST")=="1":
        latest = measure(allowed)
        print(json.dumps(latest,allow_nan=False))
        return
    attached = {k:v for k,v in inventory().items() if v[2] in allowed}
    previous = {}
    while True:
        latest = measure(allowed, previous, attached)
        if latest!=previous:
            with (OUT/".new").open("w") as stream:
                json.dump(latest,stream,allow_nan=False)
            os.replace(OUT/".new",OUT/"sample.json")
            previous = latest


if __name__=="__main__":
    run()
