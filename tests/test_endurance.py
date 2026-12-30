# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic tests for the UDisks NVMe association fallback. Run python3 -I -B tests/test_endurance.py."""
import importlib.util
import os
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location("endurance", Path(__file__).parent.parent / "endurance.py")
endurance = importlib.util.module_from_spec(spec)
spec.loader.exec_module(endurance)

SERVICE = "org.freedesktop.UDisks2"
NVME = SERVICE + ".NVMe.Controller"
BLOCK = SERVICE + ".Block"
PART = SERVICE + ".Partition"
DRIVE = SERVICE + ".Drive"


def text_value(value):
    return [ord(c) for c in value] + [0]


def block(device, drive="/", partition=False):
    props = {BLOCK: {"Device": text_value(device), "Drive": drive}}
    if partition:
        props[PART] = {"Type": "test"}
    return props


class Association(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "class/block").mkdir(parents=True)

    def sysfs_disk(self, controller, disk, nqn, partitions=()):
        ctrl = self.root / "devices" / controller / "nvme" / controller
        ctrl.mkdir(parents=True)
        (ctrl / "subsysnqn").write_text(nqn + "\n")
        namespace = ctrl / disk
        namespace.mkdir()
        for device, path in [(disk, namespace)] + [
                (part, namespace / part) for part in partitions]:
            if device != disk:
                path.mkdir()
            link = self.root / "class/block" / device
            link.symlink_to(os.path.relpath(path, link.parent))

    def controller(self, name, nqn):
        return {NVME: {"SubsystemNQN": text_value(nqn)}, DRIVE: {"Model": "Test SSD"}}

    def device_names(self, items, links):
        return {controller: sorted(endurance.device_name(items[p]) for p in paths)
                for controller, paths in links.items()}

    def test_broken_drive_links_use_subsystem_nqn(self):
        self.sysfs_disk("nvme0", "nvme0n1", "nqn.test:one", ["nvme0n1p1", "nvme0n1p2"])
        self.sysfs_disk("nvme1", "nvme1n1", "nqn.test:two", ["nvme1n1p1"])
        self.sysfs_disk("nvme2", "nvme2n1", "nqn.test:other", ["nvme2n1p1"])
        items = {
            "/drives/one": self.controller("one", "nqn.test:one"),
            "/drives/two": self.controller("two", "nqn.test:two"),
            "/blocks/nvme0n1": block("/dev/nvme0n1"),
            "/blocks/nvme0n1p1": block("/dev/nvme0n1p1", partition=True),
            "/blocks/nvme0n1p2": block("/dev/nvme0n1p2", partition=True),
            "/blocks/nvme1n1": block("/dev/nvme1n1"),
            "/blocks/nvme1n1p1": block("/dev/nvme1n1p1", partition=True),
            "/blocks/nvme2n1": block("/dev/nvme2n1"),
            "/blocks/sda": block("/dev/sda", "/drives/usb"),
        }
        links = endurance.associate(items, self.root)
        self.assertEqual(self.device_names(items, links), {
            "/drives/one": ["/dev/nvme0n1", "/dev/nvme0n1p1", "/dev/nvme0n1p2"],
            "/drives/two": ["/dev/nvme1n1", "/dev/nvme1n1p1"],
        })
        self.assertEqual(endurance.namespace_nqn("/dev/nvme0n1p2", self.root), "nqn.test:one")

    def test_working_udisks_links_are_preferred(self):
        self.sysfs_disk("nvme0", "nvme0n1", "nqn.test:one")
        items = {
            "/drives/one": self.controller("one", "nqn.test:one"),
            "/blocks/nvme0n1": block("/dev/nvme0n1", "/drives/one"),
            "/blocks/duplicate": block("/dev/nvme0n1"),
        }
        links = endurance.associate(items, self.root)
        self.assertEqual(self.device_names(items, links),
                         {"/drives/one": ["/dev/nvme0n1"]})

    def test_missing_nqn_or_sysfs_does_not_guess(self):
        items = {
            "/drives/none": {NVME: {"SubsystemNQN": text_value("nqn.test:none")}},
            "/drives/empty": {NVME: {}},
            "/blocks/nvme0n1": block("/dev/nvme0n1"),
        }
        self.assertEqual(endurance.associate(items, self.root), {})

    def test_text_decodes_variants_and_drops_nul(self):
        self.assertEqual(endurance.text(" model \0ignored"), "model")
        self.assertEqual(endurance.text(text_value("nqn.test:one")), "nqn.test:one")
        self.assertEqual(endurance.text(None), "")


if __name__ == "__main__":
    unittest.main()
