# SPDX-License-Identifier: GPL-3.0-only
from pathlib import Path
import tempfile,unittest,runpy,json

SRC=Path(__file__).resolve().parents[1]
api=runpy.run_path(str(SRC/"components.py"))
Sandbox=runpy.run_path(str(SRC/"tests/test_manager.py"))["Sandbox"]


class Devices(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root=Path(tmp.name)
        for k,v in (("board_vendor","GIGABYTE"),("product_name","AORUS 16X ASG"),("bios_version","FF2"),
                    ("bios_date","01/29/2026"),("ec_firmware_release","3.8")):
            self.put("sys/class/dmi/id/"+k,v)

    def put(self,name,value):
        f=self.root/name
        f.parent.mkdir(parents=True,exist_ok=True)
        f.write_text(value)
        return f

    def test_ddr5(self):
        bus="sys/bus/i2c/devices/"
        self.put(bus+"i2c-1/name","SMBus I801 adapter at 0000:00:1f.4")
        self.put("dev/i2c-1","")
        for slot in ("1-0050","1-0052"):self.put(bus+slot+"/name","spd5118")
        self.assertFalse(api["ram_support"](self.root))
        self.put(bus+"1-0052/driver","owned")
        self.assertTrue(api["ram_support"](self.root))
        self.put("sys/class/hwmon/hwmon0/name","spd5118")
        self.put("sys/class/hwmon/hwmon0/temp1_input","40750")
        row=api["inventory"](self.root,501,lambda name:{},100)[3]
        self.assertEqual(row["owner"],"Kernel")
        self.put("run/aorus-desk-ram/sample.json",json.dumps({"1-0050":40,"1-0052":44,"boot_s":99}))
        self.assertTrue(api["inspect_sample"]("ram",501,self.root,100)[0])

    def test_fans(self):
        self.put("proc/sys/kernel/osrelease","6.18.1-1-cachyos")
        self.put("usr/lib/systemd/system/aorus-desk-sensors.service","")
        self.assertTrue(api["fan_support"](self.root))
        self.put("etc/aorus-desk/sensor-cert.der","fixture")
        self.assertFalse(api["fan_support"](self.root))
        self.put("sys/module/aorus_desk_sensors/version","2.1.1")
        hw="sys/devices/platform/aorus_laptop/hwmon/hwmon0/"
        for k,v in (("name","aorus_desk"),("fan1_input","1234"),("fan2_input","0")):self.put(hw+k,v)
        self.assertTrue(api["fan_sample"](self.root,100)[0])
        self.put("sys/class/dmi/id/bios_version","FF3")
        self.assertFalse(api["fan_sample"](self.root,100)[0])
        self.assertTrue(api["fan_support"](self.root))
        s=Sandbox(self.root)
        with self.assertRaises(ValueError):s.process("activate","sensors")
        self.assertFalse(s.calls)

    def disks(self):
        for i,k in enumerate(("a","b")):
            serial="WDC_WD60NDZW-11C8XS0_FAKE"+k
            device=self.put("dev/sd"+k,"fixture")
            link=self.root/"dev/disk/by-id"/("ata-"+serial)
            link.parent.mkdir(parents=True,exist_ok=True)
            link.symlink_to(device)
            path="sys/class/block/sd"+k+"/"
            self.put(path+"dev",f"8:{i*16}")
            self.put(path+"sd"+k+"1/dev",f"8:{i*16+1}")
            self.put(path+"queue/rotational","1")
            self.put(path+"diskseq","3")
            self.put("run/udev/data/b8:"+str(i*16),"E:ID_USB_VENDOR_ID=1058\nE:ID_USB_MODEL_ID=2621\n"
                "E:ID_MODEL=WDC_WD60NDZW-11C8XS0\nE:ID_ATA_FEATURE_SET_SMART_ENABLED=1\nE:ID_SERIAL="+serial)
            self.put("run/udev/data/b8:"+str(i*16+1),"E:ID_FS_LABEL=Fixture"+k.upper())

    def test_drives(self):
        self.disks()
        pair=api["drives"](self.root)
        self.assertEqual(len(pair),2)
        idle={"sda":dict(label="Disk A",state="idle",boot_s=95,poll_s=30,diskseq=3)}
        self.put("run/aorus-desk-hdd/sample.json",json.dumps(idle))
        self.assertIn("Partial",api["inspect_sample"]("hdd",501,self.root,100)[2])
        self.put("sys/class/block/sda/diskseq","4")
        self.assertFalse(api["inspect_sample"]("hdd",501,self.root,100)[0])
        self.put("run/udev/data/b8:17","E:ID_FS_LABEL=two words")
        self.assertFalse(api["drives"](self.root))
        self.put("usr/bin/smartctl","fixture")
        s=Sandbox(self.root)
        s.scan["drives"]=lambda root:pair
        (s.folder/"hdd_reader.py").write_bytes((SRC/"hdd_reader.py").read_bytes())
        s.process("install","hdd")
        pref=s.state.parent/"hdd-interval"
        self.assertEqual(pref.read_bytes(),b"30")
        pref.write_bytes(b"60")
        s.process("repair","hdd")
        self.assertEqual(pref.read_bytes(),b"60")
        pair["FixtureA"]+="x"
        with self.assertRaises(ValueError):s.process("repair","hdd")
        s.process("remove","hdd")
        self.assertEqual(pref.read_bytes(),b"60")


if __name__=="__main__":unittest.main()
