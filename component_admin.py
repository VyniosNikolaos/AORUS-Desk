#!/usr/bin/python3 -IBS
# SPDX-License-Identifier: GPL-3.0-only
"""Fixed operations for the installed Desk monitoring bundle. No paths supplied by the UI."""
import base64
import fcntl
import hashlib
import pwd
import json
import os
from pathlib import Path
import runpy
import stat
import subprocess
import sys
import tempfile
import time

BASE=Path("/usr/lib/aorus-desk-management")
STATE=Path("/var/lib/aorus-desk/components")
FILES={"ram":"ram-reader","hdd":"hdd_reader.py","limits":"limits-reader","energy":"energy_reader.py","network":"traffic-reader"}
ACTIONS={"recover","repair-on","repair-off","install","enable","disable","restart","repair","test","remove","update"}


def require(ok,detail):
    if not ok:raise ValueError(detail)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def trusted(path,directory=False):
    mode=path.lstat()
    require((stat.S_ISDIR if directory else stat.S_ISREG)(mode.st_mode) and
            path.resolve()==path and mode.st_uid==os.geteuid() and not mode.st_mode&0o022,
            "Untrusted installation path")
    if not directory:require(mode.st_nlink==1,"Unexpected linked file")


def sync_directory(path):
    fd=os.open(path,os.O_RDONLY|os.O_DIRECTORY)
    try:os.fsync(fd)
    finally:os.close(fd)


def erase(path):
    path.unlink(missing_ok=True)
    sync_directory(path.parent)


def atomic(path,data,mode):
    trusted(path.parent,True)
    with tempfile.NamedTemporaryFile(dir=path.parent,delete=False) as out:
        tmp=Path(out.name)
        out.write(data)
        out.flush()
        os.fchmod(out.fileno(),mode)
        os.fsync(out.fileno())
    try:
        os.replace(tmp,path)
        sync_directory(path.parent)
    finally:
        tmp.unlink(missing_ok=True)
    require(path.read_bytes()==data,"Installation verification failed")


def request(args):
    if list(args)==["activate","sensors"]:return "activate",["sensors"]
    require(2<=len(args)<=1+len(FILES) and args[0] in ACTIONS,"Invalid operation")
    keys=args[1:]
    require(len(keys)==len(set(keys)) and all(key in FILES for key in keys),"Unknown component")
    return args[0],keys


class Manager:
    def __init__(self,uid,root=Path("/")):
        self.uid=uid
        self.gid=pwd.getpwuid(uid).pw_gid
        self.root=root
        self.bundle=root/BASE.relative_to("/")
        self.state=root/STATE.relative_to("/")
        self.etc=root/"etc/systemd/system"
        self.lib=root/"usr/lib/aorus-desk"
        self.scan=runpy.run_path(str(self.bundle/"components.py"))
        self.group=self.scan["group_for"](uid)
        require(self.group,"A private primary group matching your account is required")

    def ctl(self,*args):
        p=subprocess.run(["/usr/bin/systemctl",*args],capture_output=True,timeout=55,text=True)
        require(p.returncode==0,"systemd could not "+args[0]+". Check the unit journal.")

    def show(self,name):
        return self.scan["properties"](name)

    def release(self,key):
        folder=self.bundle/"payload"
        trusted(folder,True)
        marker=folder/(key+".release")
        if os.path.lexists(marker):trusted(marker)
        for file in (FILES[key],self.scan["unit"](key,"")):trusted(folder/file)
        return self.scan["bundle_info"](self.bundle,key,self.scan["VERSION"])

    def inputs(self,key,name):
        reason=self.scan["capabilities"](self.root,self.uid)[key]
        require(not reason,reason)
        folder=self.bundle/"payload"
        filename=FILES[key]
        template="aorus-desk-network@.service" if key=="network" else name
        trusted(folder,True)
        for file in (template,filename):
            trusted(folder/file)
        payload=(folder/filename).read_bytes()
        unit=(folder/template).read_bytes().replace(b"@DESK_GROUP@",self.group.encode())
        if key=="hdd":
            devices=self.scan["drives"](self.root)
            require(len(devices)==2,"WD pair changed")
            require((self.root/"usr/bin/smartctl").is_file(),"Install smartmontools first")
            self.pair=digest(json.dumps(devices,sort_keys=True).encode())
            mapping=dict(zip(devices,("Disk A","Disk B")))
            payload=payload.replace(b"ARCHIVES = {}",b"ARCHIVES = "+json.dumps(mapping).encode())
            a,b=devices.values()
            unit=unit.replace(b"@ARCHIVE_A@",a.encode()).replace(b"@ARCHIVE_B@",b.encode())
            require(b"@ARCHIVE_" not in unit,"Invalid device configuration")
        if key=="energy":
            unit=runpy.run_path(str(self.bundle/"install-energy.py"))["service_bytes"](
                unit,self.root/"sys/class/powercap")
        if key=="network":
            unit+=f"\n[Install]\nWantedBy=user@{self.uid}.service\n".encode()
        require(b"@DESK_GROUP@" not in unit and payload,"Invalid monitoring bundle")
        return payload,unit

    def validate(self,key,name,started):
        stamps=set()
        needed=1 if key=="hdd" else 3
        for attempt in range(76 if key=="hdd" else 55):
            time.sleep(.25)
            ok,_,detail,stamp=self.scan["inspect_sample"](key,self.uid,self.root)
            if key=="hdd" and detail.startswith("Partial"):ok=False
            if key=="ram" and detail.startswith("Partial"):ok=False
            if ok and stamp>=started:stamps.add(stamp)
            if len(stamps)>=needed:break
        p=self.show(name)
        require(len(stamps)>=needed and p.get("ActiveState")=="active","No fresh readings from "+key)
        fields=dict(line.split(":",1) for line in (self.root/"proc"/str(int(p["MainPID"]))/"status").read_text().splitlines() if ":" in line)
        require(int(fields["Uid"].split()[1])!=0 and fields["NoNewPrivs"].strip()=="1" and
                all(int(fields[k],16)==(1<<17 if key=="hdd" else 0) for k in ("CapEff","CapPrm","CapAmb")),"Service retained privileges")
        sample=self.root/"run"/name[:-8].replace("@","-")/"sample.json"
        mode=sample.lstat()
        require(stat.S_ISREG(mode.st_mode) and mode.st_gid==self.gid and not mode.st_mode&7,
                "Unexpected data permissions")
        return detail

    def process(self,op,key):
        request([op,key])
        name=self.scan["unit"](key,self.uid)
        if op=="activate":
            require(key=="sensors" and not self.scan["fan_support"](self.root),"Check board, kernel and signing certificate")
            path=self.root/"usr/lib/systemd/system"/name
            trusted(path)
            trusted(self.root/"usr/lib/aorus-desk/verify-sensors.py")
            current=self.show(name)
            require(current.get("ActiveState")=="inactive" and current.get("FragmentPath")==str(path)
                    and not current.get("DropInPaths") and not (self.root/"sys/module/aorus_desk_sensors").exists(),
                    "Existing driver or override preserved")
            self.ctl("start",name)
            good,_,detail,_=self.scan["fan_sample"](self.root,time.clock_gettime(time.CLOCK_BOOTTIME))
            require(good,"Check the signed driver and its service journal before retrying")
            return detail+" · driver startup preference unchanged"
        return self.transaction(op,key,name)

    def read_status(self,name,unit):
        """Read a complete, stable unit state. A failed query never means disabled."""
        for attempt in range(3):
            p=self.show(name)
            if p.get("DropInPaths"):raise ValueError("Unit overrides preserved")
            if p.get("LoadState")=="loaded":
                require(not p.get("FragmentPath") or p["FragmentPath"]==str(unit),"External service preserved")
                if (p.get("FragmentPath")==str(unit) and p.get("UnitFileState") in ("enabled","disabled")
                        and p.get("ActiveState") in ("active","inactive","failed")):
                    return p
            elif (p.get("LoadState")=="not-found" and p.get("ActiveState") in ("inactive","failed")
                  and not p.get("FragmentPath") and not p.get("UnitFileState")):
                return p
            if attempt<2:time.sleep(.15)
        raise ValueError("Service verification unavailable. Check systemd and retry.")

    def verify(self,name,unit,active,enabled,present=True):
        p=self.read_status(name,unit)
        if not present:
            require(p["LoadState"]=="not-found" and p["ActiveState"]=="inactive",
                    "Service removal could not be verified")
        else:
            require(p["LoadState"]=="loaded" and p["ActiveState"]==("active" if active else "inactive")
                    and p["UnitFileState"]==("enabled" if enabled else "disabled"),
                    "Service state differs from the requested state")

    def recover(self,key,name,pending):
        """Only restore this user's transaction at the three fixed destinations."""
        trusted(pending)
        tx=json.loads(pending.read_bytes())
        require(isinstance(tx,dict) and tx.get("key")==key and tx.get("uid")==self.uid
                and tx.get("group")==self.group and tx.get("schema")==1,"Recovery owner mismatch")
        unit=self.etc/name
        paths=(self.lib/FILES[key],unit,self.state/(name+".json"))
        require(len(tx["files"])==len(paths) and all(type(tx[k])==bool for k in ("active","startup")),
                "Incomplete recovery data")
        saved=[]
        for path,entry in zip(paths,tx["files"]):
            before=entry["before"]
            data=None if before is None else base64.b64decode(before,validate=True)
            require((None if data is None else digest(data))==entry["digest"],"Damaged backup")
            mode=entry["mode"]
            require(type(mode)==int and 0<=mode<=0o777 and not mode&0o022,"Invalid recovery mode")
            if os.path.lexists(path):
                trusted(path)
                require(digest(path.read_bytes()) in (entry["digest"],entry["after"]),
                        "Files changed since interruption. Manual review required.")
            else:
                require(data is None or entry["after"] is None,"File missing since interruption. Review required.")
            saved.append((path,data,mode))
        p=self.read_status(name,unit)
        if p["LoadState"]=="loaded":
            if p["ActiveState"]!="inactive":self.ctl("stop",name)
            if p["UnitFileState"]=="enabled" and not tx["startup"]:self.ctl("disable",name)
        for path,data,mode in saved:
            if data is None:erase(path)
            else:atomic(path,data,mode)
        if tx.get("new_pref") and key=="hdd":
            pref=self.state.parent/"hdd-interval"
            if os.path.lexists(pref):
                s=pref.lstat()
                if (stat.S_ISREG(s.st_mode) and s.st_uid==os.geteuid() and s.st_nlink==1 and
                        s.st_gid in (self.gid,os.getegid()) and pref.read_bytes()==b"30"):
                    erase(pref)
        self.ctl("daemon-reload")
        exists=saved[1][1] is not None
        if exists:
            self.ctl("enable" if tx["startup"] else "disable",name)
            if tx["active"]:self.ctl("start",name)
        self.verify(name,unit,tx["active"],tx["startup"],exists)
        for path,data,_ in saved:
            require((path.read_bytes() if path.exists() else None)==data,"Recovery verification failed")
        erase(pending)
        return "Recovery verified · previous installation restored"

    def transaction(self,op,key,name):
        binary=self.lib/FILES[key]
        unit=self.etc/name
        record=self.state/(name+".json")
        pending=self.state/(name+".pending")
        for d in (self.etc,self.lib,self.state):trusted(d,True)
        if op=="recover":return self.recover(key,name,pending)
        require(not os.path.lexists(pending),"Interrupted operation. Select Recover first.")
        state=self.read_status(name,unit)
        original={}
        for path in (unit,binary,record):
            if os.path.lexists(path):
                trusted(path)
                original[path]=(path.read_bytes(),stat.S_IMODE(path.stat().st_mode))
        first=op=="install"
        choice={"repair-on":True,"repair-off":False}.get(op)
        if choice is not None:op="repair"
        if first:
            require(state["LoadState"]=="not-found" and not original,"Existing installation preserved")
            old={}
        else:
            require(record in original,"No matching ownership record")
            old=json.loads(original[record][0])
            require(isinstance(old,dict) and old.get("uid")==self.uid and old.get("key")==key and
                    old.get("group")==self.group,"Different service owner")
            for path,field in ((unit,"unit"),(binary,"reader")):
                if path in original:
                    require(digest(original[path][0])==old[field],"Local modifications preserved")
                else:
                    require(op in ("repair","remove"),"Missing file. Use Repair first.")
        running=state["ActiveState"]=="active"
        enabled=state.get("UnitFileState")=="enabled"
        if op=="test":
            require(running,"Enable the reader first")
            return self.validate(key,name,0 if key=="hdd" else time.clock_gettime(time.CLOCK_BOOTTIME))
        if op=="restart":require(running,"Enable the reader first")
        if op=="update":
            require(self.scan["needs_update"](old,self.release(key)),"Already current or newer")
        replace=op in ("install","repair","update")
        remove=op=="remove"
        stamp=dict(old)
        if replace:
            release=self.release(key)
            payload,unit_data=self.inputs(key,name)
            require(release==self.release(key),"Package changed during setup")
            stamp=dict(uid=self.uid,group=self.group,key=key,**release,
                       reader=digest(payload),unit=digest(unit_data))
            if key=="hdd":
                stamp["pair"]=self.pair
                require(first or stamp["pair"]==old.get("pair"),"WD identities changed. Reinstall explicitly.")
        activate=op in ("install","enable","restart") or (replace and running)
        startup=op in ("install","enable") or op not in ("remove","disable") and enabled
        if op=="repair" and state["LoadState"]=="not-found":
            startup=old.get("startup",choice)
            require(type(startup)==bool,"Choose startup behavior for this legacy repair.")
            activate=startup
        stamp["startup"]=startup
        meta=json.dumps(stamp,sort_keys=True).encode()
        planned={record:meta}
        if replace:planned.update({binary:payload,unit:unit_data})
        if remove:planned={unit:None,binary:None,record:None}
        pref=self.state.parent/"hdd-interval"
        new_pref=False
        if replace and key=="hdd":
            trusted(pref.parent,True)
            new_pref=not os.path.lexists(pref)
            if not new_pref:
                s=pref.lstat()
                require(stat.S_ISREG(s.st_mode) and s.st_uid==os.geteuid() and s.st_gid==self.gid and
                        s.st_nlink==1 and not s.st_mode&7 and pref.read_bytes() in (b"10",b"30",b"60"),
                        "Existing interval preference needs review")
        tx=dict(schema=1,key=key,uid=self.uid,group=self.group,active=running,startup=enabled,
                new_pref=new_pref,files=[])
        for path in (binary,unit,record):
            data,mode=original.get(path,(None,0))
            after=planned.get(path,data)
            tx["files"].append(dict(mode=mode,before=None if data is None else base64.b64encode(data).decode(),
                                    digest=None if data is None else digest(data),
                                    after=None if after is None else digest(after)))
        # A crash at any later point leaves the original bytes and both fingerprints.
        atomic(pending,json.dumps(tx).encode(),0o600)
        try:
            if new_pref:
                atomic(pref,b"30",0o600)
                os.chown(pref,-1,self.gid)
                pref.chmod(0o660)
            if (running or state["ActiveState"]=="failed") and op!="enable":self.ctl("stop",name)
            if enabled and not startup:self.ctl("disable",name)
            if remove:
                for path in (unit,binary,record):erase(path)
                self.ctl("daemon-reload")
                self.verify(name,unit,False,False,False)
                message="Removed · settings retained"
            else:
                if replace:
                    atomic(binary,payload,0o644 if binary.suffix==".py" else 0o755)
                    atomic(unit,unit_data,0o644)
                    self.ctl("daemon-reload")
                current=self.read_status(name,unit)
                require(current["LoadState"]=="loaded","Service did not load")
                message="Stopped"
                if activate:
                    started=time.clock_gettime(time.CLOCK_BOOTTIME)
                    self.ctl("start",name)
                    message="Active · "+self.validate(key,name,started)
                if (current["UnitFileState"]=="enabled")!=startup:
                    self.ctl("enable" if startup else "disable",name)
                self.verify(name,unit,activate,startup)
                atomic(record,meta,0o644)
                message+=(" · starts automatically" if startup else " · startup off")
            erase(pending)
            return message
        except Exception as failure:
            try:self.recover(key,name,pending)
            except Exception as rollback:
                raise ValueError("Recovery pending. Check systemd and select Recover.") from rollback
            raise ValueError("Restored prior state · "+(str(failure) if isinstance(failure,ValueError)
                             else "check system journal")) from failure


    def batch(self,op,keys):
        result={}
        for key in keys:
            try:result[key]=dict(ok=True,message=self.process(op,key))
            except (OSError,ValueError,TypeError,KeyError,RuntimeError,subprocess.SubprocessError) as e:
                reason=str(e) if isinstance(e,ValueError) else "Setup failed. Check dependencies and journal."
                result[key]=dict(ok=False,message=reason)
        return result


def main():
    require(os.geteuid()==0 and Path(__file__).resolve()==BASE/"manage","Use the packaged manager through polkit")
    op,keys=request(sys.argv[1:])
    uid=int(os.environ["PKEXEC_UID"])
    require(0<uid<4294967295,"A desktop user is required")
    os.umask(0o022)
    for path in (BASE,):trusted(path,True)
    for file in ("manage","components.py","reader_quality.py","install-energy.py"):trusted(BASE/file)
    for path in (STATE.parent,STATE,Path("/usr/lib/aorus-desk")):
        path.mkdir(mode=0o755,exist_ok=True)
        trusted(path,True)
    with (STATE/".lock").open("a") as lock:
        fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
        result=Manager(uid).batch(op,keys)
    print(json.dumps(result))
    return 0 if all(r["ok"] for r in result.values()) else 1


if __name__=="__main__":
    try:sys.exit(main())
    except (ValueError,OSError,KeyError) as e:
        print(str(e),file=sys.stderr)
        sys.exit(1)
