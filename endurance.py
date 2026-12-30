#!/usr/bin/python3
# SPDX-License-Identifier: GPL-3.0-only
"""Read just NVMe SMART data via UDisks. No sudo, serials, background task or database."""
import dbus
import json
import sys
import os
from pathlib import Path
import subprocess

SERVICE = 'org.freedesktop.UDisks2'
NVME = SERVICE + '.NVMe.Controller'
BLOCK = SERVICE + '.Block'
PART = SERVICE + '.Partition'
DRIVE = SERVICE + '.Drive'
FS = SERVICE + '.Filesystem'
NO_PROMPT = dbus.Dictionary({'auth.no_user_interaction':dbus.Boolean(True)}, signature='sv')

def text(value):
    if value is None:
        return ''
    if isinstance(value, str):
        return value.split('\0',1)[0].strip()
    try:
        raw=bytes(value)
    except (TypeError,ValueError):
        return str(value).split('\0',1)[0].strip()
    return raw.split(b'\0',1)[0].decode(errors='replace').strip()

def device_name(props):
    return text(props.get(BLOCK,{}).get('Device'))

def namespace_nqn(device,sysfs=Path('/sys')):
    # The controller exposes subsysnqn to sysfs; partitions inherit it from the namespace ancestor.
    try:
        path=(sysfs/'class'/'block'/Path(device).name).resolve(strict=True)
    except OSError:
        return None
    for directory in (path,*path.parents):
        for candidate in (directory/'subsysnqn',directory/'device'/'subsysnqn'):
            try:
                value=candidate.read_text(errors='replace').strip()
            except OSError:
                continue
            if value:
                return value
    return None

def associate(items,sysfs=Path('/sys')):
    controllers=[path for path,fields in items.items() if NVME in fields]
    claimed=set()
    result={}
    for controller in controllers:
        linked=[path for path,props in items.items()
                if BLOCK in props and props[BLOCK].get('Drive')==controller]
        claimed.update(linked)
        if any(device_name(items[path]).startswith('/dev/nvme') and PART not in items[path]
               for path in linked):
            result[controller]=linked
    # Some UDisks/libnvme combinations leave NVMe Block.Drive at '/'. Match those namespaces
    # by their subsystem NQN, which is independent of controller numbering and block Device names.
    for controller in controllers:
        if controller in result:
            continue
        nqn=text(items[controller][NVME].get('SubsystemNQN'))
        if not nqn:
            continue
        matched=[path for path,props in items.items()
                 if path not in claimed and BLOCK in props
                 and device_name(props).startswith('/dev/nvme')
                 and namespace_nqn(device_name(props),sysfs)==nqn]
        if any(PART not in items[path] for path in matched):
            result[controller]=matched
            claimed.update(matched)
    return result

def identify(nodes):
    # Inspect the actual backing drive. Controller numbering can change between boots.
    root = subprocess.run(['/usr/bin/findmnt','-n','-o','SOURCE','--target','/'],
                          capture_output=True,text=True,timeout=4).stdout.split('[')[0].strip()
    if any(n==os.path.realpath(root) for n,_ in nodes):
        return 'Linux'
    for _,props in nodes:
        mounts = props.get(FS,{}).get('MountPoints',[])
        if any(Path(os.fsdecode(bytes(mp).rstrip(b'\0'))).name.casefold()=='windows' for mp in mounts):
            return 'Windows'
    if any(str(props[PART].get('Type','')).lower()=='de94bba4-06d1-4d40-a16a-bfd50179d6ac'
           for _,props in nodes if PART in props) and any(props[BLOCK].get('IdType')=='ntfs' for _,props in nodes):
        return 'Windows'
    return 'NVMe SSD'

def main(refresh=True):
    bus=dbus.SystemBus()
    root=bus.get_object(SERVICE,'/org/freedesktop/UDisks2')
    all_devices=dbus.Interface(root,'org.freedesktop.DBus.ObjectManager').GetManagedObjects(timeout=5)
    links=associate(all_devices)
    result=[]
    for path,fields in all_devices.items():
        if NVME not in fields:
            continue
        nodes=[(device_name(all_devices[p]),all_devices[p]) for p in links.get(path,[])]
        device=next((n for n,p in nodes if PART not in p and n.startswith('/dev/nvme')),None)
        if not device:
            continue
        info={'name':identify(nodes),'device':device,'model':text(fields.get(DRIVE,{}).get('Model')),
              'refreshed':False}
        try:
            obj=bus.get_object(SERVICE,path)
            ctl=dbus.Interface(obj,NVME)
            if refresh:
                try:
                    ctl.SmartUpdate(NO_PROMPT,timeout=5)
                    info['refreshed']=True
                except dbus.DBusException:
                    pass
            props=dbus.Interface(obj,'org.freedesktop.DBus.Properties').GetAll(NVME,timeout=4)
            values=ctl.SmartGetAttributes(NO_PROMPT,timeout=4)
            t=props.get('SmartTemperature',0)
            info.update(updated=props.get('SmartUpdated',0),temperature=round(t-273.15) if t else None,
                        hours=props.get('SmartPowerOnHours'),warnings=list(props.get('SmartCriticalWarning',[])))
            for key in ('avail_spare','spare_thresh','percent_used','total_data_written','total_data_read',
                        'media_errors','unsafe_shutdowns','num_err_log_entries','power_cycles'):
                info[key]=values.get(key)
            if info['percent_used'] is None or not info['updated']:
                info['error']='No endurance estimate available from the drive.'
        except dbus.DBusException as error:
            info['error']='No SMART data available. '+error.get_dbus_name()
        result.append(info)
    return sorted(result,key=lambda d: (d['name']!='Linux',d['name'],d['device']))

if __name__=='__main__':
    print(json.dumps(main('--cached' not in sys.argv)))
