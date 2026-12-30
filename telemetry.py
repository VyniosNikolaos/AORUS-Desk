# SPDX-License-Identifier: GPL-3.0-only
"""AORUS Desk read-only sampler. One JSON reply per request, no hardware writes."""
import argparse
import hashlib
from functools import lru_cache
from datetime import datetime
import json
import re
import sys as runtime
from pathlib import Path
import time


def read(path):
    try:
        return path.read_text().strip() or None
    except (OSError, UnicodeError):
        return None


def number(path, scale=1):
    try:
        n = int(read(path))
    except (ValueError, TypeError):
        return None
    return n if scale == 1 else n / scale


def verified_board(sys):
    dmi=sys/"class/dmi/id"
    expected={"board_vendor":"GIGABYTE","product_name":"AORUS 16X ASG","bios_version":"FF2",
              "bios_date":"01/29/2026","ec_firmware_release":"3.8"}
    return all(read(dmi/key)==value for key,value in expected.items())


@lru_cache(maxsize=8)
def graphics_device(sys):
    # Read only enumerated PCI identity and runtime PM fields. Never launch
    # a graphics client to identify a sleeping discrete GPU.
    devices=sys/"bus/pci/devices"
    for pci in sorted(devices.glob("*")):
        if read(pci/"vendor")=="0x10de" and (read(pci/"class") or "").startswith("0x03"):
            return pci
    return devices/"missing"


def supplies(root):
    battery=adapter=None
    for node in sorted(root.glob("*")):
        kind=read(node/"type")
        if kind=="Battery" and read(node/"scope")!="Device" and battery is None:
            battery=node
        elif kind=="Mains" and adapter is None:
            adapter=node
    return battery or root/"BAT1", adapter or root/"ADP1"


def thermal(sys):
    result = {"package_c": None, "critical_c": None, "hottest_core": None,
              "other_c": {}, "rpm": {}, "pwm_raw": {}, "cores_c": {}}
    cores = []
    for h in sorted((sys / "class/hwmon").glob("hwmon*")):
        name = read(h / "name")
        if name in ("aorus_laptop", "aorus-laptop", "aorus_desk") and verified_board(sys):
            # FF2 WMBC 0x47 assigns the input to GDTY and FAN2. The 2.1.0
            # driver exposes it as pwm2 despite those side effects. Never
            # read it, even for an explicit snapshot or with a legacy driver.
            if (h / "pwm1").is_file():
                result["pwm_raw"]["pwm1"] = number(h / "pwm1")
            for node in sorted(h.glob("fan[0-9]*_input")):
                val = number(node)
                result["rpm"][node.stem.split("_")[0]] = (
                    val if val is not None and val >= 0 else None)
        if name not in ("coretemp", "nvme", "spd5118"):
            continue
        for node in h.glob("temp[0-9]*_input"):
            stem = node.name.split("_")[0]
            label = read(h / (stem + "_label")) or ""
            val = number(node, 1000)
            if name == "coretemp":
                if label.startswith("Package id"):
                    result.update(package_c=val, critical_c=number(h / (stem + "_crit"), 1000))
                elif label.startswith("Core ") and val is not None:
                    cores.append((val, label))
                    result["cores_c"][label] = val
            elif name == "spd5118" or label == "Composite":
                try:
                    ident = (h / "device").resolve(strict=True).name
                except (OSError, RuntimeError):
                    ident = h.name
                result["other_c"][name + "/" + ident] = val
    if cores:
        val, label = max(cores)
        result["hottest_core"] = {"label": label, "c": val}
    for kind in ("nvme", "spd5118"):
        result[kind + "_max_c"] = max((val for key, val in result["other_c"].items()
                                       if key.startswith(kind + "/") and val is not None), default=None)
    return result


def power_limits(sys):
    domains = {}
    for d in sorted((sys / "class/powercap").glob("intel-rapl*:*")):
        if read(d / "name") != "package-0":
            continue
        vals = {"enabled": number(d / "enabled")}
        for item in d.glob("constraint_*_name"):
            label = read(item)
            if label in ("long_term", "short_term"):
                vals[label] = number(d / (item.name[:-4] + "power_limit_uw"), 1_000_000)
        domains[d.name] = vals
    return domains


def policy_groups(cpu):
    by_values = {}
    for p in (cpu / "cpufreq").glob("policy[0-9]*"):
        values = (read(p / "scaling_governor"), read(p / "energy_performance_preference"),
                  number(p / "scaling_max_freq", 1000))
        by_values.setdefault(values, []).append(int(p.name[6:]))
    return sorted([dict(policies=sorted(ids), governor=g, epp=e, max_mhz=f)
                   for (g, e, f), ids in by_values.items()], key=lambda v: v["policies"][0])


DRIVER = "module/aorus_desk_sensors"
PLATFORM = "devices/platform/aorus_laptop"
MODES = ("Normal", "Silent", "Gaming", "Custom", "Auto", "Fixed", "Custom family", "Unresolved")
FLAGS = ("CRAF", "FANB", "TENF", "ADJF", "TFAN", "GFAN")


def mode_label(flags):
    # FF2 TENF alone never proves which submode owns cooling.
    if flags & 4 and not flags & 3:
        return 6
    return {1:1, 2:2}.get(flags, 7)


def controller(sys, full=False):
    node = sys / PLATFORM / ("firmware_snapshot" if full else "controller_state")
    raw = read(node)
    if not raw:
        raise ValueError("No current FF2 sensor reading. Check Cooling → Driver.")
    parts = raw.split()
    if not parts or parts.pop(0) != "FF2v2":
        raise ValueError("This reader requires the corrected FF2 sensor module.")
    if len(parts) != (20 if full else 5) or any(
            not x.isdecimal() or len(x) > 20 for x in parts):
        raise ValueError("The controller returned an incomplete reading.")
    seq, flags, speed, charge, limit, *curve = map(int, parts)
    if seq < 1 or flags >= 64 or speed > 255 or charge > 15 or limit > 255 or max([0, *curve]) > 0xffffffff:
        raise ValueError("Unsupported controller response.")
    mode = mode_label(flags)
    return {"read_id": seq, "mode_code": mode, "mode": MODES[mode],
            "fan1_raw": speed, "charge_mode_raw": charge,
            "flags": {key:(flags >> i) & 1 for i,key in enumerate(FLAGS)}, "submode_verified": False,
            "charge_mode": charge >> 2, "charge_limit": limit,
            "points": [{"index": n, "raw": v, "temperature_c": v & 255,
                        "duty_raw": (v >> 8) & 255} for n, v in enumerate(curve)]}


def boot_fingerprint(proc):
    value = read(proc / "sys/kernel/random/boot_id")
    return hashlib.sha256(value.encode()).hexdigest() if value else None


def module_digest(kernel):
    """Hash the signed on-disk artifact, never claim to attest kernel memory."""
    if not kernel or not re.fullmatch(r"[a-zA-Z0-9._+\-]+", kernel):
        return None
    try:
        from compression import zstd
    except ImportError:
        return None
    path = Path("/usr/lib/modules") / kernel / "updates/dkms/aorus_desk_sensors.ko.zst"
    try:
        with zstd.open(path, "rb") as f:
            data = f.read(2_000_001)
        if 0 < len(data) <= 2_000_000:
            return hashlib.sha256(data).hexdigest()
    except (OSError, EOFError, zstd.ZstdError):
        pass
    return None


def installed_ram_gib(inventory):
    """Only use a complete firmware slot inventory. A maximum capacity is not installed RAM."""
    entries = dict(re.findall(r"^E:(MEMORY_[A-Z0-9_]+)=(.*)$", inventory, re.MULTILINE))
    count = entries.get("MEMORY_ARRAY_NUM_DEVICES", "")
    if not count.isdecimal() or not 1 <= int(count) <= 256:
        return None
    installed = 0
    for i in range(int(count)):
        slot = f"MEMORY_DEVICE_{i}_"
        size = entries.get(slot + "SIZE", "")
        if entries.get(slot + "PRESENT") == "0" and size in ("", "0"):
            continue
        if entries.get(slot + "PRESENT") == "0" or not size.isdecimal() or not 0 < int(size) < 2**55:
            return None
        installed += int(size)
    return installed / 2**30 if installed else None


def pressure(path):
    return {kind: float(value) for kind, value in re.findall(
        r"^(some|full) avg10=(\d+(?:\.\d+)?)\s", read(path) or "", re.MULTILINE)
        if 0 <= float(value) <= 100}


def memory(proc, inventory=None):
    """System usage follows Linux MemAvailable, so reclaimable cache stays available."""
    fields = {k: int(v) for k, v in re.findall(
        r"^(MemTotal|MemAvailable|SwapTotal|SwapFree):\s+(\d+) kB$",
        read(proc / "meminfo") or "", re.MULTILINE)}
    result = {}
    for prefix, total, available in (("ram", "MemTotal", "MemAvailable"),
                                     ("swap", "SwapTotal", "SwapFree")):
        size, free = fields.get(total), fields.get(available)
        if size is not None and free is not None and 0 <= free <= size and (size or prefix == "swap"):
            result.update({prefix + "_total_gib": size / 1048576,
                           prefix + "_available_gib": free / 1048576,
                           prefix + "_used_gib": (size - free) / 1048576})
    if inventory is None and proc == Path("/proc"):
        inventory = Path("/run/udev/data/+dmi:id")
    installed = installed_ram_gib(read(inventory) or "") if inventory else None
    if installed is not None and installed >= result.get("ram_total_gib", 0):
        result["ram_installed_gib"] = installed
        if "ram_total_gib" in result:
            result["ram_reserved_gib"] = installed - result["ram_total_gib"]
    for kind, value in pressure(proc / "pressure/memory").items():
        result[kind + "_avg10_pct"] = value
    return result


def fresh_sample(boot, path):
    try:
        with path.open("rb") as f:
            raw = f.read(513)
        if len(raw) > 512:
            return {}
        data = json.loads(raw)
        if not isinstance(data, dict) or type(data.get("boot_s")) not in (int, float):
            return {}
        if not -0.10 <= boot - data["boot_s"] <= 3.5:
            return {}
        return data
    except (OSError, ValueError, UnicodeError, OverflowError):
        return {}


def meter_sample(boot, path=Path("/run/aorus-desk-energy/sample.json"), ages=None):
    data = fresh_sample(boot, path)
    result = {key: data[key] for key in ("package_w", "ram_w")
              if type(data.get(key)) in (int, float) and 0 <= data[key] < 500}
    if result and ages is not None:
        ages["energy"] = round(max(0, boot - data["boot_s"]), 3)
    return result


def memory_temperatures(thermal, boot, path=Path("/run/aorus-desk-ram/sample.json"), ages=None):
    data = fresh_sample(boot, path)
    sensors = thermal["other_c"]
    for key in ("1-0050", "1-0052"):
        if type(data.get(key)) in (int, float) and -40 <= data[key] <= 125:
            if "spd5118/" + key not in sensors:
                sensors["spd5118/" + key] = data[key]
                if ages is not None:
                    ages["ram_temperature"] = round(max(0, boot - data["boot_s"]), 3)
    thermal["spd5118_max_c"] = max((v for k, v in sensors.items()
                                    if k.startswith("spd5118/") and v is not None), default=None)


def archive_readings(boot, disks, path=Path("/run/aorus-desk-hdd/sample.json"),
                     block=Path("/sys/class/block")):
    """Use only the last timer result. Never open HDD devices in the GUI sampler."""
    try:
        with path.open("rb") as f:
            data = json.loads(f.read(1025))
    except (OSError, ValueError, UnicodeError, RecursionError):
        return {}
    if not isinstance(data, dict) or len(data)>2:
        return {}
    result = {}
    for key, rec in data.items():
        if not re.fullmatch(r"sd[a-z]+", key) or key not in disks or not isinstance(rec, dict):
            continue
        seq, stamp, label = rec.get("diskseq"), rec.get("boot_s"), rec.get("label")
        if (type(seq) is not int or seq<=0 or seq!=number(block/key/"diskseq") or
                label not in ("Disk A","Disk B") or type(stamp) not in (int,float) or
                not 0 <= stamp <= boot):
            continue
        age = boot-stamp
        state = rec.get("state")
        if state not in ("ok","idle","low_power","unknown","error","unavailable"):
            continue
        period=rec.get("poll_s",30)
        if type(period) is not int or period not in (10,30,60):
            continue
        info = {"label":label,"state":"stale" if age>period+15 else state,
                "age_s":round(age,2),"poll_s":period}
        if info["state"]=="ok":
            value = rec.get("c")
            if type(value) not in (float,int) or not -20<=value<=100:
                continue
            info["c"] = value
        result[key] = info
    return result


def battery_sample(bat):
    # One kernel power_supply report for level, current, voltage and capacity.
    report = read(bat / "uevent")
    fields = dict(re.findall(r"^POWER_SUPPLY_(\w+)=(.*)$", report or "", re.MULTILINE))
    def field(name):
        return fields.get(name.upper()) if report else read(bat / name)
    def numeric(name):
        value = field(name)
        return int(value) if value and re.fullmatch(r"-?\d+", value) else None
    current, voltage = numeric("current_now"), numeric("voltage_now")
    return {"status": field("status"), "percent": numeric("capacity"),
            "now_uah": numeric("charge_now"), "full_uah": numeric("charge_full"),
            "design_uah": numeric("charge_full_design"),
            "voltage_v": voltage/1e6 if voltage is not None else None,
            "current_a": current/1e6 if current is not None else None,
            "flow_w": round(abs(current * voltage)/1e12, 2)
            if current is not None and voltage is not None else None}


def sample(sys=Path("/sys"), proc=Path("/proc"), state=None):
    pci = graphics_device(sys)
    gpu = pci / "power/runtime_status"
    start = read(gpu)
    dmi = sys / "class/dmi/id"
    cpu = sys / "devices/system/cpu"
    throttle = cpu / "cpu0/thermal_throttle"
    supply = sys / "class/power_supply"
    wmi = {re.sub(r"-[0-9]+$", "", d.name.upper()) for d in (sys / "bus/wmi/devices").glob("*")}
    io = pressure(proc / "pressure/io")
    bat, adapter = supplies(supply)
    board_ok = verified_board(sys)
    driver = sys / PLATFORM
    version = read(sys / DRIVER / "version")
    mode = number(driver / "fan_mode") if board_ok else None
    if mode == 4 and read(dmi / "bios_version") == "FF2":
        mode = 7
    if state is None and board_ok and version=="2.1.1":
        try:
            state = controller(sys)
        except ValueError:
            state = {}
    state = state or {}
    if version:
        mode = state.get("mode_code")
    result = {
        "sample_time": datetime.now().astimezone().isoformat(timespec="milliseconds"),
        "model": read(dmi / "product_name"), "bios": read(dmi / "bios_version"),
        "ec_firmware_release": read(dmi / "ec_firmware_release"),
        "driver_srcversion": read(sys / DRIVER / "srcversion"),
        "boot_fingerprint": boot_fingerprint(proc),
        "kernel": read(proc / "sys/kernel/osrelease"),
        "gpu_runtime_before": start,
        "wmi_guids": {method: "ABBC0F" + code + "-8EA1-11D1-00A0-C90629100000" in wmi
                      for method, code in (("WMBC", "6F"), ("WMBD", "75"))},
        "fan_mode_node_present": (driver / "fan_mode").is_file() or (driver / "controller_state").is_file(),
        "fan_mode": MODES[mode] if mode in range(len(MODES)) else None,
        "driver_version": version or read(sys / "module/aorus_laptop/version"),
        "sensor_module": bool(version),
        "snapshot_supported": bool(board_ok and version == "2.1.1" and (driver / "firmware_snapshot").is_file()),
        "fan1_raw": state.get("fan1_raw") if version else None,
        "fan_flags": state.get("flags") if version else None,
        "controller_observation": state.get("read_id") if version else None,
        "charge_mode_raw": state.get("charge_mode_raw") if version else None,
        "charge_mode": state.get("charge_mode") if version else number(driver / "charge_mode") if board_ok else None,
        "charge_limit": state.get("charge_limit") if version else number(driver / "charge_limit") if board_ok else None,
        "thermal": thermal(sys),
        "package_throttle": {key: number(throttle / ("package_throttle_" + key))
                             for key in ("count", "total_time_ms", "max_time_ms")},
        "cpu_driver": read(cpu / "cpufreq/policy0/scaling_driver"),
        "turbo_disabled": number(cpu / "intel_pstate/no_turbo"),
        "dynamic_boost": number(cpu / "intel_pstate/hwp_dynamic_boost"),
        "max_perf_pct": number(cpu / "intel_pstate/max_perf_pct"),
        "min_perf_pct": number(cpu / "intel_pstate/min_perf_pct"),
        "frequency": frequencies(cpu),
        "policies": policy_groups(cpu), "package_limits_w": power_limits(sys),
        "memory": memory(proc),
        "ac_online": number(adapter / "online"),
        "battery": battery_sample(bat),
        "io_some_avg10_pct": io.get("some"), "io_full_avg10_pct": io.get("full"),
        "suspends_since_boot": number(sys / "power/suspend_stats/success"),
    }
    result["gpu_runtime_after"] = read(gpu)
    result["gpu_active_ms"] = number(pci / "power/runtime_active_time")
    result["gpu_suspended_ms"] = number(pci / "power/runtime_suspended_time")
    return result




def frequencies(cpu):
    values = {}
    above = 0
    compared = 0
    for p in (cpu / "cpufreq").glob("policy[0-9]*"):
        mhz = number(p / "scaling_cur_freq", 1000)
        base = number(p / "base_frequency", 1000)
        if mhz is None or mhz <= 0:
            continue
        values[p.name[6:]] = round(mhz)
        if base:
            compared += 1
            above += int(mhz > base)
    return dict(mhz=values, peak_mhz=max(values.values(), default=None),
                above_base=above if compared else None, compared=compared)


def counters(proc):
    stat = (read(proc / "stat") or "").splitlines()
    cpu = None
    if stat and stat[0].startswith("cpu ") and len(stat[0].split()) >= 9:
        v = list(map(int, stat[0].split()[1:9]))
        cpu = [sum(v), sum(v) - v[3] - v[4]]
    disks = {}
    for line in (read(proc / "diskstats") or "").splitlines():
        bits = line.split()
        if len(bits) >= 14 and re.fullmatch(r"(?:[sv]d[a-z]+|nvme\d+n\d+|mmcblk\d+)", bits[2]):
            disks[bits[2]] = tuple(int(bits[i]) for i in [5, 9, 12])
    return cpu, disks


def profile():
    # Optional. No activation of a missing power service, no setter.
    try:
        import dbus
        bus = dbus.SystemBus()
        for service, path in (("org.freedesktop.UPower.PowerProfiles",
                               "/org/freedesktop/UPower/PowerProfiles"),
                              ("net.hadess.PowerProfiles", "/net/hadess/PowerProfiles")):
            if bus.name_has_owner(service):
                return str(bus.call_blocking(service, path, "org.freedesktop.DBus.Properties",
                                             "Get", "ss", (service, "ActiveProfile"), timeout=0.6))
    except (ImportError, OSError, RuntimeError):
        return None
    except Exception:  # D-Bus may be absent from an isolated session.
        return None


def deltas(prev, now):
    if prev is None or now is None or len(prev) != len(now):
        return None
    if any(n is None or p is None or n < p for p, n in zip(prev, now)):
        return None
    return [n - p for p, n in zip(prev, now)]


class Monitor:
    def __init__(self, sys=Path("/sys"), proc=Path("/proc")):
        self.sys, self.proc = sys, proc
        self.last = None
        self.profile_at = -100
        self.power_profile = None
        self.ctrl, self.ctrl_at = {}, -100
        self.ctrl_version = None

    def next(self):
        boot = time.clock_gettime(time.CLOCK_BOOTTIME)
        version = read(self.sys / DRIVER / "version")
        if (version != self.ctrl_version or boot - self.ctrl_at >= 30 or
                (self.last and boot - self.last[0] > 5.5)):
            self.ctrl_version = version
            try:
                self.ctrl = controller(self.sys) if version=="2.1.1" and verified_board(self.sys) else {}
            except ValueError:
                self.ctrl = {}
            self.ctrl_at = boot
        s = sample(self.sys, self.proc, self.ctrl)
        s["controller_age_s"] = int(boot - self.ctrl_at) if self.ctrl else None
        cpu, disks = counters(self.proc)
        rapl = self.sys / "class/powercap/intel-rapl:0"
        energy = number(rapl / "energy_uj") if read(rapl / "name") == "package-0" else None
        throttle = s["package_throttle"]
        counts = [throttle["count"], throttle["total_time_ms"]]
        suspend = s["suspends_since_boot"]
        if self.sys == Path("/sys") and boot - self.profile_at >= 10:
            self.power_profile, self.profile_at = profile(), boot
        s.update(boot_s=round(boot, 3), power_profile=self.power_profile,
                 source_age_s={}, interval_s=None, disk_names=sorted(disks),
                 load_pct=None, disks={}, package_w=None, ram_w=None, new_events=None, throttle_ms=None,
                 energy_readable=energy is not None, gap=False, new_suspends=None)
        if self.last is not None:
            start, old_cpu, old_disks, old_energy, old_counts, previous_sleep = self.last
            dt = boot - start
            ds = deltas([previous_sleep], [suspend])
            s["new_suspends"] = ds[0] if ds else None
            s["gap"] = not (0.05 <= dt <= 5.5) or bool(s["new_suspends"])
            if not s["gap"]:
                s["interval_s"] = round(dt, 3)
                dc = deltas(old_cpu, cpu)
                if dc and dc[0] > 0:
                    s["load_pct"] = round(100 * min(dc[0], dc[1]) / dc[0], 1)
                dtc = deltas(old_counts, counts)
                if dtc:
                    s["new_events"], s["throttle_ms"] = dtc
                for disk, vals in disks.items():
                    diff = deltas(old_disks.get(disk), vals)
                    if diff:
                        s["disks"][disk] = {
                            "read_mib_s": round(diff[0] / (2048 * dt), 2),
                            "write_mib_s": round(diff[1] / (2048 * dt), 2),
                            "busy_pct": round(min(100, diff[2] / (10 * dt)), 1)}
                if old_energy is not None and energy is not None:
                    diff = energy - old_energy
                    if diff < 0:
                        diff += number(rapl / "max_energy_range_uj") or 0
                    watts = diff / (dt * 1_000_000)
                    if 0 <= watts < 500:
                        s["package_w"] = round(watts, 2)
        if self.sys == Path("/sys"):
            s["archive_hdd"] = archive_readings(boot, disks)
        if self.sys == Path("/sys") and not s["gap"]:
            memory_temperatures(s["thermal"], boot, ages=s["source_age_s"])
            meter = meter_sample(boot, ages=s["source_age_s"])
            if energy is None and "package_w" in meter:
                s["package_w"] = meter["package_w"]
                s["energy_readable"] = True
                s["energy_source"] = "Desk energy service"
            elif energy is not None:
                s["source_age_s"].pop("energy", None)
            s["ram_w"] = meter.get("ram_w")
        if self.power_profile:
            s["source_age_s"]["desktop_profile"] = round(boot - self.profile_at, 3)
        self.last = (boot, cpu, disks, energy, counts, suspend)
        return s


def freeze(document):
    binary = json.dumps(document, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()
    return {"payload": document, "sha256": hashlib.sha256(binary).hexdigest()}


def firmware_snapshot(sys=Path("/sys"), proc=Path("/proc")):
    """Two fresh, serialized controller reads. Never supply guessed defaults."""
    dmi = sys / "class/dmi/id"
    identity = {key: read(dmi / key) for key in
                ("board_vendor", "product_name", "bios_version", "bios_date", "ec_firmware_release")}
    if (identity["board_vendor"], identity["product_name"], identity["bios_version"]) != (
            "GIGABYTE", "AORUS 16X ASG", "FF2"):
        raise ValueError("This board or firmware has not been validated.")
    if identity["bios_date"] != "01/29/2026" or identity["ec_firmware_release"] != "3.8" or read(sys / DRIVER / "version") != "2.1.1":
        raise ValueError("Desk sensors 2.1.1 is unavailable. You can still open saved curves.")
    started = time.clock_gettime(time.CLOCK_BOOTTIME)
    session = boot_fingerprint(proc)
    suspends = number(sys / "power/suspend_stats/success")
    pre = controller(sys)
    before = pre.pop("read_id")
    first = controller(sys, True)
    a = first.pop("read_id")
    time.sleep(0.25)
    second = controller(sys, True)
    b = second.pop("read_id")
    post = controller(sys)
    after = post.pop("read_id")
    elapsed = time.clock_gettime(time.CLOCK_BOOTTIME) - started
    if not before < a < b < after or first != second or pre != post or pre != dict(first, points=[]):
        raise ValueError("The two firmware reads differ. No snapshot saved.")
    context = sample(sys, proc, second)
    if (session != context["boot_fingerprint"] or suspends != context["suspends_since_boot"]
            or not 0 <= elapsed <= 12):
        raise ValueError("Monitoring was interrupted during capture. No snapshot saved.")
    evidence = {"boot_fingerprint":session, "suspends":suspends, "elapsed_ms":round(elapsed * 1000),
                "status_observations":[before, after], "status_bracket_matches":True,
                "started_boot_ms":round(started * 1000),
                "dsdt_sha256_expected":"bc498bcabc5ea79dbc56a40fec340fdad9aee5b51deb603dd4afa5c9da13dd1c",
                "module_sha256":module_digest(context["kernel"]) if sys == Path("/sys") else None}
    table = first["points"]
    valid = (all(p["raw"] <= 65535 and p["duty_raw"] <= 229 and p["temperature_c"] <= 100
                 for p in table)
             and all(x["temperature_c"] <= y["temperature_c"] and x["duty_raw"] <= y["duty_raw"]
                     for x,y in zip(table, table[1:]))
             and any(p["duty_raw"] for p in table))
    if first["charge_mode"] not in (0, 1) or not 60 <= first["charge_limit"] <= 100:
        raise ValueError("The charge configuration is incomplete. No snapshot saved.")
    identity["kernel"] = context["kernel"]
    identity["driver"] = "aorus_desk_sensors"
    identity["version"] = context["driver_version"]
    identity["srcversion"] = read(sys / DRIVER / "srcversion")
    identity["upstream"] = "0fe01a8b836122b75479a0e20d579e7414be61b5"
    if not all(identity.values()) or identity["version"] != "2.1.1":
        raise ValueError("Incomplete device or driver identity. No snapshot saved.")
    def integral(value):
        if isinstance(value, dict):
            return {k: integral(v) for k,v in value.items()}
        if isinstance(value, list):
            return [integral(v) for v in value]
        if isinstance(value, float) and value.is_integer():
            return int(value)
        return value
    states = {k: context[k] for k in ("turbo_disabled", "dynamic_boost", "max_perf_pct",
              "min_perf_pct", "policies", "package_limits_w", "ac_online", "gpu_runtime_after")}
    states.update(rpm=context["thermal"]["rpm"], pwm_raw=context["thermal"]["pwm_raw"],
                  battery_percent=context["battery"]["percent"], profile=profile() if sys == Path("/sys") else None)
    return freeze(integral({"schema":"aorus-desk.firmware.v2", "identity":identity,
                            "captured_at":context["sample_time"], "observations":[a,b],
                            "matching_reads":True, "controller":first,
                            "curve_valid":bool(valid), "context":states, "evidence":evidence}))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pipe", action="store_true", help="read one request per line")
    parser.add_argument("--snapshot", action="store_true", help="double-read all fan and charging parameters")
    args = parser.parse_args()
    if args.snapshot:
        try:
            print(json.dumps(firmware_snapshot(), sort_keys=True, indent=2))
        except (ValueError, OSError) as exc:
            raise SystemExit(str(exc))
        raise SystemExit(0)
    monitor = Monitor()
    for request in (runtime.stdin if args.pipe else ["sample"]):
        if request.strip() != "sample":
            break
        print(json.dumps(monitor.next(), separators=(",", ":"), allow_nan=False), flush=True)
