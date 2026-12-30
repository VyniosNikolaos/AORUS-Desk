# SPDX-License-Identifier: GPL-3.0-only
"""Shared numeric and freshness rules. No hardware access or service control."""
import math


def numeric(value):
    return type(value) in (float,int) and math.isfinite(value)


def fresh(now,stamp,period):
    return numeric(stamp) and stamp>=0 and -.10<=now-stamp<=period


def limits(d,now):
    age=now-d['boot_s']
    n=d['n']
    counters=[d['current'],d['logged'],n,d['limited'],*d['hits']]
    mask=sum(1<<b for b,_ in LIMITS)
    if (not fresh(now,d['boot_s'],2) or not numeric(d['start']) or not 0<=d['start']<=d['boot_s']
            or type(d['hz'])!=int or d['hz'] not in (2,10)
            or not all(type(v) is int and 0<=v<2**53 for v in counters)
            or not n or not isinstance(d['hits'],list) or len(d['hits'])!=len(LIMITS)
            or max(counters[3:])>n or (d['current']|d['logged'])&~mask):
        raise ValueError("Invalid performance limits")
    return max(0,age),n


def network(sample,now):
    start,stamp=sample['start'],sample['boot_s']
    if (not fresh(now,stamp,3.5) or not numeric(start) or not 0<=start<=stamp
            or not isinstance(sample['groups'],list) or len(sample['groups'])>4096
            or not isinstance(sample['overflow'],list) or len(sample['overflow'])!=2):
        raise ValueError("Invalid network sample")
    totals={}
    for row in sample['groups']:
        if not isinstance(row,list) or len(row)!=3:raise ValueError
        key,rx,tx=row
        if type(key)!=int or not 0<=key<2**64 or key in totals:raise ValueError
        totals[key]=(rx,tx)
    totals[-1]=tuple(sample['overflow'])
    if any(type(n)!=int or not 0<=n<2**64 for pair in totals.values() for n in pair):
        raise ValueError("Invalid byte counts")
    return start,stamp,totals


def hdd(rec,now,seq):
    if not isinstance(rec,dict):raise ValueError
    stamp=rec['boot_s']
    period=rec.get('poll_s',30)
    state=rec['state']
    if (type(rec['diskseq'])!=int or rec['diskseq']<=0 or rec['diskseq']!=seq
            or rec['label'] not in LABELS or type(period)!=int or period not in (10,30,60)
            or state not in ('ok','idle','low_power','unknown','error','unavailable')
            or not numeric(stamp) or stamp<0 or stamp>now+.10):
        raise ValueError
    age=max(0,now-stamp)
    info=dict(label=rec['label'],state=state if age<=period+15 else 'stale',
              age_s=round(age,2),poll_s=period)
    if info['state']=='ok':
        if not numeric(rec.get('c')) or not -20<=rec['c']<=100:raise ValueError
        info['c']=rec['c']
    return info


def energy(data):
    return {key:data[key] for key in ('package_w','ram_w','cores_w','igpu_w','psys_raw_w')
            if numeric(data.get(key)) and 0<=data[key]<500}


def ram(data):
    return {key:data[key] for key in ('1-0050','1-0052')
            if numeric(data.get(key)) and -40<=data[key]<=125}


LABELS=('Disk A', 'Disk B')
LIMITS = ((0,"PROCHOT"),(1,"Thermal"),(4,"Residency"),(5,"Thermal average"),
          (6,"VR thermal alert"),(7,"VR current"),(8,"Electrical / other"),
          (10,"PL1 sustained"),(11,"PL2 / PL3"),(12,"Max turbo"),(13,"Turbo transition"))


class PlatformCheck:
    """Conservative screening, with independent battery comparison when unplugged."""
    def __init__(self):
        self.rows=[]
        self.source=None
        self.last=None
        self.status="Unavailable"
        self.value=None

    def add(self,stamp,raw,package,ac,discharge=None):
        def watts(value):
            return type(value) in (float,int) and 0<value<500
        if raw is None or ac not in (0,1) or not watts(package):
            self.__init__()
            self.status="Unavailable" if raw is None else "Unverified · missing reference"
            return None
        if self.source!=ac or (self.last is not None and not 0<=stamp-self.last<=6):
            self.__init__()
        if self.last==stamp:
            return self.value
        self.source,self.last,self.value=ac,stamp,None
        if not watts(raw) or raw<package:
            self.rows.clear()
            self.status="Unreliable · below CPU package" if watts(raw) else "Unreliable · range"
            return None
        self.rows=(self.rows+[(raw,package,discharge)])[-20:]
        self.status="Checking · "+str(len(self.rows))+" samples"
        if len(self.rows)<8:
            return None
        platform,cpu,battery=zip(*self.rows)
        if max(cpu)-min(cpu)<3:
            self.status="Checking · needs load variation"
        elif max(platform)-min(platform)<1:
            self.status="Unreliable · flat signal"
        else:
            x=sum(cpu)/len(cpu)
            y=sum(platform)/len(platform)
            slope=sum((a-x)*(b-y) for a,b in zip(cpu,platform))/sum((a-x)**2 for a in cpu)
            if slope<0.25:
                self.status="Unreliable · poor load response"
            elif not ac and not all(map(watts,battery)):
                self.status="Checking · need battery flow"
            elif not ac and abs(y-sum(battery)/len(battery))>max(5,y*.25):
                self.status="Unreliable · battery mismatch"
            else:
                self.value=raw
                self.status="Plausible · AC estimate" if ac else "Plausible · battery checked"
        return self.value
