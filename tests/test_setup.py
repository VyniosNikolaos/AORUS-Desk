# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the setup path in disposable directories, without installing services."""
from contextlib import redirect_stdout
import grp
import io
import os
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
setup = runpy.run_path(str(ROOT / "tools/setup_user.py"))
prepare = runpy.run_path(str(ROOT / "tools/prepare_local.py"))["prepare"]


class SetupTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.group = grp.getgrgid(os.getgid()).gr_name

    def test_device_matrix(self):
        dmi = self.root / "class/dmi/id"
        dmi.mkdir(parents=True)
        for key, value in (("board_vendor","GIGABYTE"), ("bios_version","FF2"),
                           ("bios_date","01/29/2026"), ("ec_firmware_release","3.8")):
            (dmi / key).write_text(value)
        with redirect_stdout(io.StringIO()):
            for model in ("AKG","9KG","9SG","ASG"):
                (dmi / "product_name").write_text("AORUS 16X " + model)
                self.assertEqual(setup["report"](self.root),model=="ASG")
            (dmi / "bios_version").write_text("Other")
            self.assertFalse(setup["report"](self.root))
            (dmi / "bios_version").write_text("FF2")
            (dmi / "ec_firmware_release").write_text("Other")
            self.assertFalse(setup["report"](self.root))

    def test_template_scope(self):
        target = self.root / "Desktop files"
        prepare(target, self.root, self.group)
        self.assertFalse((target / "hdd_reader.py").exists())
        self.assertFalse((target / "aorus-desk-hdd.service").exists())
        self.assertIn("Group="+self.group+"\n",(target / "aorus-desk-ram.service").read_text())
        for labels in (("dup","dup"),("Bad label","OK"),("A","B\n")):
            with self.assertRaises(ValueError):
                prepare(self.root / "invalid",self.root,self.group,labels)
        target=self.root / "with-disks"
        prepare(target,self.root,self.group,("Data1","Data2"))
        reader=runpy.run_path(str(target / "hdd_reader.py"))
        self.assertEqual(reader["ARCHIVES"],{"Data1":"Disk A","Data2":"Disk B"})
        self.assertIn("@ARCHIVE_A@",(target/"aorus-desk-hdd.service").read_text())

    def test_upgrade_legacy_layout_and_failed_copy(self):
        data=self.root/"old data"
        app,entry=setup["destinations"](data)
        app.mkdir(parents=True)
        (app/setup["MARKER"]).write_text("1")
        prior=app/"aorus-desk"
        prior.write_text("original")
        entry.parent.mkdir()
        entry.write_text(f'Exec="{prior}"\n')
        before=entry.read_bytes()
        source=self.root/"migration"
        for name in setup["FILES"]:
            p=source/name
            p.parent.mkdir(parents=True,exist_ok=True)
            p.write_text("updated")
            if name in setup["PROGRAMS"]:p.chmod(0o700)
        desktop=setup["DESKTOP"]
        (source/desktop).write_bytes((ROOT/desktop).read_bytes())
        real=setup["shutil"].copy2
        def fail(src,dst):
            if Path(dst).name=="components.py":raise OSError("copy failed")
            real(src,dst)
        with patch("shutil.copy2",fail):
            with self.assertRaises(OSError):setup["deploy"](source,data)
        self.assertEqual(entry.read_bytes(),before)
        self.assertEqual(prior.read_text(),"original")
        with redirect_stdout(io.StringIO()):
            installed=setup["deploy"](source,data)
        self.assertEqual(setup["current_release"](app,entry),installed)
        self.assertEqual(prior.read_text(),"original")
        self.assertEqual((installed/"components.py").read_text(),"updated")

    def test_user_install_and_update(self):
        source = self.root / "source"
        for name in setup["FILES"]:
            p = source / name
            p.parent.mkdir(parents=True,exist_ok=True)
            p.write_text("example")
            if name in setup["PROGRAMS"]:
                p.chmod(0o700)
        desktop = setup["DESKTOP"]
        (source / desktop).write_bytes((ROOT / desktop).read_bytes())
        data = self.root / "user data"
        runtime, entry = setup["destinations"](data)
        with redirect_stdout(io.StringIO()):
            first=setup["deploy"](source,data)
            saved = runtime / "Fan profiles" / "selection"
            saved.parent.mkdir()
            saved.write_text("preserved")
            setup["deploy"](source,data)
        self.assertEqual(saved.read_text(),"preserved")
        self.assertIn(f'Exec="{first / "aorus-desk"}" --health',entry.read_text())
        previous=entry.read_bytes()
        for name in setup["FILES"]:(source/name).write_text("second")
        with patch("os.replace",side_effect=OSError("interruption before activation")):
            with self.assertRaises(OSError):setup["deploy"](source,data)
        self.assertEqual(entry.read_bytes(),previous)
        self.assertTrue(all((first/n).read_text()=="example" for n in setup["FILES"]))
        with redirect_stdout(io.StringIO()):
            active=setup["deploy"](source,data)
        self.assertNotEqual(first,active)
        self.assertEqual(setup["current_release"](runtime,entry),active)
        self.assertEqual(saved.read_text(),"preserved")
        self.assertTrue(all((active/n).read_text()=="second" for n in setup["FILES"]))
        self.assertTrue(all((first/n).read_text()=="example" for n in setup["FILES"]))
        self.assertFalse((runtime / "Firmware snapshots").exists())
        self.assertFalse((runtime / "aorus-power-defaults").exists())
        entry.write_text("Existing launcher")
        with self.assertRaises(ValueError):
            setup["deploy"](source,data)
        self.assertEqual(entry.read_text(),"Existing launcher")


if __name__ == "__main__":
    unittest.main()
