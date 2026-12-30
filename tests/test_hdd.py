# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import importlib.util
import json
import subprocess
import unittest
import tempfile
from unittest.mock import patch

root = Path(__file__).parent.parent
spec=importlib.util.spec_from_file_location("reader",root/"hdd_reader.py")
h=importlib.util.module_from_spec(spec)
spec.loader.exec_module(h)

class ArchiveTests(unittest.TestCase):
    def test_persistent_guarded_poll_interval(self):
        with tempfile.TemporaryDirectory() as tmp:
            config=Path(tmp)/"interval"
            self.assertEqual(h.poll_seconds(config),30)
            for value in (b"0",b"1",b"999",b"10x",b"60\n",b""):
                config.write_bytes(value)
                self.assertEqual(h.poll_seconds(config),30)
            for sec in (10,30,60):
                config.write_bytes(str(sec).encode())
                self.assertEqual(h.poll_seconds(config),sec)
                dev={"Disk A":("sdb",3,"disk1")}
                last={"sdb":dict(diskseq=3,boot_s=100,state="ok",c=34,label="Disk A",poll_s=30)}
                t=100+sec
                with patch.object(h,"inventory",return_value=dev),patch.object(h,"now",side_effect=[t-3,t-1,t-1,t-2,t,t,t]), \
                        patch.object(h.time,"sleep"),patch.object(h,"activity",return_value=(0,0,1)), \
                        patch.object(h,"query",return_value={"state":"ok","c":35}) as probe:
                    old=h.measure({"disk1"},last,dev,config)
                    self.assertEqual((old["sdb"]["boot_s"],old["sdb"]["poll_s"]),(100,sec))
                    probe.assert_not_called()
                    self.assertEqual(h.measure({"disk1"},old,dev,config)["sdb"]["c"],35)
                    probe.assert_called_once()
    def test_allowed_query(self):
        raw=json.dumps({"device":{"protocol":"ATA"},"smartctl":{"exit_status":0},"temperature":{"current":41}})
        self.assertEqual(h.decode(0,raw),{"c":41,"state":"ok"})
        for code in (-1,1,2,3,4,5):
            self.assertNotIn("c",h.decode(code,raw))
        for data in ("{}", "", raw.replace("41","false"),raw.replace("41","190"),raw.replace("ATA","SCSI")):
            self.assertNotIn("c",h.decode(0,data))
        with patch.object(h,"activity",return_value=(0,1,2)),patch.object(Path,"resolve",return_value=Path("/dev/sdb")), \
                patch.object(h.subprocess,"run",return_value=subprocess.CompletedProcess([],0,raw)) as run:
            self.assertEqual(h.query(("sdb",12,"/dev/disk/by-id/fake"))["c"],41)
            self.assertEqual(run.call_args.args[0],["/usr/bin/smartctl","-d","sat","-n","idle,3,5","-A","-j","/dev/disk/by-id/fake"])
            run.side_effect=subprocess.TimeoutExpired("smartctl",6)
            self.assertEqual(h.query(("sdb",12,"/dev/disk/by-id/fake"))["state"],"error")

    def test_idle_active_and_allow_list(self):
        devs={"Disk A":("sdb",3,"disk1"),"Disk B":("sda",5,"disk2")}
        with patch.object(h,"inventory",return_value=devs),patch.object(h,"now",side_effect=[11,12,12,12]), \
                patch.object(h.time,"sleep"),patch.object(h,"activity",side_effect=[(1,2,0),(2,2,0),(4,2,0),(2,2,0)]), \
                patch.object(h,"query",return_value={"state":"ok","c":35}) as probe:
            pair=h.measure({"disk1","disk2"})
            probe.assert_called_once_with(devs["Disk A"])
            self.assertEqual((pair["sda"]["state"],pair["sdb"]["c"]),("idle",35))
            self.assertNotIn("disk1",str(pair))
        with patch.object(h,"inventory",return_value=devs),patch.object(h,"now",side_effect=[11,12,12]), \
                patch.object(h.time,"sleep"),patch.object(h,"activity",return_value=None),patch.object(h,"query") as probe:
            self.assertEqual(list(h.measure({"disk2"})),["sda"])
            probe.assert_not_called()

    def test_thirty_seconds_and_hotplug(self):
        dev={"Disk A":("sdb",3,"disk1")}
        old={"sdb":dict(diskseq=3,boot_s=100,state="ok",c=34,label="Disk A",poll_s=30)}
        with patch.object(h,"poll_seconds",return_value=30),patch.object(h,"inventory",return_value=dev),patch.object(h,"now",side_effect=[125,127,127,128,130,130,130]), \
                patch.object(h.time,"sleep"),patch.object(h,"activity",return_value=(0,0,1)), \
                patch.object(h,"query",return_value={"state":"ok","c":35}) as probe:
            self.assertEqual(h.measure({"disk1"},old,dev),old)
            probe.assert_not_called()
            self.assertEqual(h.measure({"disk1"},old,dev)["sdb"]["c"],35)
            probe.assert_called_once()
            with self.assertRaises(SystemExit):
                h.measure({"disk1"},old,{})

    def test_reconnect_and_sleep(self):
        dev={"Disk A":("sdb",3,"disk1")}
        for times,inv in (([11,22],[dev]), ([11,12],[dev,dev,{}])):
            with patch.object(h,"inventory",side_effect=inv),patch.object(h,"now",side_effect=times), \
                    patch.object(h.time,"sleep"),patch.object(h,"activity",return_value=(0,0,1)), \
                    patch.object(h,"query",return_value={"state":"ok","c":38}):
                self.assertEqual(h.measure({"disk1"}),{})

if __name__=="__main__":
    unittest.main(verbosity=2)
