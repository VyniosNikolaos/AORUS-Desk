# SPDX-License-Identifier: GPL-3.0-only
"""Read-only inventory for the Components dialog. Never probes firmware or starts a unit."""
import grp
import hashlib
import json
import os
from pathlib import Path
import runpy

quality=runpy.run_path(str(Path(__file__).with_name("reader_quality.py")))
import pwd
import re
import subprocess
import sys
import time

VERSION="4.5.1"
BASE=Path("/usr/lib/aorus-desk-management")
STATE=Path("/var/lib/aorus-desk/components")
NAMES={"limits":"CPU performance limits","energy":"Extended energy","network":"Application IP totals"}
ACCESS={"limits":"CPU 0 MSR read only · drops startup capabilities",
        "energy":"Read-only energy counters · no capabilities",
        "network":"This account’s IP totals · drops BPF and network privileges after attaching"}
NAMES.update(ram="DDR5 temperatures",hdd="External WD drives",sensors="Fan tachometers")
ACCESS.update(ram="Fixed read-only I²C descriptor · two unbound SPD5118 devices",
              hdd="Disk group and raw I/O · only the two pinned WD devices",
              sensors="Verified DKMS module · read-only RPM · separate driver package")
PERIOD={"ram":3.5,"limits":2,"energy":3.5,"network":3.5}


def unit(key,uid):
    return "aorus-desk-"+key+("@"+str(uid) if key=="network" else "")+".service"


def read(path):
    try:
        return path.read_text().strip()
    except (OSError,ValueError):
        return ""


def group_for(uid):
    user=pwd.getpwuid(uid)
    group=grp.getgrgid(user.pw_gid)
    if (group.gr_name!=user.pw_name or set(group.gr_mem)-{user.pw_name} or
            any(p.pw_gid==group.gr_gid and p.pw_uid!=uid for p in pwd.getpwall()) or
            not re.fullmatch(r"[a-zA-Z_][a-zA-Z0-9_-]*",group.gr_name)):
        return None
    return group.gr_name


def board(root):
    dmi=root/"sys/class/dmi/id"
    return all(read(dmi/k)==v for k,v in (("board_vendor","GIGABYTE"),("product_name","AORUS 16X ASG"),
               ("bios_version","FF2"),("bios_date","01/29/2026"),("ec_firmware_release","3.8")))


def ram_support(root):
    bus=root/"sys/bus/i2c/devices"
    if not (board(root) and read(bus/"i2c-1/name")=="SMBus I801 adapter at 0000:00:1f.4"
            and (root/"dev/i2c-1").exists()):
        return "Fallback requires the verified ASG FF2 board and I801 bus."
    for slot in ("1-0050","1-0052"):
        if read(bus/slot/"name")!="spd5118" or os.path.lexists(bus/slot/"driver"):
            return "Fallback needs two recognized, unbound SPD5118 thermometers."
    return ""


def drives(root):
    """Match only the reviewed two-drive configuration using cached device metadata."""
    def props(node):
        dev=read(node/"dev")
        if not re.fullmatch(r"[0-9]+:[0-9]+",dev):return {}
        return dict(re.findall(r"^E:([A-Z0-9_]+)=(.*)$",read(root/"run/udev/data"/("b"+dev)),re.M))
    results={}
    for node in sorted((root/"sys/class/block").glob("sd*")):
        if not re.fullmatch("sd[a-z]+",node.name):continue
        p=props(node)
        if (p.get("ID_MODEL")!="WDC_WD60NDZW-11C8XS0" or p.get("ID_USB_VENDOR_ID")!="1058"
            or p.get("ID_USB_MODEL_ID")!="2621" or p.get("ID_ATA_FEATURE_SET_SMART_ENABLED")!="1"
            or read(node/"queue/rotational")!="1"):continue
        serial=p.get("ID_SERIAL","")
        if not re.fullmatch("WDC_WD60NDZW-11C8XS0_[A-Za-z0-9_.-]{1,60}",serial):return {}
        labels=[props(part).get("ID_FS_LABEL","") for part in node.glob(node.name+"[0-9]*")]
        labels=[s for s in labels if re.fullmatch("[A-Za-z0-9][A-Za-z0-9._-]{0,47}",s)]
        if len(labels)!=1 or labels[0] in results:return {}
        ref="dev/disk/by-id/ata-"+serial
        try:
            if (root/ref).resolve(strict=True)!=root/"dev"/node.name:return {}
        except (OSError,RuntimeError):return {}
        results[labels[0]]="/"+ref
    if len(set(results.values()))!=2 or len(results)!=2:return {}
    return dict(sorted(results.items()))


def fan_support(root):
    if not board(root):return "Requires the verified AORUS 16X ASG FF2 board and EC."
    if (root/"sys/module/aorus_laptop").exists():return "Conflicting laptop driver loaded."
    if not re.fullmatch(r"[0-9.]+-[0-9]+-cachyos",read(root/"proc/sys/kernel/osrelease")):
        return "Only the reviewed primary CachyOS kernel is eligible."
    if not (root/"usr/lib/systemd/system/aorus-desk-sensors.service").exists():
        return "Install the separate aorus-desk-sensors-dkms package with matching headers."
    if not (root/"etc/aorus-desk/sensor-cert.der").is_file():return "Pin the local DKMS signing certificate first."
    return ""


def fan_sample(root,now):
    if not board(root) or read(root/"sys/module/aorus_desk_sensors/version")!="2.1.1":
        return False,None,"Matching sensor module unavailable",None
    nodes=list((root/"sys/devices/platform/aorus_laptop/hwmon").glob("hwmon*"))
    if len(nodes)!=1 or read(nodes[0]/"name")!="aorus_desk":
        return False,None,"Fan monitor unavailable",None
    values=[read(nodes[0]/f"fan{i}_input") for i in (1,2)]
    if not all(re.fullmatch("[0-9]{1,5}",x) for x in values):
        return False,None,"Fan readings unavailable",None
    return True,0," / ".join(values)+" RPM",now


def kernel_ram(root):
    readings=[]
    for node in (root/"sys/class/hwmon").glob("hwmon*"):
        if read(node/"name")!="spd5118":continue
        value=read(node/"temp1_input")
        if re.fullmatch("-?[0-9]{1,6}",value) and -40000<=int(value)<=125000:
            readings.append(f"{int(value)/1000:.1f} °C")
    return readings


def hdd_sample(data,now,root):
    if not isinstance(data,dict) or not 1<=len(data)<=2:raise ValueError
    seen=set()
    stamps=[]
    temperatures=[]
    idle=0
    issues=[]
    for node,d in data.items():
        if not re.fullmatch("sd[a-z]+",node):raise ValueError
        seq=int(read(root/"sys/class/block"/node/"diskseq"))
        row=quality["hdd"](d,now,seq)
        if row["label"] in seen:raise ValueError
        seen.add(row["label"])
        state=row["state"]
        stamps.append(d["boot_s"])
        if state=="ok":temperatures.append(f'{row["c"]} °C')
        elif state in ("idle","low_power"):idle+=1
        else:issues.append(state)
    if len(seen)!=2:issues.append("missing")
    parts=[f"{len(temperatures)} reporting",f"{idle} idle"]
    if issues:parts=["Partial"]+parts+issues
    return True,round(max(0,now-min(stamps)),2)," · ".join(parts+temperatures),min(stamps)


def capabilities(root,uid):
    info=dict((k.strip(),v.strip()) for k,v in (line.split(":",1) for line in
              read(root/"proc/cpuinfo").split("\n\n")[0].splitlines() if ":" in line))
    model=tuple(info.get(k) for k in ("vendor_id","cpu family","model"))
    intel=model==("GenuineIntel","6","183") and "hypervisor" not in info.get("flags","").split()
    rapl=root/"sys/class/powercap/intel-rapl:0"
    cg=root/f"sys/fs/cgroup/user.slice/user-{uid}.slice/user@{uid}.service"
    return {
        "sensors":fan_support(root),
        "ram":ram_support(root),
        "hdd":"" if drives(root) else "Requires exactly two supported WD USB drives with distinct simple volume labels.",
        "limits":"" if intel and (root/"dev/cpu/0/msr").exists() else
                "Requires an accessible Intel B7h platform with the Linux MSR device.",
        "energy":"" if read(rapl/"name")=="package-0" and (rapl/"energy_uj").exists() else
                "The Intel package energy counter is unavailable.",
        "network":"" if cg.is_dir() and (root/"sys/fs/cgroup/cgroup.controllers").exists() else
                "Requires a systemd user manager on cgroup v2."}


def inspect_sample(key,uid,root,now=None):
    if key=="sensors":return fan_sample(root,now if now is not None else time.clock_gettime(time.CLOCK_BOOTTIME))
    path=root/"run"/("aorus-desk-"+key+("-"+str(uid) if key=="network" else ""))/"sample.json"
    try:
        cap={"limits":2048,"network":327680,"hdd":1024}.get(key,512)
        with path.open("rb") as stream:
            raw=stream.read(cap+1)
        if now is None:now=time.clock_gettime(time.CLOCK_BOOTTIME)
        if len(raw)>cap:raise ValueError
        data=json.loads(raw)
        if not isinstance(data,dict):raise ValueError
        if key=="hdd":return hdd_sample(data,now,root)
        if not quality["fresh"](now,data["boot_s"],PERIOD[key]):
            return False,None,"Stale reading",None
        age=round(max(0,now-data["boot_s"]),2)
        if key=="limits":
            quality["limits"](data,now)
            detail=f'{data["hz"]} Hz · {data["n"]} samples'
        elif key=="ram":
            values=quality["ram"](data)
            if not values:raise ValueError
            detail=("Partial · " if len(values)<2 else "")+" / ".join(f"{n:.1f} °C" for n in values.values())
        elif key=="network":
            _,_,totals=quality["network"](data,now)
            detail=f'{len(totals)-1} groups · IP byte counters'
            if any(totals[-1]):detail="Partial · unassigned traffic"
        elif key=="energy":
            values=quality["energy"](data)
            if "package_w" not in values:raise ValueError
            names=" · ".join(label for k,label in (("package_w","Package"),("cores_w","cores"),
                              ("igpu_w","Intel GPU"),("ram_w","DRAM")) if k in values)
            # Only the persistent sampler has a full PSys history and AC/battery context.
            detail=names
            if "psys_raw_w" in data:
                check=quality["PlatformCheck"]()
                check.add(data["boot_s"],values.get("psys_raw_w"),values["package_w"],1)
                detail="Partial · "+names+" · PSys "+check.status
        else:raise ValueError
        return True,age,detail,data["boot_s"]
    except (OSError,TypeError,KeyError,ValueError,RecursionError,OverflowError):
        return False,None,"No usable reading",None


def properties(name):
    fields="LoadState,ActiveState,UnitFileState,MainPID,Result,NRestarts,MemoryCurrent,CPUUsageNSec,ActiveEnterTimestampMonotonic,FragmentPath,DropInPaths"
    try:
        p=subprocess.run(["/usr/bin/systemctl","show",name,"-p",fields],text=True,timeout=2,
                         capture_output=True,stdin=subprocess.DEVNULL)
        return dict(line.split("=",1) for line in p.stdout.splitlines() if "=" in line)
    except (OSError,subprocess.TimeoutExpired):
        return {}


def older(a,b):
    if not all(isinstance(s,str) and re.fullmatch(r"[0-9]{1,6}(?:[.][0-9]{1,6}){1,2}",s) for s in (a,b)):
        return False
    return tuple(map(int,a.split(".")))<tuple(map(int,b.split(".")))


READERS={"ram":"ram-reader","hdd":"hdd_reader.py","limits":"limits-reader",
         "energy":"energy_reader.py","network":"traffic-reader"}


def bundle_info(bundle,key,version):
    folder=bundle/"payload"
    marker=folder/(key+".release")
    release=read(marker)
    if release:
        match=re.fullmatch(r"([0-9]+(?:[.][0-9]+){1,2})-([0-9]+)",release)
        if not match:raise ValueError("Invalid bundle release")
        version,revision=match[1],int(match[2])
    else:
        revision=0
    sources=[folder/READERS[key],folder/unit(key,"")]
    if key=="energy":sources.append(bundle/"install-energy.py")
    combined=hashlib.sha256()
    for path in sources:
        combined.update(hashlib.sha256(path.read_bytes()).digest())
    return dict(version=version,revision=revision,source=combined.hexdigest())


def needs_update(old,new):
    a,b=old["version"],new["version"]
    if a!=b:return older(a,b)
    r=old.get("revision",0)
    if new["revision"]!=r:return new["revision"]>r
    return old.get("source")!=new["source"]


def metadata(key,uid,root):
    path=root/str(STATE).lstrip("/")/(unit(key,uid)+".json")
    try:
        data=json.loads(path.read_bytes())
        if data.get("uid")==uid and data["key"]==key:
            return data
    except (OSError,ValueError,KeyError,TypeError,AttributeError):
        pass
    return {}


def inventory(root=Path("/"),uid=None,show=properties,now=None):
    if uid is None:uid=os.getuid()
    checks=capabilities(root,uid)
    rows=[]
    for key,label in NAMES.items():
        name=unit(key,uid)
        p=show(name)
        valid,age,detail,stamp=inspect_sample(key,uid,root,now)
        installed=p.get("LoadState","not-found")!="not-found" or (root/"etc/systemd/system"/name).exists()
        active=p.get("ActiveState")
        meta=metadata(key,uid,root)
        managed=bool(meta)
        if not active and (valid or installed or managed or not p):
            state="Unverified"
            detail=("Sample current · " if valid else "")+"Service unverified · "+detail
        elif valid and active=="active":
            state="Partial" if detail.startswith("Partial") else "Active"
        elif active=="failed":
            state,detail="Failed","Service result · "+p.get("Result","unknown")
        elif active=="active" or managed and not installed:
            state="Attention"
        elif installed:
            state="Disabled" if active=="inactive" else "Attention"
            detail="Service stopped" if active=="inactive" else "Check service status"
        elif checks[key]:
            state,detail="Unsupported",checks[key]
        else:
            state,detail="Available","Hardware candidate · verify on activation"
        try:
            elapsed=time.monotonic()-int(p["ActiveEnterTimestampMonotonic"])/1e6
            cpu=f'{int(p["CPUUsageNSec"])/1e7/elapsed:.2f}%' if elapsed>0 and active=="active" else "—"
            ram=f'{int(p["MemoryCurrent"])/1048576:.1f} MiB' if active=="active" else "—"
        except (KeyError,ValueError,TypeError,OverflowError):
            cpu=ram="—"
        origin="Managed" if managed else "External" if installed or valid else "Absent"
        if key=="ram" and not installed and not managed and (temps:=kernel_ram(root)):
            state,detail,origin="Active","Linux hwmon · "+" / ".join(temps),"Kernel"
            name="spd5118"
            age=0
        if key=="sensors":
            origin="DKMS"
            if valid:state="Active" if active=="active" else "Unverified"
            elif checks[key]:state,detail="Unsupported",checks[key]
            elif active=="inactive" and not (root/"sys/module/aorus_desk_sensors").exists():
                state,detail="Available","Use Verify and start fan monitoring to load monitoring for this boot only."
            else:state="Attention"
            meta={"version":read(root/"sys/module/aorus_desk_sensors/version") or "—"}
        if key=="hdd" and state=="Available" and not (root/"usr/lib/aorus-desk-management/payload/hdd_reader.py").is_file():
            state,detail="Needs package","Install aorus-desk-storage to manage WD temperatures."
        upgrade=False
        if managed and key in READERS:
            try:upgrade=needs_update(meta,bundle_info(root/BASE.relative_to("/"),key,VERSION))
            except (OSError,ValueError,TypeError,KeyError):pass
        ask_startup=managed and p.get("LoadState")=="not-found" and type(meta.get("startup"))!=bool
        if key in READERS and (root/STATE.relative_to("/")/(name+".pending")).exists():
            state,origin,detail="Recovery","Pending","Interrupted operation · select Recover to verify and restore"
        rows.append(dict(ask_startup=ask_startup,key=key,stamp=stamp,access=ACCESS[key],name=label,state=state,detail=detail,age=age,cpu=cpu,ram=ram,
                         owner=origin,upgrade=upgrade,version=meta.get("version","—")+("-"+str(meta["revision"]) if meta.get("revision") else ""),startup=p.get("UnitFileState") or "—",
                         unit=name,error=p.get("Result","unknown"),restarts=p.get("NRestarts","—")))
    return rows


def ip_test():
    """Unprivileged and explicit. Use only a loopback socket within the caller's own group."""
    import socket
    uid=os.getuid()
    group=next(line[3:] for line in read(Path("/proc/self/cgroup")).splitlines() if line.startswith("0::/"))
    if not group.startswith(f"/user.slice/user-{uid}.slice/user@{uid}.service/"):
        return "IP test unavailable outside a systemd user group."
    inode=(Path("/sys/fs/cgroup")/group.lstrip("/")).stat().st_ino
    path=Path(f"/run/aorus-desk-network-{uid}/sample.json")
    def counters():
        with path.open("rb") as f:data=json.loads(f.read(327681))
        if not 0<=time.clock_gettime(time.CLOCK_BOOTTIME)-data["boot_s"]<=3.5:raise ValueError
        return next(((rx,tx) for g,rx,tx in data["groups"] if g==inode),(0,0)),data["start"]
    def exercise(kind):
        old,start=counters()
        with socket.socket(socket.AF_INET,kind) as server,socket.socket(socket.AF_INET,kind) as client:
            server.settimeout(1)
            client.settimeout(1)
            server.bind(("127.0.0.1",0))
            if kind==socket.SOCK_STREAM:server.listen(1)
            client.connect(server.getsockname())
            client.sendall(bytes(4096))
            if kind==socket.SOCK_STREAM:
                with server.accept()[0] as peer:
                    peer.settimeout(1)
                    if len(peer.recv(4096,socket.MSG_WAITALL))!=4096:return False
            elif len(server.recv(4096))!=4096:return False
        for _ in range(12):
            time.sleep(.2)
            current,epoch=counters()
            if epoch!=start:return False
            if min(a-b for a,b in zip(current,old))>=4096:return True
        return False
    return " · ".join(label+(" counters advanced" if exercise(kind) else " inconclusive")
                      for label,kind in (("TCP",socket.SOCK_STREAM),("UDP",socket.SOCK_DGRAM)))


if __name__=="__main__":
    if sys.argv[1:]==["--test-ip"]:
        try:print(ip_test())
        except (ValueError,OSError,TypeError,KeyError,StopIteration,RecursionError):
            print("IP test unavailable. Check group membership and reader health.")
    else:print(json.dumps(inventory(),allow_nan=False))
