# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import tempfile,unittest,runpy,json

api=runpy.run_path(str(Path(__file__).resolve().parents[1]/"components.py"))


class TestComponents(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)
        self.put("proc/cpuinfo","vendor_id: GenuineIntel\ncpu family: 6\nmodel: 183\n")
        self.put("dev/cpu/0/msr","")
        self.put("sys/class/powercap/intel-rapl:0/name","package-0")
        self.put("sys/class/powercap/intel-rapl:0/energy_uj","100")
        self.put("sys/fs/cgroup/cgroup.controllers","cpu")
        self.put("sys/fs/cgroup/user.slice/user-501.slice/user@501.service/test","")

    def put(self,name,value):
        f=self.root/name
        f.parent.mkdir(parents=True,exist_ok=True)
        f.write_text(value)

    def test_healthy_idle_and_agreement(self):
        for name in ("sda","sdb"):self.put("sys/class/block/"+name+"/diskseq","2")
        a,b=api["quality"]["LABELS"]
        data={"sda":dict(state="ok",label=a,diskseq=2,boot_s=90,poll_s=30,c=45),
              "sdb":dict(state="idle",label=b,diskseq=2,boot_s=99,poll_s=30)}
        def view(now=100):
            self.put("run/aorus-desk-hdd/sample.json",json.dumps(data))
            return api["inventory"](self.root,501,lambda k:{"ActiveState":"active","LoadState":"loaded"},now)[4]
        self.assertEqual(view()["state"],"Active")
        self.assertIn("1 reporting · 1 idle",view()["detail"])
        self.assertEqual(view(135)["state"],"Active")
        self.assertIn("stale",view(135.5)["detail"])
        data["sda"]["state"]="low_power"
        self.assertIn("2 idle",view()["detail"])
        for bad in ("error","unknown","unavailable"):
            data["sdb"]["state"]=bad
            self.assertEqual(view()["state"],"Partial")

    def test_quality_and_bus(self):
        from unittest.mock import patch
        self.put("run/aorus-desk-network-501/sample.json",json.dumps(dict(boot_s=99,start=90,
                groups=[[3,1,1],[3,4,1]],overflow=[0,0])))
        self.assertFalse(api["inspect_sample"]("network",501,self.root,100)[0])
        self.put("run/aorus-desk-limits/sample.json",json.dumps(dict(boot_s=99,start=90,hz=2,
                current=0,logged=0,limited=1,n=3,hits=[4]*11)))
        self.assertFalse(api["inspect_sample"]("limits",501,self.root,100)[0])
        self.put("run/aorus-desk-ram/sample.json",json.dumps({"1-0050":40,"1-0052":41,"boot_s":100.23}))
        clock=[100]
        def show(name):
            if name=="aorus-desk-ram.service":clock[0]=100.24
            return {"ActiveState":"active","LoadState":"loaded"}
        with patch("time.clock_gettime",side_effect=lambda _:clock[0]):
            row=api["inventory"](self.root,501,show)[3]
            self.assertEqual((row["state"],row["age"]),("Active",.01))
        self.assertEqual(api["inventory"](self.root,501,lambda n:{},101)[3]["state"],"Unverified")
        self.put("run/aorus-desk-energy/sample.json",json.dumps(dict(boot_s=99,package_w=20,psys_raw_w=33)))
        self.assertIn("Checking",api["inspect_sample"]("energy",501,self.root,100)[2])


    def test_inventory(self):
        view=lambda state:api["inventory"](self.root,501,lambda k:state,100)
        self.assertEqual([x["state"] for x in view({"LoadState":"not-found","ActiveState":"inactive"})[:3]],["Available"]*3)
        self.put("proc/cpuinfo","vendor_id: AuthenticAMD")
        self.assertEqual(view({"LoadState":"not-found","ActiveState":"inactive"})[0]["state"],"Unsupported")
        self.put("run/aorus-desk-energy/sample.json",json.dumps(dict(boot_s=99,package_w=20,psys_raw_w=1)))
        energy=view({"ActiveState":"active","LoadState":"loaded"})[1]
        self.assertEqual((energy["state"],energy["owner"]),("Partial","External"))
        self.put("run/aorus-desk-energy/sample.json",'{"boot_s": 9}')
        self.assertEqual(view({"ActiveState":"active"})[1]["state"],"Attention")
        self.assertEqual(view({"ActiveState":"failed"})[1]["state"],"Failed")
        self.assertEqual(view({"ActiveState":"inactive","LoadState":"loaded"})[1]["state"],"Disabled")
        self.put("run/aorus-desk-energy/sample.json","[]")
        self.assertFalse(api["inspect_sample"]("energy",501,self.root,100)[0])


if __name__=="__main__":unittest.main()
