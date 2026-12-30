# SPDX-License-Identifier: GPL-3.0-only
"""The test manager can touch only a fresh directory. It never invokes systemd."""
from pathlib import Path
import tempfile,unittest,runpy,shutil,json,os
from unittest.mock import patch

SRC=Path(__file__).resolve().parents[1]
m=runpy.run_path(str(SRC/"component_admin.py"))


class Sandbox(m["Manager"]):
    def __init__(self,root):
        self.calls=[]
        self.broken=set()
        self.status={}
        self.uid=501
        self.gid=os.getegid()
        self.root=root
        self.bundle=root/"usr/lib/aorus-desk-management"
        self.state=root/"var/lib/aorus-desk/components"
        self.etc=root/"etc/systemd/system"
        self.lib=root/"usr/lib/aorus-desk"
        self.group="deskuser"
        self.scan=runpy.run_path(str(SRC/"components.py"))
        self.scan["capabilities"]=lambda root,uid:{k:"" for k in m["FILES"]}
        self.folder=self.bundle/"payload"
        for d in (self.folder,self.state,self.etc,self.lib):d.mkdir(parents=True)
        for k,file in m["FILES"].items():
            (self.folder/file).write_bytes(b"synthetic-"+k.encode())
            name=self.scan["unit"](k,"")
            shutil.copyfile(SRC/name,self.folder/name)
        shutil.copyfile(SRC/"install-energy.py",self.bundle/"install-energy.py")
        rapl=root/"sys/class/powercap/intel-rapl:0"
        rapl.mkdir(parents=True)
        (rapl/"name").write_text("package-0")

    def show(self,name):
        present=(self.etc/name).exists()
        if not present:return dict(LoadState="not-found",ActiveState="inactive")
        p=dict(LoadState="loaded",ActiveState="inactive",UnitFileState="disabled",FragmentPath=str(self.etc/name))
        p.update(self.status.get(name,{}))
        return p

    def ctl(self,*args):
        self.calls.append(args)
        if len(args)==1:return
        action,name=args
        state=self.status.setdefault(name,{})
        if action in ("enable","disable"):state["UnitFileState"]="enabled" if action=="enable" else "disabled"
        elif action in ("start","restart","stop"):state["ActiveState"]="inactive" if action=="stop" else "active"
        else:raise AssertionError(action)

    def validate(self,key,name,started):
        if key in self.broken:raise ValueError("Synthetic failure")
        return "sample ok"


class ManagerTests(unittest.TestCase):
    def test_lifecycle(self):
        s=self.s
        s.process("install","limits")
        name="aorus-desk-limits.service"
        self.assertIn("sample ok",s.process("test","limits"))
        s.process("restart","limits")
        s.process("disable","limits")
        (s.lib/"limits-reader").unlink()
        s.process("repair","limits")
        self.assertEqual(s.status[name]["ActiveState"],"inactive")
        s.process("enable","limits")
        self.assertEqual(s.status[name]["UnitFileState"],"enabled")
        s.process("remove","limits")
        self.assertFalse(any(s.lib.iterdir()) or any(s.etc.iterdir()) or any(s.state.iterdir()))

    def test_automatic_update(self):
        s=self.s
        s.scan["VERSION"]="4.2"
        s.process("install","network")
        s.process("install","energy")
        s.process("disable","energy")
        s.scan["VERSION"]="4.3"
        s.broken.add("network")
        (s.folder/"traffic-reader").write_bytes(b"broken")
        upgrade=runpy.run_path(str(SRC/"component_upgrade.py"))["upgrade"]
        managed=dict(m,Manager=lambda uid:s)
        self.assertEqual(upgrade(managed,s.state,"4.3"),1)
        self.assertEqual((s.lib/"traffic-reader").read_bytes(),b"synthetic-network")
        self.assertEqual(s.status["aorus-desk-network@501.service"]["ActiveState"],"active")
        self.assertEqual(s.status["aorus-desk-energy.service"]["ActiveState"],"inactive")
        s.broken.clear()
        (s.folder/"traffic-reader").write_bytes(b"fixed")
        self.assertEqual(upgrade(managed,s.state,"4.3"),0)
        self.assertEqual((s.lib/"traffic-reader").read_bytes(),b"fixed")
        s.calls.clear()
        self.assertEqual(upgrade(managed,s.state,"4.3"),0)
        self.assertFalse(s.calls)

    def test_protect_changed(self):
        s=self.s
        s.process("install","energy")
        (s.lib/"energy_reader.py").write_bytes(b"local")
        s.calls.clear()
        for op in ("enable","repair","remove","disable","test"):
            with self.assertRaises(ValueError):s.process(op,"energy")
        self.assertFalse(s.calls)

    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.s=Sandbox(Path(tmp.name))

    def test_package_revision_and_source(self):
        s=self.s
        key="limits"
        file=s.folder/"limits-reader"
        marker=s.folder/"limits.release"
        version=s.scan["VERSION"]
        marker.write_text(version+"-1")
        s.process("install",key)
        upgrade=runpy.run_path(str(SRC/"component_upgrade.py"))["upgrade"]
        def update():
            s.calls.clear()
            self.assertEqual(upgrade(dict(m,Manager=lambda uid:s),s.state,version),0)
            return bool(s.calls)
        self.assertFalse(update())
        marker.write_text(version+"-2")
        self.assertTrue(update())
        file.write_bytes(b"packaging fix")
        self.assertTrue(update())
        self.assertEqual((s.lib/"limits-reader").read_bytes(),b"packaging fix")
        self.assertFalse(update())
        marker.write_text(version+"-1")
        self.assertFalse(update())

    def test_interrupted_rollback_recover(self):
        s=self.s
        s.broken.add("network")
        def broken_stop(command,*args):
            if command=="stop":raise ValueError("unavailable")
            Sandbox.ctl(s,command,*args)
        with patch.object(s,"ctl",broken_stop):
            result=s.batch("install",["limits","network","ram"])
        self.assertEqual([v["ok"] for v in result.values()],[True,False,True])
        self.assertIn("Recovery pending",result["network"]["message"])
        path=s.state/"aorus-desk-network@501.service.pending"
        self.assertTrue(path.is_file())
        self.assertEqual(path.stat().st_mode&0o777,0o600)
        self.assertEqual(s.scan["inventory"](s.root,501,s.show,10)[2]["owner"],"Pending")
        with self.assertRaises(ValueError):s.process("install","network")
        binary=s.lib/"traffic-reader"
        data=binary.read_bytes()
        binary.write_bytes(b"edited")
        s.calls.clear()
        with self.assertRaises(ValueError):s.process("recover","network")
        self.assertFalse(s.calls)
        self.assertEqual(binary.read_bytes(),b"edited")
        binary.write_bytes(data)
        s.process("recover","network")
        self.assertFalse(path.exists() or binary.exists())
        self.assertTrue((s.lib/"limits-reader").exists())
        s.broken.clear()
        s.process("install","network")

    def test_unavailable_final_state(self):
        s=self.s
        s.process("install","ram")
        name="aorus-desk-ram.service"
        original=(s.state/(name+".json")).read_bytes()
        n=0
        def unavailable(unit):
            nonlocal n
            n+=1
            if 3<=n<=5:return {}
            return Sandbox.show(s,unit)
        with patch.object(s,"show",unavailable),patch("time.sleep"):
            result=s.batch("disable",["ram"])["ram"]
        self.assertFalse(result["ok"])
        self.assertIn("verification unavailable",result["message"])
        self.assertEqual(s.status[name]["ActiveState"],"active")
        self.assertEqual(s.status[name]["UnitFileState"],"enabled")
        self.assertEqual((s.state/(name+".json")).read_bytes(),original)

    def test_recover_after_process_death(self):
        s=self.s
        s.process("install","limits")
        name="aorus-desk-limits.service"
        f=s.lib/"limits-reader"
        old=f.read_bytes()
        (s.folder/"limits-reader").write_bytes(b"revision")
        with patch.object(s,"validate",side_effect=KeyboardInterrupt):
            with self.assertRaises(KeyboardInterrupt):s.process("update","limits")
        self.assertEqual(f.read_bytes(),b"revision")
        s.process("recover","limits")
        self.assertEqual(f.read_bytes(),old)
        self.assertEqual(s.status[name]["ActiveState"],"active")
        self.assertEqual(s.status[name]["UnitFileState"],"enabled")

    def test_startup_after_missing_unit(self):
        s=self.s
        s.process("install","energy")
        name="aorus-desk-energy.service"
        for enabled in (True,False):
            if not enabled:s.process("disable","energy")
            s.status.clear()
            (s.etc/name).unlink()
            s.process("repair","energy")
            self.assertEqual(s.show(name)["UnitFileState"],"enabled" if enabled else "disabled")
            self.assertEqual(s.show(name)["ActiveState"],"active" if enabled else "inactive")
        record=s.state/(name+".json")
        old=json.loads(record.read_text())
        old.pop("startup")
        record.write_text(json.dumps(old))
        s.status.clear()
        (s.etc/name).unlink()
        with self.assertRaisesRegex(ValueError,"Choose startup"):s.process("repair","energy")
        self.assertTrue(s.scan["inventory"](s.root,501,s.show,100)[1]["ask_startup"])
        s.process("repair-on","energy")
        self.assertEqual(s.show(name)["UnitFileState"],"enabled")


    def test_isolation(self):
        for args in (["install","foo"],["install","../limits"],["install","limits","limits"],["exec","energy"]):
            with self.assertRaises(ValueError):m["request"](args)
        with self.assertRaises(ValueError):m["main"]()

    def test_per_component_rollback(self):
        self.s.broken.add("network")
        result=self.s.batch("install",["limits","energy","network"])
        self.assertEqual([x["ok"] for x in result.values()],[True,True,False])
        self.assertTrue((self.s.lib/"limits-reader").exists())
        self.assertFalse((self.s.lib/"traffic-reader").exists())
        self.assertFalse((self.s.etc/"aorus-desk-network@501.service").exists())
        self.assertTrue((self.s.state/"aorus-desk-limits.service.json").exists())

    def test_no_takeover(self):
        path=self.s.lib/"limits-reader"
        path.write_text("external")
        self.assertFalse(self.s.batch("install",["limits"])["limits"]["ok"])
        self.assertEqual(path.read_text(),"external")
        self.assertFalse(self.s.calls)
        (self.s.etc/"aorus-desk-energy.service").symlink_to(self.s.lib/"absent")
        self.assertFalse(self.s.batch("install",["energy"])["energy"]["ok"])
        self.assertFalse(self.s.calls)

    def test_login(self):
        self.s.process("install","network")
        text=(self.s.etc/"aorus-desk-network@501.service").read_text()
        self.assertIn("WantedBy=user@501.service",text)
        self.assertIn("Group=deskuser",text)


if __name__=="__main__":unittest.main()
