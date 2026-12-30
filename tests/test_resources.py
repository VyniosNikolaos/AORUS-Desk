# SPDX-License-Identifier: GPL-3.0-only
import json
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch

root=Path(__file__).resolve().parents[1]
s=runpy.run_path(str(root/'resources.py'))
m=runpy.run_path(str(root/'telemetry.py'))


class ResourceTests(unittest.TestCase):
    def test_limit_flags_and_sampling(self):
        path=self.root/"limits.json"
        data=dict(n=20,limited=0,start=10,boot_s=20,hz=2,current=0,logged=1024,hits=[0]*11)
        def read():
            path.write_text(json.dumps(data))
            return s["limit_sample"](21,path)
        old=read()
        self.assertEqual((old["rows"][7]["history"],old["rows"][7]["active"]),("Seen","No"))
        self.assertEqual(s["limit_interval"](old,old),{})
        data.update(n=24,current=2048,limited=2)
        data["hits"][8]=2
        self.assertEqual(s["limit_interval"](old,read())["power_limit"],50)
        self.assertEqual(s["limit_sample"](24,path),{})
        data.update(start=19)
        self.assertEqual(s["limit_interval"](old,read()),{})
        data.update(current=65536)
        self.assertEqual(read(),{})

    def test_platform_screening(self):
        check=m["PlatformCheck"]()
        for i in range(20):
            self.assertIsNone(check.add(i,1.29,12+i%8,1))
        self.assertIn("below",check.status)
        for i in range(20,30):
            self.assertIsNone(check.add(i,45,12+i%8,1))
        self.assertIn("flat",check.status)
        for i in range(40,48):
            check.add(i,35+i%8,12+i%8,1)
        self.assertEqual(check.value,42)
        self.assertIsNone(check.add(48,22,10,0,50))
        for i in range(49,60):
            self.assertIsNone(check.add(i,22+i%8,10+i%8,0,50))
        self.assertIn("mismatch",check.status)
        for i in range(70,80):
            check.add(i,28+i%8,10+i%8,0,34)
        self.assertEqual(check.value,35)
        self.assertIsNone(check.add(80,None,10,0))

    def test_meter_templates(self):
        for name,label in (("0","package-0"),("0:0","core"),("0:1","uncore"),("1","psys"),("0:2","unused")):
            self.put("sys/intel-rapl:"+name+"/name",label)
        generate=runpy.run_path(str(root/"install-energy.py"))["service_bytes"]
        output=generate(b"[Service]\n",self.sys).decode()
        self.assertEqual(output.count(":read-only,graceful"),3)
        self.assertIn("psys-1",output)
        self.assertNotIn("unused",output)

    def test_group_network(self):
        g=s["GroupTraffic"](500,self.sys,self.root)
        g.path.parent.mkdir()
        unit=g.root/"app.slice/app-Editor-42.scope"
        unit.mkdir(parents=True)
        a=unit.stat().st_ino
        def put(t,rx,tx,start=10,unknown=0):
            g.path.write_text(json.dumps(dict(start=start,boot_s=t,groups=[[a,rx,tx],[0,unknown,0]],overflow=[0,0])))
            return g.snapshot(t)
        r=put(11,100,100)
        self.assertNotIn("down",r["rows"][0])
        r=put(13,100+2**21,100+2**22,unknown=100)
        self.assertEqual((r["rows"][0]["name"],r["rows"][0]["down"],r["rows"][0]["up"]),("Editor",1,2))
        self.assertEqual(r["rows"][1]["name"],"Unassigned or exited")
        self.assertEqual(g.snapshot(14)["rows"][0]["rx"],2)
        self.assertFalse(g.snapshot(17))
        self.assertNotIn("down",put(20,99,9,start=19)["rows"][0])
        self.assertTrue(put(22,0,1,start=19)["partial"])
        g.path.write_text("invalid")
        self.assertFalse(g.snapshot(23))

    def test_interval_peaks(self):
        r=s["Reader"](self.proc,self.sys)
        with patch("time.clock_gettime",side_effect=[1,3]):
            self.put("proc/vmstat","pswpin 8\npswpout 2")
            r.tick({})
            self.put("proc/vmstat","pswpin 10\npswpout 4")
            out=r.tick({"window":{"peak_in":15,"throttle":4,"thermal_hit":True},"swap_in":59})
        self.assertEqual(out["point"]["swap_in"],s["PAGE"]/s["MIB"])
        self.assertEqual(out["point"]["peak_in"],15)
        self.assertEqual(out["triggers"].count("CPU thermal limit"),1)

    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)
        self.proc=self.root/'proc'
        self.sys=self.root/'sys'
        self.proc.mkdir()
        self.sys.mkdir()

    def put(self,key,data):
        path=self.root/key
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_text(str(data)+'\n')

    def test_nvidia(self):
        xml="""<nvidia_smi_log><gpu><product_name>GPU</product_name><uuid>hidden</uuid>
        <temperature><gpu_temp>48 C</gpu_temp><gpu_hotspot_temp>N/A</gpu_hotspot_temp></temperature>
        <fb_memory_usage><used>512 MiB</used><reserved>300 MiB</reserved></fb_memory_usage>
        <clocks_event_reasons><clocks_event_reason_sw_power_cap>Active</clocks_event_reason_sw_power_cap></clocks_event_reasons>
        <processes><process_info><pid>99999999</pid><used_memory>10 MiB</used_memory><process_name>/hidden</process_name></process_info></processes>
        </gpu></nvidia_smi_log>"""
        gpu=s['nvidia'](xml)
        self.assertNotIn('hidden',json.dumps(gpu))
        self.assertEqual((gpu['temp'],gpu['hotspot'],gpu['used'],gpu['reserved']),(48,None,512,300))
        self.assertEqual(gpu['reasons'],'sw power cap')
        self.assertEqual(gpu['apps'][0]['mib'],10)
        self.assertIn('error',s['nvidia'](''))

    def test_memory(self):
        self.put('proc/swaps','Filename Type Size Used Priority\n/dev/zram0 partition 200 128 100')
        self.put('sys/block/zram0/mm_stat','98304 32768 36864 0 65536 23 0 7 11')
        self.put('sys/block/zram0/backing_dev','none')
        z=m['zram_stats'](self.sys,self.proc)
        self.assertEqual(z['huge'],7)
        self.assertEqual(z['same'],23)
        self.assertEqual(z['saving_pct'],62.5)
        self.assertEqual(z['gap_gib']+z['ram_gib']+z['saved_gib'],z['used_gib'])
        self.assertEqual(z['overhead_gib']*2**30,4096)
        self.put('proc/pressure/memory','some avg10=1.00 avg60=2.00 avg300=3.00 total=40\nfull avg10=0.25 avg60=0.35 avg300=0.45 total=15')
        self.assertEqual(s['pressure'](self.proc)['memory_full_60'],.35)

    def test_disk(self):
        self.put('proc/diskstats','8 0 sda 1 0 2 3 2 0 4 5 0 10 20')
        self.put('sys/class/block/sda/queue/scheduler','none [bfq]')
        read=s['disk_stats']
        first,prev=read(self.proc,self.sys,{},None)
        self.assertNotIn('r_ms',first[0])
        self.put('proc/diskstats','8 0 sda 5 0 42 23 2 0 4 5 2 1010 4020')
        data,current=read(self.proc,self.sys,prev,2)
        r=data[0]
        self.assertEqual((r['r_iops'],r['r_ms'],r['r_size'],r['w_ms'],r['depth'],r['scheduler']),(2,5,5,None,2,'bfq'))
        self.put('sys/class/block/sda/diskseq','31')
        self.assertNotIn('r_ms',read(self.proc,self.sys,current,2)[0][0])

    def test_io_groups(self):
        key='sys/fs/cgroup/app.slice/browser.service/'
        for path in (key,key+'child.scope/'):
            self.put(path+'io.stat','8:0 rbytes=1 wbytes=3 rios=4 wios=6')
        _,a,_,_=s['app_io'](self.sys,{'8:0':'sda'},{},None)
        self.put(key+'io.stat','8:0 rbytes=4097 wbytes=3 rios=6 wios=6')
        rows,_,_,_=s['app_io'](self.sys,{'8:0':'sda'},a,2)
        self.assertEqual(len(rows),1)
        self.assertEqual(rows[0]['ops'],1)

    def test_cpu_and_energy(self):
        self.put('proc/stat','cpu0 30 0 10 60 0 0 0 0\nintr 22\nctxt 20')
        self.put('sys/bus/event_source/devices/cpu_core/cpus','0-2')
        _,a=s['cpu_snapshot'](self.proc,self.sys,{},None,True)
        self.put('proc/stat','cpu0 60 0 30 110 0 0 0 0\nintr 42\nctxt 60')
        data,_=s['cpu_snapshot'](self.proc,self.sys,a,2,True)
        self.assertEqual((data['P_load'],data['ctxt'],data['intr']),(50,20,10))
        self.put('sys/BAT0/type','Battery')
        self.put('sys/BAT0/uevent','POWER_SUPPLY_CHARGE_FULL_DESIGN=6000000\nPOWER_SUPPLY_CHARGE_FULL=3000000\nPOWER_SUPPLY_CHARGE_NOW=2000000\nPOWER_SUPPLY_VOLTAGE_MIN_DESIGN=15000000\nPOWER_SUPPLY_VOLTAGE_NOW=15000000\nPOWER_SUPPLY_CURRENT_NOW=1000000\nPOWER_SUPPLY_STATUS=Discharging')
        d=s['battery'](self.sys,1)
        self.assertEqual((d['full'],d['health'],d['runtime'],d['on_ac_draw']),(45,50,2,True))

    def test_network_and_pid_reuse(self):
        data=s['tcp_counters']('0 0 local remote users:(("APP",pid=50,fd=1)) ino:562\n  bytes_sent:45 bytes_received:27')
        self.assertEqual(data,{50:{'562':[27,45]}})
        def proc(start):
            self.put('proc/50/stat','50 (example ) app) R '+' '.join(['0']*18+[str(start),'0','25']))
        proc(5)
        _,prev,_=s['proc_stats'](self.proc,{},None,True,data)
        proc(7)
        rows,_,_=s['proc_stats'](self.proc,prev,2,True,data)
        self.assertNotIn('cpu',rows[0])
        self.assertEqual(rows[0]['name'],'example ) app')

    def test_health(self):
        self.put('proc/diskstats','8 0 sda 1 0 2 3 2 0 4 5 0 10 20')
        root='sys/class/block/sda/device/'
        path='sys/fs/btrfs/test/devinfo/1/error_stats'
        self.put(root+'ioerr_cnt','0x1')
        self.put(root+'iotmo_cnt','0x0')
        self.put(path,'read_errs 0\nwrite_errs 0')
        r=s['Reader'](self.proc,self.sys)
        r.tick({})
        self.put(root+'ioerr_cnt','0x2')
        out=r.tick({})
        self.assertEqual(out['drives'][0]['scsi'],2)
        self.assertEqual(set(out['triggers'])-{'Monitoring gap'},set())
        self.put(root+'iotmo_cnt','0x1')
        self.put(path,'read_errs 1\nwrite_errs 0')
        triggers=r.tick({})['triggers']
        self.assertIn('Storage timeout',triggers)
        self.assertIn('Btrfs error',triggers)

    def test_pressure_and_waits(self):
        p='sys/fs/cgroup/session.slice/plasma-kwin_wayland.service/'
        self.put(p+'io.pressure','some avg10=17.45 avg60=2.2 total=12\nfull avg10=3.0 avg60=0 total=1')
        self.put('proc/7/task/9/stat','9 (Thread )) D 0 0 0')
        self.put('proc/7/task/9/wchan','io_schedule')
        out=s['Reader'](self.proc,self.sys).tick({'page':'storage','blocked':True})
        self.assertTrue(out['groups'][0]['desktop'])
        self.assertEqual(out['groups'][0]['io_some'],17.45)
        self.assertEqual(out['point']['blocked'][0]['wait'],'io_schedule')
        self.assertTrue(s['blocked_tasks'](self.proc,0)[1])

    def test_cached_process_snapshot(self):
        self.put('proc/7/stat','7 (Worker) S '+' '.join(['0']*18+['7','0','25']))
        self.put('proc/7/io','read_bytes: 4096\nwrite_bytes: 0')
        r=s['Reader'](self.proc,self.sys)
        with patch('time.clock_gettime',side_effect=[50,51,55]):
            a,b,c=[r.tick({'page':'processes','proc_period':5}) for _ in range(3)]
        self.assertEqual(a['processes'][0]['start'],'7')
        self.assertNotIn('processes',b)
        self.assertEqual(b['proc_at'],a['proc_at'])
        self.assertEqual(c['processes'][0]['read'],0)
        self.assertEqual(c['point']['processes'][0]['pid'],7)

    def test_connection_churn(self):
        self.put('proc/7/stat','7 (Worker) S '+' '.join(['0']*18+['7','0','25']))
        _,prev,_=s['proc_stats'](self.proc,{},None,False,{7:{'a':[0,0],'b':[2**25,1]}})
        rows,_,_=s['proc_stats'](self.proc,prev,2,False,{7:{'a':[2**21,0],'c':[500,50]}})
        self.assertEqual((rows[0]['down'],rows[0]['opened'],rows[0]['closed']),(1,1,1))

    def test_already_active_only(self):
        p='sys/bus/pci/devices/card/'
        for k,v in [('class','0x030000'),('vendor','0x10de'),('power/runtime_status','suspended')]:
            self.put(p+k,v)
        self.assertFalse(s['nvidia_active'](self.sys))
        self.put(p+'power/runtime_status','active')
        self.assertTrue(s['nvidia_active'](self.sys))

    def test_traffic_and_lag(self):
        def counters(value):
            self.put('proc/net/snmp',f'Tcp: ActiveOpens EstabResets RetransSegs\nTcp: {value} 3 4\n'
                     f'Udp: InDatagrams OutDatagrams InErrors\nUdp: {value} 5 6')
        counters(100)
        r=s['Reader'](self.proc,self.sys)
        with patch('time.clock_gettime',side_effect=[100,102]):
            r.tick({})
            counters(112)
            sample=r.tick({'lag':15000})
        self.assertEqual(sample['net']['ActiveOpens'],6)
        self.assertEqual(sample['point']['InDatagrams'],6)
        self.assertIn('Desk event loop delay',sample['triggers'])

    def test_energy_domain(self):
        p='sys/class/powercap/intel-rapl:1/'
        self.put(p+'name','psys')
        self.put(p+'energy_uj',8000000)
        self.put(p+'max_energy_range_uj',10000000)
        monitor=m['Monitor'](self.sys,self.proc)
        with patch('time.clock_gettime',side_effect=[10,11,20]):
            self.assertIsNone(monitor.next()['platform_w'])
            self.put(p+'energy_uj',3000000)
            sample=monitor.next()
            self.assertEqual(sample['psys_raw_w'],5)
            self.assertIsNone(sample['platform_w'])
            self.assertIsNone(monitor.next()['platform_w'])

    def test_default_no_active_traffic(self):
        r=s['Reader'](self.proc,self.sys)
        with patch('subprocess.run',side_effect=AssertionError('unexpected command')):
            for page in ('timeline','cpu','memory','storage','battery','network','processes','gpu'):
                row=r.tick({'page':page})
                json.dumps(row,allow_nan=False)
                self.assertNotIn('ping',row['net'])


if __name__=='__main__':unittest.main()
