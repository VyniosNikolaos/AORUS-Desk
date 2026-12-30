# SPDX-License-Identifier: GPL-3.0-only
"""Synthetic tests for the passive sampler. Run python3 -I -B tests/test_telemetry.py."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location("observe", Path(__file__).parent.parent / "telemetry.py")
observe = importlib.util.module_from_spec(spec)
spec.loader.exec_module(observe)
energy_spec = importlib.util.spec_from_file_location("energy", Path(__file__).parent.parent / "energy_reader.py")
energy = importlib.util.module_from_spec(energy_spec)
energy_spec.loader.exec_module(energy)


class Sampler(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def put(self, rel, value):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(str(value) + "\n")

    def get(self):
        return observe.sample(self.root, self.root / "proc")

    def test_other_board_passive_sensors(self):
        self.ff2()
        self.put("class/dmi/id/product_name","AORUS 16X 9KG")
        self.put("class/power_supply/AC/type","Mains")
        self.put("class/power_supply/AC/online",1)
        self.put("class/power_supply/BAT0/type","Battery")
        self.put("class/power_supply/BAT0/uevent","POWER_SUPPLY_CAPACITY=79")
        base="bus/pci/devices/0000:04:00.0/"
        for field,value in (("vendor","0x10de"),("class","0x030200"),("power/runtime_status","suspended")):
            self.put(base+field,value)
        with patch.object(observe,"controller",side_effect=AssertionError("unexpected firmware request")):
            data=self.get()
        self.assertEqual(data["gpu_runtime_after"],"suspended")
        self.assertEqual(data["ac_online"],1)
        self.assertEqual(data["battery"]["percent"],79)
        self.assertIsNone(data["fan_mode"])
        self.assertFalse(data["snapshot_supported"])
        self.assertEqual(data["thermal"]["rpm"],{})

    def test_absence_does_not_invent_zero(self):
        data = self.get()
        self.assertIsNone(data["thermal"]["package_c"])
        self.assertEqual(data["thermal"]["rpm"], {})
        self.assertIsNone(data["package_throttle"]["count"])
        self.assertIsNone(data["gpu_runtime_after"])
        self.assertFalse(data["fan_mode_node_present"])
        self.assertEqual(data["memory"], {})

    def test_usage_accounts_for_cache_and_unavailable_data(self):
        self.put("proc/meminfo", "MemTotal: 4194304 kB\nMemFree: 1 kB\nMemAvailable: 3145728 kB\n"
                 "SwapTotal: 1048576 kB\nSwapFree: 524288 kB")
        self.put("proc/pressure/memory", "some avg10=1.25 avg60=2.00\nfull avg10=0.01 avg60=1.00")
        data = self.get()["memory"]
        self.assertEqual((data["ram_used_gib"],data["ram_total_gib"],data["swap_used_gib"]),(1,4,0.5))
        self.assertEqual((data["some_avg10_pct"],data["full_avg10_pct"]),(1.25,0.01))
        self.put("proc/meminfo", "MemTotal: 1 kB\nMemAvailable: 2 kB")
        self.assertNotIn("ram_used_gib", self.get()["memory"])

    def test_same_memory_snapshot_and_complete_firmware_inventory(self):
        slots = ("E:MEMORY_ARRAY_NUM_DEVICES=4\nE:MEMORY_DEVICE_0_SIZE=34359738368\n"
                 "E:MEMORY_DEVICE_1_PRESENT=0\nE:MEMORY_DEVICE_2_SIZE=34359738368\n")
        self.assertIsNone(observe.installed_ram_gib(slots))
        self.assertIsNone(observe.installed_ram_gib(slots+"E:MEMORY_DEVICE_3_SIZE=unknown"))
        self.put("dmi", slots+"E:MEMORY_DEVICE_3_PRESENT=0")
        self.put("proc/meminfo", "MemTotal: 66060288 kB\nMemAvailable: 43811072 kB")
        with patch.object(observe, "read", wraps=observe.read) as calls:
            data = observe.memory(self.root/"proc", self.root/"dmi")
            self.assertEqual(sum(call.args[0].name=="meminfo" for call in calls.call_args_list), 1)
        self.assertEqual(data["ram_installed_gib"], 64)
        self.assertEqual(data["ram_used_gib"]+data["ram_available_gib"], data["ram_total_gib"])
        self.assertEqual(data["ram_reserved_gib"]+data["ram_total_gib"], 64)
        self.put("proc/meminfo", "MemTotal: 110000000 kB\nMemAvailable: 43811072 kB")
        data = observe.memory(self.root/"proc", self.root/"dmi")
        self.assertNotIn("ram_installed_gib", data)
        self.assertNotIn("ram_reserved_gib", data)
        self.assertIn("ram_available_gib", data)

    def test_one_battery_report_and_io_pressure(self):
        bat = "class/power_supply/BAT1/"
        self.put(bat+"capacity", 50)
        self.put(bat+"charge_full_design", 1000000)
        self.put(bat+"uevent", "POWER_SUPPLY_CAPACITY=60\nPOWER_SUPPLY_STATUS=Discharging\n"
                 "POWER_SUPPLY_CURRENT_NOW=-2000000\nPOWER_SUPPLY_VOLTAGE_NOW=15200000\n"
                 "POWER_SUPPLY_CHARGE_NOW=2047000\nPOWER_SUPPLY_CHARGE_FULL=3411000")
        self.put("proc/pressure/io", "some avg10=6.01 avg60=2.00\nfull avg10=1.99 avg60=1.00")
        s = self.get()
        b = s["battery"]
        self.assertEqual((b["now_uah"], b["full_uah"], b["percent"]), (2047000,3411000,60))
        self.assertEqual((b["current_a"], b["voltage_v"], b["flow_w"]), (-2,15.2,30.4))
        self.assertIsNone(b["design_uah"])
        self.assertEqual((s["io_some_avg10_pct"],s["io_full_avg10_pct"]), (6.01,1.99))

    def test_archive_temperature_age_state_and_replug(self):
        import json
        path=self.root/"sample.json"
        block=self.root/"block"
        self.put("block/sda/diskseq",12)
        self.put("block/sdb/diskseq",13)
        a=dict(state="ok",label="Disk A",c=46,diskseq=13,boot_s=80)
        b=dict(state="idle",label="Disk B",c=30,diskseq=12,boot_s=81)
        self.put("sample.json",json.dumps(dict(sda=b,sdb=a)))
        def sample(t):
            return observe.archive_readings(t,["sda","sdb"],path,block)
        self.assertEqual(sample(100),{"sda":dict(label="Disk B",state="idle",age_s=19,poll_s=30),
                                      "sdb":dict(label="Disk A",state="ok",age_s=20,c=46,poll_s=30)})
        self.assertEqual(sample(79),{})
        self.assertEqual(sample(126)["sdb"]["state"],"stale")
        self.assertNotIn("c",sample(126)["sdb"])
        self.assertNotIn("sdb",observe.archive_readings(100,["sda"],path,block))
        for period in (10,30,60):
            self.put("sample.json",json.dumps(dict(sdb=dict(a,poll_s=period))))
            self.assertEqual(sample(80+period)["sdb"]["c"],46)
            self.assertEqual(sample(96+period)["sdb"]["state"],"stale")
        self.put("block/sdb/diskseq",14)
        self.assertNotIn("sdb",sample(100))
        for bad in ("{}", "?", "null", json.dumps(dict(sda=dict(b,state="ok",c=True)))):
            self.put("sample.json",bad)
            self.assertEqual(sample(100),{})

    def test_desk_intervals_and_gaps(self):
        monitor=observe.Monitor(self.root,self.root/"proc")
        with patch.object(observe.time,"clock_gettime",side_effect=[100,100.2,100.7,101.7,103.7,108.7,115]):
            monitor.next()
            for step in (0.2,0.5,1,2,5):
                row=monitor.next()
                self.assertEqual(row["interval_s"],step)
                self.assertFalse(row["gap"])
            self.assertTrue(monitor.next()["gap"])

    def test_reader_wrap_and_gap(self):
        self.assertEqual(energy.watts(90_000_000,10_000_000,100_000_000,2),10)
        self.assertIsNone(energy.watts(10,20,100,6))
        self.assertIsNone(energy.watts(111,20,100,2))
        self.assertIsNone(energy.watts(0,2000000000,4000000000,2))

    def test_meters_valid_fresh_fields_only(self):
        path=self.root/"sample.json"
        self.assertEqual(observe.meter_sample(99,path),{})
        self.put("sample.json",'{"boot_s":99,"package_w":25.75,"ram_w":1.5,"other":3}')
        ages = {}
        self.assertEqual(observe.meter_sample(100,path,ages),dict(package_w=25.75,ram_w=1.5))
        self.assertEqual(ages,{"energy":1})
        for t in (95,103):
            self.assertEqual(observe.meter_sample(t,path),{})
        for text in ('[]','{','{"boot_s":99,"package_w":true,"ram_w":-2}',
                     '{"boot_s":99,"package_w":NaN,"ram_w":999}', "x"*520):
            self.put("sample.json",text)
            self.assertEqual(observe.meter_sample(100,path),{})
        th={"other_c":{"spd5118/1-0050":40,"nvme/nvme0":59}}
        self.put("sample.json",'{"boot_s":99,"1-0050":42,"1-0052":44.25,"1-0053":88}')
        observe.memory_temperatures(th,100.25,path,ages)
        self.assertEqual(ages["ram_temperature"],1.25)
        self.assertEqual(th["spd5118_max_c"],44.25)
        self.assertEqual(th["other_c"]["spd5118/1-0050"],40)
        self.assertNotIn("spd5118/1-0053",th["other_c"])
        th={"other_c":{}}
        ages = {}
        observe.memory_temperatures(th,112,path,ages)
        self.assertEqual(ages,{})
        self.assertIsNone(th["spd5118_max_c"])

    def test_preserve_rpm_zero_and_invalid_and_ignore_other_controllers(self):
        self.ff2()
        h = "class/hwmon/hwmon39/"
        self.put(h + "name", "aorus_laptop")
        self.put(h + "fan1_input", "0")
        self.put(h + "fan2_input", "3000")
        self.put(h + "fan3_input", "bad")
        self.put("class/hwmon/hwmon1/name", "other")
        self.put("class/hwmon/hwmon1/fan1_input", 900)
        self.assertEqual(self.get()["thermal"]["rpm"],
                         {"fan1": 0, "fan2": 3000, "fan3": None})

    def test_labels_and_limits(self):
        h = "class/hwmon/hwmon15/"
        self.put(h + "name", "coretemp")
        self.put(h + "temp3_label", "Package id 0")
        self.put(h + "temp3_input", 75000)
        self.put(h + "temp2_label", "Core 4")
        self.put(h + "temp2_input", 81000)
        p = "class/powercap/intel-rapl-mmio:0/"
        self.put(p + "name", "package-0")
        self.put(p + "constraint_8_name", "short_term")
        self.put(p + "constraint_8_power_limit_uw", 157000000)
        data = self.get()
        self.assertEqual(data["thermal"]["package_c"], 75)
        self.assertEqual(data["thermal"]["hottest_core"]["c"], 81)
        self.assertEqual(data["package_limits_w"]["intel-rapl-mmio:0"]["short_term"], 157)

    def test_policies_and_throttle_not_summed(self):
        for i in [0, 3, 8, 10]:
            self.put(f"devices/system/cpu/cpufreq/policy{i}/scaling_max_freq",
                     2300000 if i >= 8 else 5600000)
            self.put(f"devices/system/cpu/cpu{i}/thermal_throttle/package_throttle_count", 3)
        data = self.get()
        self.assertEqual(data["policies"][1]["policies"], [8, 10])
        self.assertEqual(data["policies"][1]["max_mhz"], 2300)
        self.assertEqual(data["package_throttle"]["count"], 3)

    def test_suffix_wmi_and_sleeping_gpu(self):
        self.put("bus/wmi/devices/ABBC0F6F-8EA1-11D1-00A0-C90629100000-1/id", "BC")
        self.put("bus/pci/devices/0000:01:00.0/vendor", "0x10de")
        self.put("bus/pci/devices/0000:01:00.0/class", "0x030000")
        self.put("bus/pci/devices/0000:01:00.0/power/runtime_status", "suspended")
        self.put("proc/pressure/io", "some avg10=9.81 avg60=2.00 avg300=0.25 total=1234")
        data = self.get()
        self.assertEqual(data["wmi_guids"], {"WMBC": True, "WMBD": False})
        self.assertEqual(data["gpu_runtime_after"], "suspended")
        self.assertEqual(data["io_some_avg10_pct"], 9.81)



    def test_driver_presence_is_distinct_from_readability(self):
        self.ff2()
        (self.root/observe.DRIVER/"version").unlink()
        for k, v in (("fan_mode", 0), ("charge_mode", 1), ("charge_limit", 60)):
            self.put("devices/platform/aorus_laptop/" + k, v)
        self.put("class/hwmon/hwmon22/name", "aorus_laptop")
        self.put("class/hwmon/hwmon22/pwm1", 0)
        data = self.get()
        self.assertEqual(data["fan_mode"], "Normal")
        self.assertTrue(data["fan_mode_node_present"])
        self.assertEqual(data["thermal"]["pwm_raw"], {"pwm1": 0})
        self.assertEqual(data["charge_limit"], 60)

    def test_clock_above_base(self):
        for index, value in [(0, 3200000), (1, 1500000)]:
            p = f"devices/system/cpu/cpufreq/policy{index}/"
            self.put(p+"scaling_cur_freq", value)
            self.put(p+"base_frequency", 2200000)
        self.assertEqual(self.get()["frequency"]["above_base"], 1)
        self.assertEqual(self.get()["frequency"]["peak_mhz"], 3200)

    def test_counter_deltas_suspend_and_rapl_wrap(self):
        boot = "power/suspend_stats/success"
        p = "devices/system/cpu/cpu0/thermal_throttle/package_throttle_"
        def setdata(count, elapsed, suspended, reading, sectors, busy, user):
            self.put(p+"count", count)
            self.put(p+"total_time_ms", elapsed)
            self.put(boot, suspended)
            self.put("class/powercap/intel-rapl:0/energy_uj", reading)
            self.put("proc/stat", f"cpu {user} 0 0 {user*2} {user} 0 0 0")
            self.put("proc/diskstats", f"8 0 sda 0 0 {sectors} 0 0 0 0 0 0 {busy} 0")
        self.put("class/powercap/intel-rapl:0/name", "package-0")
        self.put("class/powercap/intel-rapl:0/max_energy_range_uj", 100000000)
        monitor = observe.Monitor(self.root, self.root / "proc")
        with patch.object(observe.time, "clock_gettime", side_effect=[1000, 1002, 1004, 1019]):
            setdata(8, 63, 0, 90000000, 0, 0, 20)
            self.assertIsNone(monitor.next()["new_events"])
            setdata(10, 78, 0, 10000000, 4096, 1800, 120)
            data = monitor.next()
            self.assertEqual(data["new_events"], 2)
            self.assertEqual(data["interval_s"], 2)
            self.assertEqual(data["throttle_ms"], 15)
            self.assertEqual(data["package_w"], 10)
            self.assertEqual(data["load_pct"], 25)
            self.assertEqual(data["disks"]["sda"]["read_mib_s"], 1)
            self.assertEqual(data["disks"]["sda"]["busy_pct"], 90)
            setdata(0, 0, 1, 50000000, 5900, 2000, 180)
            data = monitor.next()
            self.assertEqual(data["new_suspends"], 1)
            self.assertIsNone(data["interval_s"])
            self.assertEqual(data["disks"], {})
            self.assertEqual(data["disk_names"], ["sda"])
            self.assertIsNone(data["package_w"])
            self.assertTrue(data["gap"])
            self.assertIsNone(data["new_events"])
            self.assertTrue(monitor.next()["gap"])

    def test_counter_reset(self):
        self.assertIsNone(observe.deltas([100], [3]))
        self.assertIsNone(observe.deltas([0], [None]))
        self.assertEqual(observe.deltas([15], [15]), [0])

    def ff2(self):
        for key, value in {"board_vendor": "GIGABYTE", "bios_version": "FF2",
                           "product_name": "AORUS 16X ASG", "bios_date": "01/29/2026"}.items():
            self.put("class/dmi/id/" + key, value)
        self.put("proc/sys/kernel/osrelease", "test-kernel")
        self.put(observe.DRIVER + "/version", "2.1.1")
        self.put(observe.DRIVER + "/srcversion", "test")
        self.put("class/dmi/id/ec_firmware_release", "3.8")
        self.put(observe.PLATFORM + "/controller_state", "FF2v2 4 4 0 4 60")
        self.put("class/hwmon/hwmon39/name", "aorus_desk")
        self.put("class/hwmon/hwmon39/fan1_input", "2310")
        self.put("class/hwmon/hwmon39/fan2_input", "0")
        self.words = [5*i + (57 + i*11)*256 for i in range(15)]
        self.node = observe.PLATFORM + "/firmware_snapshot"
        self.put(self.node, "FF2v2 "+" ".join(map(str, [5,4,0,4,60]+self.words)))

    def test_ff2_forbidden_channel_never_opened(self):
        self.ff2()
        h = "class/hwmon/hwmon39/"
        self.put(h+"pwm1", 98)
        self.put(h+"pwm2", 0)
        read = observe.read
        def checked(p):
            self.assertNotEqual(p.name, "pwm2")
            return read(p)
        with patch.object(observe, "read", side_effect=checked):
            self.assertEqual(self.get()["thermal"]["pwm_raw"], {"pwm1":98})
            self.capture(" ".join(map(str, [6,4,0,4,60]+self.words)))
        for flags in range(64):
            self.assertNotEqual(observe.mode_label(flags), 4)
        self.put(observe.PLATFORM+"/controller_state","4 4 0 4 60")
        self.assertIsNone(self.get()["fan_mode"])

    def test_ff2_monitor_uses_only_status_and_rechecks_after_gap(self):
        self.ff2()
        m = observe.Monitor(self.root, self.root / "proc")
        with patch.object(observe.time, "clock_gettime", side_effect=[10, 12, 31, 33, 35]), \
                patch.object(observe, "controller", wraps=observe.controller) as call:
            data = m.next()
            self.assertEqual(data["thermal"]["rpm"], {"fan1":2310, "fan2":0})
            self.assertTrue(data["snapshot_supported"])
            self.assertEqual(data["fan1_raw"], 0)
            self.assertEqual(data["fan_mode"], "Custom family")
            self.put(observe.PLATFORM + "/controller_state", "FF2v2 5 2 0 4 60")
            data = m.next()
            self.assertEqual(data["fan_mode"], "Custom family")
            self.assertEqual(data["controller_age_s"], 2)
            self.assertEqual(m.next()["fan_mode"], "Gaming")
            self.assertEqual(call.call_count, 2)
            self.assertTrue(all(c.args == (self.root,) for c in call.call_args_list))
            (self.root / observe.DRIVER / "version").unlink()
            self.assertIsNone(m.next()["fan_mode"])
            self.put(observe.DRIVER + "/version", "2.1.1")
            self.put(observe.PLATFORM + "/controller_state", "bad")
            self.assertIsNone(m.next()["controller_age_s"])

    def capture(self, replace):
        def advance(_):
            self.put(self.node,"FF2v2 "+replace)
            self.put(observe.PLATFORM + "/controller_state", "FF2v2 8 4 0 4 60")
        with patch.object(observe.time, "sleep", side_effect=advance):
            return observe.firmware_snapshot(self.root, self.root / "proc")

    def test_snapshot_rejects_status_drift_and_suspend(self):
        for node, value in ((observe.PLATFORM + "/controller_state", "FF2v2 8 2 0 4 60"),
                            ("power/suspend_stats/success", "1"), ("proc/sys/kernel/random/boot_id", "new")):
            self.ff2()
            def advance(_):
                self.put(self.node, "FF2v2 "+" ".join(map(str, [6,4,0,4,60]+self.words)))
                self.put(observe.PLATFORM+"/controller_state","FF2v2 8 4 0 4 60")
                self.put(node, value)
            with patch.object(observe.time, "sleep", side_effect=advance), self.assertRaises(ValueError):
                observe.firmware_snapshot(self.root, self.root / "proc")

    def test_ff2_snapshot_and_raw_word_round_trip(self):
        self.ff2()
        result = self.capture(" ".join(map(str, [7,4,0,4,60]+self.words)))
        p = result["payload"]
        self.assertEqual(observe.freeze(p), result)
        self.assertEqual(p["observations"], [5,7])
        self.assertEqual(p["evidence"]["status_observations"], [4,8])
        self.assertTrue(p["evidence"]["status_bracket_matches"])
        self.assertTrue(p["curve_valid"])
        self.assertEqual(p["controller"]["fan1_raw"], 0)
        self.assertEqual([x["temperature_c"] + x["duty_raw"]*256 for x in p["controller"]["points"]], self.words)
        self.assertEqual(p["context"]["rpm"]["fan2"], 0)
        self.assertEqual(p["controller"]["charge_mode"], 1)

    def test_reject_incomplete_inconsistent_or_repeated_reads(self):
        self.ff2()
        for seq in ([5,4,0,4,60]+self.words, [6,4,1,4,60]+self.words, [6,4,0,4,80]+self.words,
                    [6,4,0,4,60]+self.words[:-1], [6,4,0,4,60]+self.words[:-1]+[7000],
                    [6,4,0,4,60]+self.words+["extra"], [6,4,0,4,60]+self.words[:-1]+[-1]):
            self.ff2()
            with self.assertRaises(ValueError):
                self.capture(" ".join(map(str, seq)))
        self.put("class/dmi/id/bios_version","unverified")
        with patch.object(observe, "controller") as call, self.assertRaises(ValueError):
            observe.firmware_snapshot(self.root, self.root / "proc")
        call.assert_not_called()

    def test_snapshot_marks_unordered_or_unsupported_words_invalid(self):
        self.ff2()
        for word in (0, 230 << 8, 1 << 16, (217 << 8) | 101):
            words = self.words[:-1]+[word]
            self.ff2()
            self.put(self.node, "FF2v2 "+" ".join(map(str, [5,4,0,4,60]+words)))
            p = self.capture(" ".join(map(str, [6,4,0,4,60]+words)))["payload"]
            self.assertFalse(p["curve_valid"])
            self.assertEqual(p["controller"]["points"][-1]["raw"], word)


if __name__ == "__main__":
    unittest.main(verbosity=2)
