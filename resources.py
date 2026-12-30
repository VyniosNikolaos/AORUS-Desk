# SPDX-License-Identifier: GPL-3.0-only
"""Unprivileged Desk resource reader. No settings, logs, network probes or GPU handles kept."""
import collections
import datetime
import json
import math
import os
from pathlib import Path
import runpy

quality=runpy.run_path(str(Path(__file__).with_name("reader_quality.py")))
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

MIB = 2**20
GIB = 2**30
PAGE = os.sysconf('SC_PAGE_SIZE')
HERTZ = os.sysconf('SC_CLK_TCK')


def read(p):
    try:
        return p.read_text(errors='replace').strip()
    except OSError:
        return ''


def number(value):
    m = re.match(r'^(-?\d+(?:\.\d+)?)', str(value or ''))
    return float(m[1]) if m else None


def num(p, scale=1):
    try:
        return int(read(p), 0) / scale
    except ValueError:
        return None


def ratio(a, b, scale=1):
    return scale*a/b if a is not None and b else None


def safe_name(s):
    return ''.join(c for c in s if c.isprintable())[:75]


def run(args, timeout=1):
    try:
        p = subprocess.run(args, stdin=subprocess.DEVNULL, capture_output=True, timeout=timeout,
                           env={**os.environ, 'LC_ALL':'C'})
        return p.stdout.decode(errors='replace') if p.returncode==0 else ''
    except (OSError, subprocess.TimeoutExpired):
        return ''


def process_start(pid):
    fields=raw('/proc/'+pid+'/stat').rpartition(b') ')[2].split()
    return fields[19].decode() if len(fields)>19 else None


def nvidia_active(sys=Path('/sys')):
    cards=[p for p in (sys/'bus/pci/devices').glob('*') if read(p/'vendor')=='0x10de'
           and read(p/'class').startswith('0x03')]
    return len(cards)==1 and read(cards[0]/'power/runtime_status')=='active'


def nvidia(xml):
    # A short-lived client. Its XML (which can include serials and paths) stays private.
    try:
        g = ET.fromstring(xml).find('gpu')
    except ET.ParseError:
        g = None
    if g is None:
        return {'error':'No NVIDIA response. Check the driver and nvidia-smi.'}
    def first(*paths):
        for path in paths:
            n = number(g.findtext(path))
            if n is not None:
                return n
    result = {'model':safe_name(g.findtext('product_name') or 'NVIDIA'),
              'state':g.findtext('performance_state'), 'apps':[]}
    for key in ('total','used','reserved','free'):
        result[key] = first('fb_memory_usage/'+key)
    for key in ('gpu','memory','encoder','decoder'):
        result[key] = first('utilization/'+key+'_util')
    for key in ('graphics','mem'):
        result[key+'_clock'] = first('clocks/'+key+'_clock')
    for key in ('current_link_width','max_link_width','current_link_gen','max_link_gen'):
        result[key] = first('pci/pci_gpu_link_info//'+key)
    result.update(temp=first('temperature/gpu_temp'),hotspot=first('temperature/gpu_hotspot_temp',
                  'temperature/gpu_hot_spot_temp'),memory_temp=first('temperature/memory_temp'),
                  watts=first('gpu_power_readings/instant_power_draw','gpu_power_readings/average_power_draw',
                              'gpu_power_readings/power_draw','power_readings/power_draw'),
                  limit=first('gpu_power_readings/current_power_limit','gpu_power_readings/power_limit',
                              'power_readings/power_limit'))
    active = []
    for group in ('clocks_event_reasons','clocks_throttle_reasons'):
        for entry in g.findall(group+'/*'):
            if entry.text=='Active':
                active.append(re.sub(r'^clocks_(event|throttle)_reason_', '', entry.tag).replace('_',' '))
    result['reasons'] = ', '.join(active) or ('None active' if any(
        g.findall(k+'/*') for k in ('clocks_event_reasons','clocks_throttle_reasons')) else 'Unavailable')
    for item in g.findall('processes/process_info')[:256]:
        pid = item.findtext('pid') or ''
        # Never pass the command line, path, arguments or environment into the GUI.
        name = read(Path('/proc')/pid/'comm') if pid.isdigit() else ''
        result['apps'].append({'pid':pid, 'start':process_start(pid) if pid.isdigit() else None, 'name':safe_name(name) or 'GPU client',
                                'kind':item.findtext('type'), 'mib':first_value(item,'used_memory')})
    return result


def first_value(node, path):
    return number(node.findtext(path))


def cpus(text):
    ids=set()
    for lo,hi in re.findall(r'(\d+)(?:-(\d+))?',text):
        ids.update(range(int(lo), min(8191,int(hi or lo))+1))
    return ids


def delta(a,b):
    if a is None or b is None or len(a)!=len(b) or any(y<x for x,y in zip(a,b)):
        return None
    return [y-x for x,y in zip(a,b)]


def pressure(proc):
    result={}
    for name in ('cpu','memory','io'):
        for line in read(proc/'pressure'/name).splitlines():
            kind=line.split()[0]
            if kind not in ('some','full') or (name=='cpu' and kind=='full'):
                continue
            for window,pct in re.findall(r'avg(10|60|300)=(\d+(?:\.\d+)?)',line):
                if float(pct)<=100:
                    result[f'{name}_{kind}_{window}']=float(pct)
    return result


def battery(root, ac):
    for p in sorted(root.glob('*')):
        if read(p/'type')!='Battery' or read(p/'scope')=='Device':
            continue
        data=dict(re.findall(r'^POWER_SUPPLY_(\w+)=(.*)$', read(p/'uevent'),re.M))
        get=lambda k:number(data.get(k))
        unit = 'ENERGY' if get('ENERGY_FULL') else 'CHARGE'
        now,full,design=[get(unit+'_'+k) for k in ('NOW','FULL','FULL_DESIGN')]
        v=get('VOLTAGE_NOW')
        power=get('POWER_NOW')
        if power is None and v and get('CURRENT_NOW') is not None:
            power=v*abs(get('CURRENT_NOW'))/1e6
        cap = get('VOLTAGE_MIN_DESIGN') if unit=='CHARGE' else 1e6
        health=ratio(full,design,100)
        status=data.get('STATUS')
        wh=ratio(now,1e6) if unit=='ENERGY' else (now*v/1e12 if v and now is not None else None)
        watts=ratio(power,1e6)
        return dict(status=status, health=health,wear=max(0,100-health) if health else None,
                    voltage=ratio(v,1e6),cycles=get('CYCLE_COUNT'),temp=ratio(get('TEMP'),10),
                    percent=get('CAPACITY'),watts=watts,design=design*cap/1e12 if cap and design else None,
                    full=full*cap/1e12 if cap and full else None,remaining=wh,
                    runtime=ratio(wh,watts) if status=='Discharging' else None,
                    on_ac_draw=bool(ac==1 and status=='Discharging'),approx=unit=='CHARGE',
                    ceiling=get('CHARGE_CONTROL_END_THRESHOLD'))
    return {}


def disk_stats(proc,sys,prev,dt):
    current={}; rows=[]
    for line in read(proc/'diskstats').splitlines():
        p=line.split()
        if len(p)<14 or not re.fullmatch(r'(?:[sv]d[a-z]+|nvme\d+n\d+|mmcblk\d+)',p[2]):
            continue
        name=p[2]; node=sys/'class/block'/name
        dev=p[0]+':'+p[1]
        # Reads, sectors, milliseconds. Writes, sectors, milliseconds. Busy and weighted time.
        vals=[int(p[i]) for i in (3,5,6,7,9,10,12,13)]
        ident=(dev,name,read(node/'diskseq'))
        current[ident]=vals
        diff=delta(prev.get(ident),vals) if dt else None
        row=dict(name=name,dev=dev,queue=int(p[11]),scsi=num(node/'device/ioerr_cnt'),
                 timeouts=num(node/'device/iotmo_cnt'),generation=ident[2],
                 state=read(node/'device/power/runtime_status') or read(node/'device/state') or None)
        sched=re.search(r'\[(.*?)\]',read(node/'queue/scheduler'))
        row['scheduler']=sched[1] if sched else None
        if diff:
            r,sr,rt,w,sw,wt,busy,weighted=diff
            row.update(r_iops=r/dt,w_iops=w/dt,r_ms=ratio(rt,r),w_ms=ratio(wt,w),
                       r_size=ratio(sr,r,.5),w_size=ratio(sw,w,.5),r_rate=sr/(2048*dt),
                       w_rate=sw/(2048*dt),busy=min(100,busy/(10*dt)),depth=weighted/(1000*dt))
        rows.append(row)
    return rows,current


def topology(node):
    q=node/'queue'
    info=dict(rotational=num(q/'rotational'),read_ahead=num(q/'read_ahead_kb'),
              requests=num(q/'nr_requests'),depth_limit=num(node/'device/queue_depth'),
              options=read(q/'scheduler').replace('[','').replace(']',''))
    try:
        for parent in (node/'device').resolve().parents:
            if not (parent/'bInterfaceProtocol').exists():continue
            usb=parent.parent
            driver=parent/'driver'
            info.update(bus=driver.resolve().name if driver.is_symlink() else None,
                        protocol=read(parent/'bInterfaceProtocol'),speed=num(usb/'speed'))
            # Cached USB descriptors only. 08/06/62 is a UAS mass-storage interface.
            try:
                with (usb/'descriptors').open('rb') as fd:data=fd.read(65536)
                pos=0
                while pos+2<=len(data) and data[pos]>=2:
                    if data[pos]>=9 and data[pos+1]==4 and data[pos+5:pos+8]==bytes([8,6,98]):
                        info['uas']='Advertised'
                    pos+=data[pos]
            except OSError:pass
            break
    except (OSError,RuntimeError):pass
    return info


def btrfs_counts(sys):
    result={}
    for path in (sys/'fs/btrfs').glob('*/devinfo/*/error_stats'):
        for field,n in re.findall(r'^(\w+)\s+(\d+)$',read(path),re.M):
            result[(path,field)]=int(n)
    return result


def filesystems(proc,sys):
    # Never stat remote filesystems. Ignore bind duplicates and stay away from block device nodes.
    fs=[];seen=set(); alloc={}
    for root in (sys/'fs/btrfs').glob('*'):
        for dev in (root/'devices').glob('*'):
            info={}
            for part in ('data','metadata'):
                base=root/'allocation'/part
                for field in ('bytes_used','total_bytes'):
                    info[part+'_'+field]=num(base/field,GIB)
            errors=[int(n) for f in (root/'devinfo').glob('*/error_stats') for n in re.findall(r' (\d+)$',read(f),re.M)]
            if errors: info['errors']=sum(errors)
            info['metadata_pct']=ratio(info.get('metadata_bytes_used'),info.get('metadata_total_bytes'),100)
            alloc[dev.name]=info
    for line in read(proc/'self/mountinfo').splitlines():
        try:
            a,b=line.split(' - ',1)
            kind,src=b.split()[:2]
            if kind not in ('btrfs','ext4','ext3','xfs','vfat','ntfs','ntfs3','exfat','f2fs') or not src.startswith('/dev/') or src in seen:
                continue
            path=re.sub(r'\\([0-7]{3})',lambda m:chr(int(m[1],8)),a.split()[4])
            stat=os.statvfs(path)
            seen.add(src)
            fs.append(dict(device=Path(src).name,fs=kind,size=stat.f_blocks*stat.f_frsize/GIB,
                           free=stat.f_bavail*stat.f_frsize/GIB,**alloc.get(Path(src).name,{})))
        except (ValueError,IndexError,OSError):
            continue
    return fs


def cpu_snapshot(proc,sys,old,dt,detail):
    base=sys/'devices/system/cpu'
    perf=cpus(read(sys/'bus/event_source/devices/cpu_core/cpus'))
    eff=cpus(read(sys/'bus/event_source/devices/cpu_atom/cpus'))
    rows=[]; counters={}; idle={}; classes={}
    text=read(proc/'stat')
    for key in ('ctxt','intr'):
        match=re.search(r'^'+key+r' (\d+)',text,re.M)
        if match:
            counters[key]=[int(match[1])]
    for line in text.splitlines():
        if not re.match(r'^cpu\d+ ',line):continue
        fields=line.split()
        i=int(fields[0][3:]); vals=list(map(int,fields[1:9]))
        if len(vals)<5:continue
        counters[i]=vals
        diff=delta(old.get(i),vals) if dt else None
        group='P' if i in perf else 'E' if i in eff else 'CPU'
        row={'id':i,'kind':group}
        if diff and sum(diff):
            row['load']=100*(sum(diff)-diff[3]-diff[4])/sum(diff)
            classes.setdefault(group,[]).append(row['load'])
        if detail:
            p=base/f'cpu{i}'
            row.update(core=num(p/'topology/core_id'),avg=num(p/'cpufreq/cpuinfo_avg_freq',1000),
                       limit=num(p/'cpufreq/scaling_max_freq',1000),
                       hits=num(p/'thermal_throttle/core_throttle_count'),
                       power_hits=num(p/'thermal_throttle/core_power_limit_count'))
            for state in (p/'cpuidle').glob('state*'):
                name=read(state/'name')
                t=num(state/'time')
                if name and t is not None:
                    key=(i,state.name)
                    counters[key]=[t]
                    d=delta(old.get(key),[t]) if dt else None
                    if d:idle[name]=idle.get(name,0)+d[0]
        rows.append(row)
    result={'cores':rows}
    for k,v in classes.items():result[k+'_load']=sum(v)/len(v)
    for k in ('ctxt','intr'):
        d=delta(old.get(k),counters.get(k)) if dt else None
        if d:result[k]=d[0]/dt
    if idle and rows:
        result['idle']={k:min(100,v/1e4/dt/len(rows)) for k,v in idle.items()}
    for field in ('ce_count','ue_count'):
        counts=[num(p) for p in (sys/'devices/system/edac/mc').glob('mc[0-9]*/'+field)]
        if counts and all(v is not None for v in counts):result[field]=sum(counts)
    return result,counters

def group_name(unit):
    name=re.sub(r'\.(scope|slice|service)$','',unit).split('@')[0]
    name=re.sub(r'^app-(?:flatpak-|gnome-)?','',name)
    return safe_name(re.sub(r'-(?:[0-9]+|[0-9a-f]{16,})$','',name).replace(r'\x2d','-')) or 'Other'


def raw(path):
    try:
        with open(path,'rb') as f:return f.read(65536)
    except OSError:return b''


def group_psi(path):
    out={}
    for metric in ('io','memory','cpu'):
        for line in raw(path+'/'+metric+'.pressure').splitlines():
            match=re.match(rb'(some|full) avg10=([\d.]+)',line)
            if match:out[metric+'_'+match[1].decode()]=float(match[2])
    return out


def app_io(sys,devices,prev,dt,proc=Path('/proc')):
    todo=[str(sys/'fs/cgroup')]; now={}; rows=[]; pressure=[]; budget=2048
    while todo and budget:
        try:
            with os.scandir(todo.pop()) as links:
                paths=[entry for entry in links if entry.is_dir(follow_symlinks=False)]
        except OSError:continue
        for path in paths:
            if not budget:break
            budget-=1
            if path.name.endswith('.slice') or re.fullmatch(r'user@\d+\.service',path.name):
                todo.append(path.path);continue
            if not path.name.endswith(('.scope','.service')):
                todo.append(path.path);continue
            name=group_name(path.name)
            desktop=path.name.startswith(('plasma-kwin','plasma-plasmashell','kwin','plasmashell.'))
            if path.name.endswith('.scope'):
                first=raw(path.path+'/cgroup.procs').split(None,1)
                if first and first[0].isdigit():
                    pid=int(first[0])
                    title=safe_name(read(proc/str(pid)/'comm'))
                    if title:name=f'{title} · {pid}'
            ident=str(path.inode())
            psi=group_psi(path.path)
            if psi or desktop:pressure.append(dict(psi,name=name,unit=safe_name(path.name),desktop=desktop,group=ident))
            for line in raw(path.path+'/io.stat').splitlines():
                parts=line.split()
                if not parts:continue
                dev=parts[0].decode()
                if dev not in devices:continue
                vals=dict(k.split(b'=',1) for k in parts[1:] if b'=' in k)
                key=(ident,dev)
                now[key]=[int(vals.get(k,0)) for k in (b'rbytes',b'wbytes',b'rios',b'wios')]
                d=delta(prev.get(key),now[key]) if dt else None
                if d and any(d):
                    rows.append(dict(name=name,disk=devices[dev],group=ident,read=d[0]/MIB/dt,
                                     write=d[1]/MIB/dt,ops=(d[2]+d[3])/dt))
    pressure.sort(key=lambda r:(not r['desktop'],-r.get('io_some',0),-r.get('memory_some',0),-r.get('cpu_some',0)))
    return sorted(rows,key=lambda x:-x['ops'])[:100],now,pressure[:256],not budget


def blocked_tasks(proc,limit=6000):
    # Scan only on demand or during observed stalls. Do not inspect stacks or arguments.
    rows=[]
    for pid in os.listdir(proc):
        if not pid.isdecimal():continue
        root=proc/pid/'task'
        try:tids=os.listdir(root)
        except OSError:continue
        for tid in tids:
            if limit<=0 or len(rows)>=50:return rows,True
            limit-=1
            if not tid.isdecimal():continue
            base=str(root)+'/'+tid
            stat=raw(base+'/stat')
            if stat.rpartition(b') ')[2][:2]!=b'D ':continue
            name=safe_name(stat.partition(b'(')[2].rpartition(b') ')[0].decode(errors='replace'))
            cause=read(Path(base)/'wchan')
            rows.append(dict(pid=int(pid),tid=int(tid),name=name,wait=safe_name(cause) if cause!='0' else None))
    return rows,False


def desktop_reply():
    # Address the current unique owners only. Never activate a service.
    result={}
    try:
        import dbus
        if not os.environ.get('DBUS_SESSION_BUS_ADDRESS'):return result
        try:bus=dbus.SessionBus()
        except dbus.DBusException:return result
        for key,service in (('kwin','org.kde.KWin'),('plasma','org.kde.plasmashell')):
            try:
                owner=bus.get_name_owner(service)
                t=time.monotonic()
                bus.call_blocking(owner,'/','org.freedesktop.DBus.Peer','Ping','',(),timeout=.20)
                result[key]=(time.monotonic()-t)*1000
            except dbus.DBusException as e:
                if e.get_dbus_name()=='org.freedesktop.DBus.Error.NoReply':result[key+'_timeout']=True
    except (ImportError,OSError,RuntimeError):pass
    return result


def memory(proc,sys,old,dt):
    fields={k:int(v)/MIB for k,v in re.findall(r'^(\w+):\s+(\d+) kB',read(proc/'meminfo'),re.M)}
    data={k:fields.get(k) for k in ('Dirty','Writeback','SwapCached','AnonPages','Shmem','Cached',
          'Slab','KernelStack','PageTables','SReclaimable','SUnreclaim','Buffers','Unevictable','MemAvailable')}
    vm={k:int(v) for k,v in re.findall(r'^(\w+) (\d+)$',read(proc/'vmstat'),re.M)}
    for k in ('swpin_zero','swpout_zero','pgmajfault','pgscan_direct','pgscan_kswapd',
              'workingset_refault_anon','pswpin','pswpout','oom_kill'):
        if k not in vm:continue
        if k=='oom_kill':data[k]=vm[k]
        if dt and k in old and vm[k]>=old[k]:
            data[k+'_s']=(vm[k]-old[k])/dt
    return data,vm


def net_snapshot(proc,sys,old,dt):
    now={}; rows=[]
    for line in read(proc/'net/dev').splitlines()[2:]:
        if ':' not in line:continue
        key,values=line.split(':',1)
        key=key.strip()
        if key=='lo' or not re.fullmatch(r'[\w.-]+',key):continue
        v=list(map(int,values.split()))
        if len(v)<12:continue
        node=sys/'class/net'/key
        now[key]=[v[i] for i in (0,8,2,10,3,11)]
        row=dict(name=key,state=read(node/'operstate') or None,rx=v[0]/GIB,tx=v[8]/GIB,
                 errors=v[2]+v[10],drops=v[3]+v[11])
        change=delta(old.get(key),now[key]) if dt else None
        if change:
            row.update(down=change[0]/MIB/dt,up=change[1]/MIB/dt,errors_s=sum(change[2:4])/dt,drops_s=sum(change[4:])/dt)
        rows.append(row)
    data={'interfaces':rows}
    snmp=read(proc/'net/snmp').splitlines()
    lines=[line.split() for line in snmp if line.startswith('Tcp:')]
    if len(lines)==2 and 'RetransSegs' in lines[0]:
        n=int(lines[1][lines[0].index('RetransSegs')])
        now[None]=[n]; data['retrans']=n
        change=delta(old.get(None),[n]) if dt else None
        if change:data['retrans_s']=change[0]/dt
    for kind,fields in (('Udp',('InDatagrams','OutDatagrams','InErrors')),('Tcp',('ActiveOpens','PassiveOpens','EstabResets'))):
        metrics=[line.split() for line in snmp if line.startswith(kind+':')]
        if len(metrics)!=2:continue
        mapping=dict(zip(*metrics))
        for field in fields:
            if field not in mapping:continue
            now[field]=[int(mapping[field])]
            change=delta(old.get(field),now[field]) if dt else None
            if change:data[field]=change[0]/dt
    return data,now


class GroupTraffic:
    """Only delivery counts from the optional, per-user service enter this process."""
    def __init__(self,uid,sysroot=Path('/sys'),runtime=Path('/run')):
        self.path=runtime/f'aorus-desk-network-{uid}/sample.json'
        self.root=sysroot/f'fs/cgroup/user.slice/user-{uid}.slice/user@{uid}.service'
        self.reset()

    def reset(self):
        self.started=self.when=None
        self.names={}
        self.prev={}
        self.base={}
        self.report={}

    def discover(self):
        todo=[(self.root,None)]
        budget=4096
        while todo and budget:
            root,parent=todo.pop()
            try:
                with os.scandir(root) as items:
                    for child in items:
                        if not child.is_dir(follow_symlinks=False):
                            continue
                        label=parent
                        if not label and child.name.endswith(('.scope','.service')):
                            label=group_name(child.name)
                        if label:
                            self.names[child.inode()]=label
                        todo.append((child.path,label))
                        budget-=1
                        if not budget:
                            break
            except OSError:
                continue
        return not budget

    def snapshot(self,now):
        try:
            with self.path.open("rb") as f:
                raw=f.read(327681)
            if len(raw)>327680:
                return {}
            sample=json.loads(raw)
            start,stamp,totals=quality["network"](sample,now)
        except (OSError,ValueError,TypeError,KeyError,OverflowError,RecursionError):
            return {}
        if start!=self.started or stamp<self.when:
            self.reset()
            self.started=start
        if stamp==self.when:
            return dict(self.report,age=now-stamp)
        dt=stamp-self.when if self.when is not None else None
        short=dt is not None and 0<dt<=16
        limited=any(totals[-1])
        if any(k>0 and k not in self.prev and k not in self.names for k in totals):
            limited=self.discover() or limited
        grouped={}
        for key,values in totals.items():
            previous=self.prev.get(key,(0,0))
            if key not in self.base:
                self.base[key]=values if self.when is None else (0,0)
            amount=delta(self.base[key],values)
            step=delta(previous,values)
            if not amount or not step:
                self.base[key]=values
                limited=True
                continue
            if not any(values):
                continue
            name=self.names.get(key,"Unassigned or exited")
            row=grouped.setdefault(name,dict(name=name,rx=0.,tx=0.))
            row["rx"]+=amount[0]/MIB
            row["tx"]+=amount[1]/MIB
            if short:
                row["down"]=row.get("down",0.)+step[0]/MIB/dt
                row["up"]=row.get("up",0.)+step[1]/MIB/dt
        self.names={k:n for k,n in self.names.items() if k in totals}
        self.base={k:n for k,n in self.base.items() if k in totals}
        rows=sorted(grouped.values(),key=lambda r:-(r.get('down',0)+r.get('up',0)))
        self.prev,self.when=totals,stamp
        self.report=dict(rows=rows[:256],partial=limited or len(rows)>256,age=now-stamp,
                         seconds=stamp-start,sample=stamp)
        return self.report


def unit_traffic(prev,dt):
    # Only existing IPAccounting counters, no packet inspection, policy changes or new units.
    rows=[];current={};limited=False
    try:import dbus
    except ImportError:return rows,current,False
    if not os.environ.get('DBUS_SESSION_BUS_ADDRESS'):return rows,current,False
    try:
        bus=dbus.SessionBus()
        owner=bus.get_name_owner('org.freedesktop.systemd1')
        units=bus.call_blocking(owner,'/org/freedesktop/systemd1','org.freedesktop.systemd1.Manager',
                                'ListUnits','',(),timeout=.3)
        stop=time.monotonic()+.35
        for item in units:
            unit=str(item[0])
            if item[3]!='active' or not unit.endswith(('.scope','.service')):continue
            if time.monotonic()>stop:limited=True;break
            def prop(key):
                return bus.call_blocking(owner,item[6],'org.freedesktop.DBus.Properties','Get','ss',
                    ('org.freedesktop.systemd1.'+unit.split('.')[-1].title(),key),timeout=.06)
            try:
                if not prop('IPAccounting'):continue
                values=[int(prop(k)) for k in ('IPIngressBytes','IPEgressBytes')]
            except dbus.DBusException:continue
            if any(n<0 or n>=2**64-1 for n in values):continue
            current[unit]=values
            row=dict(name=group_name(unit),rx=values[0]/MIB,tx=values[1]/MIB)
            diff=delta(prev.get(unit),values) if dt else None
            if diff:row.update(down=diff[0]/MIB/dt,up=diff[1]/MIB/dt)
            rows.append(row)
    except dbus.DBusException:limited=True
    return rows,current,limited


def links(rows,sys):
    for row in rows:
        key=row['name']; node=sys/'class/net'/key
        if (node/'wireless').exists() or (node/'phy80211').exists():
            text=run(['/usr/bin/iw','dev',key,'link'],.6)
            for k,pattern in (('signal',r'signal:\s*(-?\d+)'),('speed',r'tx bitrate:\s*([\d.]+)'),
                              ('receive',r'rx bitrate:\s*([\d.]+)')):
                match=re.search(pattern,text)
                if match:row[k]=float(match[1])
        elif row['state']=='up':
            speed=num(node/'speed')
            if speed and speed>0:row['speed']=speed


def tcp_counters(text):
    # A connection's inode is temporary bookkeeping in the reader, never sent to the GUI.
    counters={};pid=None;inode=None
    for line in text.splitlines():
        if line and not line[0].isspace():
            m=re.search(r'pid=(\d+)',line)
            ino=re.search(r'\bino:(\d+)',line)
            pid=int(m[1]) if m else None
            inode=ino[1] if ino else None
            if pid and inode:counters.setdefault(pid,{})[inode]=[0,0]
        if pid and inode:
            for field,n in re.findall(r'\b(bytes_received|bytes_sent):(\d+)',line):
                counters[pid][inode][int(field=='bytes_sent')]=int(n)
    return counters


def ping_default(proc):
    import socket,struct
    for line in read(proc/'net/route').splitlines()[1:]:
        v=line.split()
        if len(v)<8 or v[1]!='00000000' or v[7]!='00000000' or not int(v[3],16)&2:continue
        gateway=socket.inet_ntoa(struct.pack('=I',int(v[2],16)))
        result=run(['/usr/bin/ping','-n','-c','1','-W','1',gateway],2)
        ms=re.search(r'time[=<]([\d.]+)',result)
        return float(ms[1]) if ms else None
    return None


def proc_stats(proc,previous,dt,full,tcp):
    current={};rows=[];short=False
    for entry in os.listdir(proc) if full else map(str,set(tcp)|{pid for pid,start in previous if previous[pid,start].get('net')}):
        if not entry.isdecimal():continue
        if len(current)>=4096:short=True;break
        pid=int(entry)
        prefix=str(proc)+'/'+entry
        line=raw(prefix+'/stat').decode(errors='replace')
        fields=line.rsplit(')',1)[-1].split()
        if len(fields)<22:continue
        key=(pid,fields[19])
        last=previous.get(key,{}) if dt else {}
        name=safe_name(line.partition('(')[2].rsplit(')',1)[0])
        row=dict(name=name,pid=pid,start=fields[19],state=fields[0],threads=int(fields[17]),rss=int(fields[21])*PAGE/MIB)
        new=current[key]={'ticks':[int(fields[11])+int(fields[12])],'maj':[int(fields[9])]}
        diff=delta(last.get('ticks'),new['ticks'])
        if diff:row['cpu']=diff[0]*100/(HERTZ*dt)
        diff=delta(last.get('maj'),new['maj'])
        if diff:row['faults']=diff[0]/dt
        if full:
            match=re.search(rb'\nVmSwap:\s+(\d+)',raw(prefix+'/status'))
            if match:
                row['swap']=int(match[1])/1024
                new['swap']=[row['swap']]
                if 'swap' in last:row['swap_change']=(row['swap']-last['swap'][0])/dt
            io=raw(prefix+'/io')
            match=re.search(rb'(?:^|\n)read_bytes: (\d+)\nwrite_bytes: (\d+)',io)
            if match:
                new['io']=[int(match[1]),int(match[2])]
                d=delta(last.get('io'),new['io'])
                if d:row.update(read=d[0]/dt/MIB,write=d[1]/dt/MIB)
        if pid in tcp or last.get('net'):
            sockets=new['net']=tcp.get(pid,{})
            old=last.get('net',{})
            row.update(received=sum(a for a,b in sockets.values())/MIB,sent=sum(b for a,b in sockets.values())/MIB,
                       sockets=len(sockets))
            if last:
                row.update(opened=len(sockets.keys()-old.keys()),closed=len(old.keys()-sockets.keys()))
                increments=[delta(old[k],sockets[k]) for k in sockets.keys()&old.keys()]
                valid=[d for d in increments if d is not None]
                if valid:row.update(down=sum(d[0] for d in valid)/dt/MIB,up=sum(d[1] for d in valid)/dt/MIB)
        rows.append(row)
    return rows,current,short


def intel(sys,proc,prev,dt):
    # Read only already-open Intel DRM clients. Never open a GPU device.
    card=next((x for x in (sys/'class/drm').glob('card[0-9]*')
               if x.name[4:].isdigit() and read(x/'device/vendor')=='0x8086'),None)
    if card is None:return {},{}
    nodes={x.name for x in (card/'device/drm').glob('*')}
    data={'mhz':num(card/'gt_act_freq_mhz'),'max':num(card/'gt_max_freq_mhz')}
    now={}; apps={}; counts=collections.Counter(); budget=60000
    for pp in proc.iterdir():
        if not pp.name.isdecimal() or budget<=0:continue
        try:
            with os.scandir(pp/'fd') as fds:
                for fd in fds:
                    budget-=1
                    if budget<0:break
                    try:target=os.readlink(fd.path)
                    except OSError:continue
                    if not target.startswith('/dev/dri/') or target.split('/')[-1] not in nodes:continue
                    info=read(pp/'fdinfo'/fd.name)
                    fields=dict(re.findall(r'^drm-([\w-]+):\s*([^\n]+)',info,re.M))
                    if fields.get('driver') not in ('i915','xe'):continue
                    ident=fields.get('client-id')
                    if not ident or ident in now:continue
                    now[ident]={}
                    app=apps.setdefault(pp.name,{'pid':int(pp.name),'name':safe_name(read(pp/'comm')),'start':process_start(pp.name)})
                    for k,v in fields.items():
                        if k.startswith('engine-') and not k.startswith('engine-capacity-') and v.endswith(' ns'):
                            val=int(v.split()[0])
                            now[ident][k]=val
                            old=prev.get(ident,{}).get(k)
                            if dt and old is not None and val>=old:
                                pct=(val-old)/dt/1e7
                                engine=k[7:]
                                counts[engine]+=pct
                                app[engine]=app.get(engine,0)+pct
                        elif k in ('resident-system','total-system','resident-local0','resident-system0','total-system0'):
                            match=re.fullmatch(r'(\d+) (KiB|MiB|B)',v)
                            if match:
                                key=k.split('-')[0]
                                app[key]=app.get(key,0)+int(match[1])*{'KiB':1024,'MiB':MIB,'B':1}[match[2]]/MIB
        except OSError:
            continue
    # Direct average, then energy counters labelled for this GPU only.
    for h in (card/'device/hwmon').glob('hwmon*'):
        watts=num(h/'power1_average',1e6)
        if watts is not None:data.update(watts=watts,power_source='DRM hwmon')
        energy=num(h/'energy1_input')
        if energy is not None:
            now['energy']=energy
            if dt and 'energy' in prev and 0<=energy-prev['energy']<dt*500e6 and 'watts' not in data:
                data.update(watts=(energy-prev['energy'])/dt/1e6,power_source='DRM energy')
    if 'watts' not in data:
        for domain in (sys/'class/powercap').glob('intel-rapl:*:*'):
            if read(domain/'name').lower() not in ('gpu','graphics','igpu'):continue
            val=num(domain/'energy_uj')
            if val is None:continue
            now['rapl']=val
            if dt and 'rapl' in prev:
                change=val-prev['rapl']
                if change<0:change+=num(domain/'max_energy_range_uj') or 0
                if 0<=change<dt*500e6:data.update(watts=change/dt/1e6,power_source='GPU RAPL')
            break
    data.update(apps=list(apps.values()),engines=dict(counts),limited=budget<=0)
    return data,now


def hardware_events():
    # Keep counters only. A missing or restricted journal is not a clean bill of health.
    out=run(['/usr/bin/journalctl','-k','-b','--since=-20 seconds','--no-pager','-q','-n','200',
             '--output=json','--output-fields=MESSAGE'],1)
    events=[]
    for line in out.splitlines():
        try:
            item=json.loads(line)
            msg=str(item.get('MESSAGE','')).lower()
            stamp=int(item['__MONOTONIC_TIMESTAMP'])
        except (ValueError,TypeError,KeyError):
            continue
        for k,pattern in (('Hardware error',r'hardware error|machine check exception|edac .* (ce|ue) '),
                         ('Storage reset',r'nvme\S*:.*reset|ata\d+.*hard resetting link|uas_eh_device_reset_handler'),
                         ('Storage error',r'blk_update_request:.*error|i/o error, dev |nvme.*timeout|btrfs (?:error|critical) \('),
                         ('USB reset',r'reset .*usb device'),
                         ('GPU error',r'nvrm: xid|gpu hang|i915.*gpu reset')):
            if re.search(pattern,msg):
                events.append((stamp,k));break
    return events,bool(out)


LIMITS=quality["LIMITS"]


def limit_sample(now, path=Path('/run/aorus-desk-limits/sample.json')):
    try:
        if path.stat().st_size>2048:
            return {}
        d=json.loads(path.read_bytes())
        age,n=quality["limits"](d,now)
        rows=[dict(name=name,active="Yes" if d['current']&(1<<bit) else "No",
                   history="Seen" if d['logged']&(1<<bit) else "Clear",
                   hits=hits,share=100*hits/n) for (bit,name),hits in zip(LIMITS,d['hits'])]
        return dict(rows=rows,age=age,n=n,hz=d['hz'],start=d['start'],
                    counts=[n,d['limited'],d['hits'][7],d['hits'][8]])
    except (OSError,ValueError,TypeError,KeyError,IndexError,OverflowError):
        return {}


def limit_interval(prev,cur):
    if not cur or prev.get('start')!=cur['start']:
        return {}
    change=delta(prev['counts'],cur['counts'])
    if not change or not change[0] or max(change[1:])>change[0]:
        return {}
    return dict(limit_n=change[0],**{key:round(100*count/change[0],3)
                for key,count in zip(('power_limit','pl1','pl2'),change[1:])})


class Reader:
    def __init__(self,proc=Path('/proc'),sysroot=Path('/sys')):
        self.proc=proc
        self.sys=sysroot
        self.health={}
        self.prev={}
        self.timings={}
        self.cache={}
        self.journal_after=int(time.clock_gettime(time.CLOCK_MONOTONIC)*1e6)
        self.net_totals=[0,0]
        self.traffic=GroupTraffic(os.getuid(),sysroot) if proc==Path("/proc") else None

    def due(self,key,t,period):
        if t-self.timings.get(key,-1000)<period:return False
        self.timings[key]=t
        return True

    def tick(self,req):
        proc=self.proc; sysroot=self.sys
        now=time.clock_gettime(time.CLOCK_BOOTTIME)
        old=self.prev
        span=now-old.get('t',now)
        gap=bool(req.get('gap') or span>6 or span<.25)
        dt=span if not gap else None
        if gap:
            self.cache={};self.timings={}
        page=req.get('page','')
        io,disks=disk_stats(proc,sysroot,old.get('disks',{}),dt)
        mem,vm=memory(proc,sysroot,old.get('vm',{}),dt)
        psi=pressure(proc)
        cpu,counters=cpu_snapshot(proc,sysroot,old.get('cpu',{}),dt,page=='cpu')
        net,network=net_snapshot(proc,sysroot,old.get('net',{}),dt)
        bat=battery(sysroot/'class/power_supply',req.get('ac'))
        out=dict(psi=psi,mem=mem,drives=io,cpu=cpu,net=net,battery=bat,t=now,span=dt)
        state={k:req.get(k) for k in ('ac','profile','gpu','sleep','throttle_total')}
        state.update(t=now,vm=vm,disks=disks,cpu=counters,net=network,
                     timeouts={(r['name'],r['generation']):r['timeouts'] for r in io if r['timeouts'] is not None},
                     edac={k:cpu[k] for k in ('ce_count','ue_count') if k in cpu})
        limits=limit_sample(now) if proc==Path('/proc') else {}
        state['limits']=limits
        interval=limit_interval(old.get('limits',{}),limits) if dt else {}
        if page=='cpu':out['limits']=limits
        psi_io=psi.get('io_full_10',0)
        triggers=[]
        if interval.get('power_limit'):triggers.append('CPU power limit')
        if psi_io>=15:triggers.append('I/O stall')
        if psi.get('memory_full_10',0)>=2:triggers.append('Memory stall')
        if psi.get('cpu_some_10',0)>=25:triggers.append('CPU contention')
        if req.get('lag',0)>250:triggers.append('Desk event loop delay')
        if bat.get('on_ac_draw'):triggers.append('Battery discharge on AC')
        if any(max(r.get('r_ms') or 0,r.get('w_ms') or 0)>=100 for r in io):
            triggers.append('Slow disk requests')
        window=req.get('window') or {}
        if window.get('thermal_hit') or (window.get('throttle') or 0)>0:
            triggers.append('CPU thermal limit')
        if req.get('resume'):triggers.append('Resume')
        if old and req.get('base_missing'):triggers.append('Sensor gap')
        if old:
            if gap:triggers.append('Monitoring gap')
            for k,reason in [('sleep','Resume'),('profile','Power profile changed'),
                             ('ac','AC connected' if req.get('ac') else 'Battery power'),
                             ('gpu','GPU idle' if req.get('gpu')=='suspended' else 'GPU wake')]:
                if old.get(k)!=state[k] and old.get(k) is not None and state[k] is not None:
                    if k!='gpu' or state[k] in ('suspended','active'):triggers.append(reason)
            if (state.get('throttle_total') or 0)>(old.get('throttle_total') or 0) and old.get('throttle_total') is not None:
                triggers.append('CPU thermal limit')
            if vm.get('oom_kill',0)>old['vm'].get('oom_kill',math.inf):
                triggers.append('Out of memory')
            for group,kind in (('timeouts','Storage timeout'),('edac','EDAC error')):
                if any(val>old[group].get(k,math.inf) for k,val in state[group].items()):triggers.append(kind)
        if self.due('health',now,10):
            counts=btrfs_counts(sysroot)
            if any(n>self.health.get(k,math.inf) for k,n in counts.items()):triggers.append('Btrfs error')
            self.health=counts
        if self.due('journal',now,15) and proc==Path('/proc'):
            events,visible=hardware_events()
            self.cache['journal']=visible
            triggers.extend(reason for stamp,reason in events if stamp>self.journal_after)
            self.journal_after=max([self.journal_after]+[stamp for stamp,_ in events])
        out['journal']=self.cache.get('journal',False)
        if self.due('apps',now,req.get('app_period',3)-.12):
            period=now-self.cache.get('at',now)
            rows,cur,groups,partial=app_io(sysroot,{r['dev']:r['name'] for r in io},self.cache.get('dc',{}),
                            period if 0<period<=req.get('app_period',3)+6 else None,proc)
            self.cache.update(dc=cur,at=now,apps=rows,groups=groups,group_limit=partial)
            scan=bool(req.get('blocked') or ((re.search(r'^procs_blocked [1-9]',read(proc/'stat'),re.M)
                      or psi_io>=15 or any(x.get('io_some',0)>=10 for x in groups)) and self.due('waits',now,9.85)))
            waits,limited=blocked_tasks(proc) if scan else ([],False)
            self.cache.update(blocked=waits,limited=limited,scan=scan)
            desktop=desktop_reply() if req.get('desktop') and proc==Path('/proc') else {}
            self.cache['desktop']=desktop
            if any(desktop.get(k+'_timeout') for k in ('kwin','plasma')):triggers.append('Desktop probe timeout')
        top=self.cache.get('apps',[])
        if page=='storage':
            out.update(apps=top,age=now-self.cache['at'],**{k:self.cache[k] for k in
                ('groups','blocked','limited','scan','group_limit','desktop')})
            if self.due('bus',now,15) or tuple(disks)!=self.cache.get('disk_ids'):
                self.cache['disk_ids']=tuple(disks)
                self.cache['bus']={r['name']:topology(sysroot/'class/block'/r['name']) for r in io}
            for r in io:r.update(self.cache['bus'].get(r['name'],{}))
            if self.due('fs',now,req.get('fs_period',30)-.12):self.cache['fs']=filesystems(proc,sysroot)
            out['fs']=self.cache.get('fs',[])
            out['fs_age']=now-self.timings['fs']
        if page=='gpu' or (page=='processes' and req.get('intel_clients')):
            process_due=req.get('process_refresh') or now-self.timings.get('processes',-1000)>=req.get('proc_period',5)-.12
            if (page=='gpu' or process_due) and self.due('gpu',now,req.get('gpu_period',2)-.12):
                span_gpu=now-self.cache.get('last_gpu',now)
                intel_data,clients=intel(sysroot,proc,self.cache.get('intel',{}),
                    span_gpu if 0<span_gpu<=max(req.get('gpu_period',2),req.get('proc_period',5))+6 else None)
                self.cache.update(last_gpu=now,intel=clients,intel_data=intel_data)
            if page=='gpu' or process_due:
                out['intel']=self.cache.get('intel_data',{})
            if 'last_gpu' in self.cache:out['intel_age']=now-self.cache['last_gpu']
        links_now={row['name']:row['state'] for row in net['interfaces']}
        state['links']=links_now
        if old and links_now!=old.get('links'):triggers.append('Network link changed')
        if dt:
            for i,k in enumerate(('down','up')):
                self.net_totals[i]+=sum(row.get(k,0) for row in net['interfaces'])*dt
        net['total_rx'],net['total_tx']=self.net_totals
        detail=page in ('network','processes') and (page=='processes' or req.get('connections'))
        if detail and (self.due(page,now,req.get('proc_period',5)-.12) or req.get('process_refresh')):
            self.timings[page]=now
            last=self.cache.get('last_'+page,now)
            elapsed=now-last
            flows=tcp_counters(run(['/usr/bin/ss','-Htinpe','state','established'],1)) if proc==Path('/proc') else {}
            procs,stats,partial=proc_stats(proc,self.cache.get('pid_'+page,{}),
                    elapsed if 0<elapsed<=req.get('proc_period',5)+6 else None,page=='processes',flows)
            self.cache['last_'+page]=now
            self.cache['pid_'+page]=stats
            out['processes']=procs
            self.cache['top_'+page]=sorted(procs,key=lambda r:-(r.get('cpu',0)+r.get('read',0)+r.get('write',0)+r.get('down',0)+r.get('up',0)))[:8]
            self.cache['limited_'+page]=partial
        if detail:
            out['proc_at']=self.cache.get('last_'+page,now)
            out['partial']=self.cache.get('limited_'+page,False)
            out['age']=now-self.cache.get('last_'+page,now)
        if self.traffic and (self.due("group_net",now,req.get("proc_period",5)-.12) or
                             (page=="network" and req.get("units") and req.get("process_refresh"))):
            self.cache["accounting"]=self.traffic.snapshot(now)
        report=self.cache.get("accounting",{})
        if page=='network':
            if req.get('units') and report:
                net.update(units=report["rows"],unit_limit=report["partial"],accounting=True,
                           accounting_age=max(0,now-report["sample"]))
            elif req.get('units'):
                if self.due('units',now,req.get('proc_period',5)-.12) and proc==Path('/proc'):
                    elapsed=now-self.cache.get('last_units',now)
                    rows,usage,partial=unit_traffic(self.cache.get('usage',{}),
                        elapsed if 0<elapsed<=req.get('proc_period',5)+6 else None)
                    self.cache.update(units=rows,usage=usage,unit_limit=partial,last_units=now)
                net.update(units=self.cache.get('units',[]),unit_limit=self.cache.get('unit_limit',False))
            elif not req.get('connections'):
                links(net['interfaces'],sysroot)
            if req.get('ping') and self.due('ping',now,req.get('ping_period',5)-.12):
                self.cache['ping']=ping_default(proc)
            if req.get('ping'):net['ping']=self.cache.get('ping')
            else:self.cache.pop('ping',None)
        busy=max(io,key=lambda r:r.get('busy',0),default={})
        hottest=max((max(r.get('r_ms') or 0,r.get('w_ms') or 0) for r in io),default=0)
        point=dict(t=now,clock=datetime.datetime.now().strftime('%H:%M:%S'),gap=gap,
                   io=psi.get('io_full_10'),memory=psi.get('memory_full_10'),cpu=psi.get('cpu_some_10'),
                   device=busy.get('name'),busy=busy.get('busy'),latency=hottest if dt else None,
                   charge=bat.get('percent'),gpu=req.get('gpu'),profile=req.get('profile'),
                   download=sum(row.get('down',0) for row in net['interfaces']) if dt else None,
                   upload=sum(row.get('up',0) for row in net['interfaces']) if dt else None,
                   ram=mem.get('MemAvailable'),faults=mem.get('pgmajfault_s'))
        for key in ('fan2','cores_w','igpu_w','platform_w','load','temp','lag','watts','fan','throttle','gpu_pct','vram','gpu_temp','gpu_w','swap','swap_in','swap_out'):
            point[key]=req.get(key)
        if report:
            point['traffic']=[r for r in report["rows"][:8] if r.get("down") or r.get("up")]
            point['traffic_age']=max(0,now-report["sample"])
        # Align the primary swap rate with the Resources clock. Keep faster Desk peaks too.
        for key,direction in (("swap_in","pswpin_s"),("swap_out","pswpout_s")):
            if dt and direction in mem:
                point[key]=mem[direction]*PAGE/MIB
            elif gap:
                point[key]=None
        point.update(interval)
        if 'window' in req:
            for k in ('sensor_n','sensor_span','peak_temp','peak_watts','peak_in','peak_out','throttle'):
                point[k]=window.get(k)
        point.update(day=datetime.date.today().isoformat(),ac=req.get('ac'),base_age=req.get('base_age'),
                     age=now-self.cache['at'],apps=top[:6],groups=[g for g in self.cache['groups']
                       if g['desktop'] or any(g.get(k) for k in ('io_some','memory_some','cpu_some'))][:10],
                     blocked=self.cache['blocked'][:10],**self.cache['desktop'])
        point['drives']=[{k:d[k] for k in ('name','scheduler','queue','depth','r_ms','w_ms','busy','r_rate','w_rate',
                           'r_iops','w_iops','scsi','timeouts') if k in d} for d in io[:16]]
        for key in ('InDatagrams','OutDatagrams','InErrors','ActiveOpens','PassiveOpens','EstabResets','retrans_s'):
            if key in net:point[key]=net[key]
        if detail and 'processes' in out:point['processes']=self.cache['top_'+page]
        if page!='cpu':cpu.pop('cores',None)
        out['triggers']=list(dict.fromkeys(triggers))
        out['point']=point
        self.prev=state
        return out


if __name__=='__main__':
    if sys.argv[1:]==['--extents']:
        # No shell and no persistent filename. Count only a user-selected regular local file.
        import stat
        path=sys.stdin.buffer.read(8192)
        try:
            fd=os.open(path,os.O_RDONLY|os.O_NONBLOCK|os.O_NOFOLLOW)
            try:
                if not stat.S_ISREG(os.fstat(fd).st_mode):raise ValueError()
                mount=re.search(r'^mnt_id:\s+(\d+)',read(Path('/proc/self/fdinfo')/str(fd)),re.M)
                supported=('btrfs','ext4','xfs','f2fs','ext3')
                if not mount or not any(line.startswith(mount[1]+' ') and line.split(' - ')[1].split()[0] in supported
                                        for line in read(Path('/proc/self/mountinfo')).splitlines()):raise ValueError()
                report=subprocess.run(['/usr/bin/filefrag','/proc/self/fd/'+str(fd)],pass_fds=(fd,),
                    env={'LC_ALL':'C'},timeout=4,capture_output=True,check=True)
                count=re.search(rb': (\d+) extents? found',report.stdout)
                if count:print(int(count[1]))
            finally:os.close(fd)
        except (ValueError,OSError,IndexError,subprocess.SubprocessError):pass
    elif sys.argv[1:]==['--gpu-active'] and not nvidia_active():
        print('{"skipped":true}')
    elif sys.argv[1:] in (['--gpu'],['--gpu-active']):
        print(json.dumps(nvidia(run(['/usr/bin/nvidia-smi','-q','-x'],7)),allow_nan=False))
    elif sys.argv[1:]==['--pipe']:
        reader=Reader()
        for line in sys.stdin:
            try:
                request=json.loads(line)
                data=reader.tick(request)
                data['page']=request.get('page','')
                print(json.dumps(data,separators=(',',':'),allow_nan=False),flush=True)
            except (OSError,ValueError,TypeError,IndexError,KeyError,OverflowError):
                print('{"error":"Resource reading incomplete"}',flush=True)
