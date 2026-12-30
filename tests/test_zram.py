# SPDX-License-Identifier: GPL-3.0-only
"""Read-only swap telemetry on a synthetic procfs, sysfs and cgroup hierarchy."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("sampler", Path(__file__).resolve().parents[1]/"telemetry.py")
desk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(desk)


class SwapTests(unittest.TestCase):
    def test_group_pages_without_occupancy_change(self):
        path="fs/cgroup/editor.service/"
        self.put(path+"memory.swap.current",10)
        state={}
        def sample(t,a,b):
            self.put(path+"memory.stat",f"pswpin {a}\npswpout {b}\n")
            return desk.swap_groups(self.sys,self.proc,state,t)["rows"][0]
        self.assertNotIn("in_rate",sample(10,32,8))
        r=sample(12,544,520)
        page=desk.os.sysconf("SC_PAGE_SIZE")/2**20
        self.assertEqual((r["in_rate"],r["out_rate"],r["in_total"]),(256*page,256*page,512*page))
        self.assertEqual(sample(15,544,520)["out_total"],512*page)
        self.assertNotIn("in_rate",sample(16,0,0))
        self.assertNotIn("in_rate",sample(60,300,300))
        self.put(path+"memory.swap.current",0)
        self.assertEqual(sample(61,320,300)["in_rate"],20*page)

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.sys = Path(work.name)
        self.proc = self.sys / "proc"
        self.header = "Filename Type Size Used Priority\n"
        self.put("proc/swaps", self.header)

    def put(self, rel, text):
        p = self.sys / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(str(text)+"\n")

    def test_device_totals_exclude_regular_swap_and_inactive_zram(self):
        self.put("proc/swaps", self.header+"/dev/zram0 partition 200 140 100\n"
                 "/dev/zram1 partition 100 60 100\n/other file 1000 45 -2")
        for i in range(3):
            self.put(f"block/zram{i}/mm_stat", "98304 32768 36864 0 0 0")
            self.put(f"block/zram{i}/comp_algorithm", "lzo [zstd]")
            self.put(f"block/zram{i}/backing_dev", "none")
        z = desk.zram_stats(self.sys, self.proc)
        self.assertTrue(z["other_swap"])
        self.assertEqual(z["devices"],2)
        self.assertEqual(z["algorithms"],["zstd"])
        self.assertEqual(z["used_gib"]*2**20,200)
        self.assertEqual(z["total_gib"]*2**20,300)
        self.assertEqual(z["original_gib"]*2**30,196608)
        self.assertEqual(z["ratio"],3)
        self.assertEqual(z["ram_gib"]*2**30,73728)
        self.assertEqual(z["saved_gib"]*2**30,122880)
        self.put("block/zram1/backing_dev","/dev/other")
        self.assertNotIn("saved_gib",desk.zram_stats(self.sys,self.proc))
        self.put("block/zram0/mm_stat","invalid")
        self.assertNotIn("ram_gib",desk.zram_stats(self.sys,self.proc))

    def test_disabled_zero_and_missing(self):
        self.assertEqual(desk.zram_stats(self.sys,self.proc),{"devices":0,"other_swap":False})
        self.put("proc/swaps",self.header+"/dev/zram0 partition 4096 0 10")
        self.put("block/zram0/mm_stat","0 0 0")
        z=desk.zram_stats(self.sys,self.proc)
        self.assertEqual(z["backing"],"unknown")
        self.assertNotIn("ratio",z)
        self.assertNotIn("saved_gib",z)
        self.put("proc/swaps","invalid")
        self.assertEqual(desk.zram_stats(self.sys,self.proc),{})

    def test_rates_reject_discontinuities(self):
        m=desk.Monitor(self.sys,self.proc)
        def take(n,groups=False):
            self.put("proc/vmstat",f"pswpin {n}\npswpout {n*2}")
            return m.next(include_groups=groups)
        with patch.object(desk.time,"clock_gettime",side_effect=[1,3,4,15,16,17]), \
             patch.object(desk.os,"sysconf",return_value=4096):
            self.put("power/suspend_stats/success",0)
            first=take(100)
            self.assertNotIn("swap_in_mib_s",first)
            self.assertNotIn("swap_groups",first)
            self.put("proc/pressure/memory","some avg10=2.5 avg60=2\nfull avg10=1.5 avg60=1")
            sample=take(612,True)
            self.assertEqual((sample["swap_in_mib_s"],sample["swap_out_mib_s"]),(1.0,2.0))
            self.assertEqual(sample["memory"]["full_avg10_pct"],1.5)
            self.assertIn("swap_groups",sample)
            self.assertNotIn("swap_out_mib_s",take(0))
            self.assertNotIn("swap_in_mib_s",take(512))
            self.put("power/suspend_stats/success",1)
            self.assertNotIn("swap_in_mib_s",take(513))
            self.assertEqual(take(513)["swap_out_mib_s"],0)

    def test_ranking_counts_each_subtree_once(self):
        parent="fs/cgroup/user.slice/user-500.slice/user@500.service/app.slice"
        for name,value in (("app-Editor-42.scope",5000),("app-Editor-45.scope",3000),
                           ("app-Editor-42.scope/ignored.service",2000),("Worker.service",6000)):
            self.put(parent+"/"+name+"/memory.swap.current",value)
        self.put(parent+"/memory.swap.current",14000)
        self.put("fs/cgroup/user.slice/memory.swap.current",14000)
        result=desk.swap_groups(self.sys,self.proc)
        self.assertEqual(result["source"],"cgroup")
        self.assertEqual(result["rows"],[{"name":"Editor","bytes":8000},{"name":"Worker","bytes":6000}])

    def test_process_fallback_is_bounded_and_name_only(self):
        for i in range(12):
            self.put(f"proc/{i}/status",f"Name:\tDemo{i}\nVmSwap:\t{i} kB")
            self.put(f"proc/{i}/cmdline","private-option")
        groups=desk.swap_groups(self.sys,self.proc)
        self.assertEqual(groups["source"],"process")
        self.assertEqual(len(groups["rows"]),10)
        self.assertEqual(groups["rows"][0],{"name":"Demo11","bytes":11*1024})
        self.assertNotIn("private-option",str(groups))


if __name__=="__main__":
    unittest.main()
