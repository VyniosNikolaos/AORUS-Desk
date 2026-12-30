# AORUS Desk - Public

<img src="aorus-desk.svg" width="64" alt="AORUS Desk monitor icon">

A Linux dashboard for the **AORUS 16X (2024)**. Compare CPU temperatures with actual fan speeds, inspect a spike across charts and replay a workload against an offline fan curve.

**4.5.1 · Source preview** — Explore memory pressure, ZRAM, process activity and thermal limits on a shared timeline. Use the incident view to investigate a slowdown, or try a synthetic workload without the optional driver.

The desktop runs as a regular user. [Native packages and optional hardware readers](COMPONENTS.md) have passed local build and simulation checks. Live installation, authorization, upgrades, removal and power transitions still need testing on a separate compatible machine. This repository distributes source only.

Built with C++20, Qt 6 and Python. This is an independent community project. GIGABYTE does not maintain or endorse it.

## Get started

On CachyOS or Arch Linux, the following packages provide the build tools, desktop integration and NVMe reader. Skip this step if the dependencies are already installed.

```sh
sudo pacman -S --needed base-devel qt6-base qt6-svg python desktop-file-utils python-dbus udisks2
```

Open a terminal in the project directory. As a normal user, run

```sh
./setup.sh --install
```

Open **AORUS Desk** from the application menu. User updates stage the entire release, verify all application files and switch the desktop entry in one operation. User profiles and snapshots stay in the existing data directory. Previous releases remain in the local releases folder for recovery. Setup builds locally, adds a desktop entry and keeps the application under your user data directory. It leaves system services, kernel modules, fan settings and CPU policies alone.

| To do this | Run |
|---|---|
| Check dependencies and model support without building | `./setup.sh --check` |
| Build and run from this directory | `./setup.sh --run` |
| Update the user installation after closing Desk | `./setup.sh --install` |
| Run the isolated test suite | `bash tests/run.sh` |

## First five minutes

1. **Overview** shows a synchronized sample of CPU, memory, battery and storage activity. Hold a sample while monitoring continues.
2. **Cooling** links both charts. Click a point to inspect the corresponding sample. A suspended GPU is idle, independent of system sleep.
3. **Fan curve → Files → Open example** works without a driver. Move a point, replay a synthetic workload and compare demand across temperature bands. The example stays separate from captured firmware.
4. **Power** compares workloads. Review per-core ceilings and timers before requesting a change. The optional helper checks the actual machine again.
5. Click the **model name** or **Compatibility** in the header to review the available features.

**Firmware controls the fans.** Desk can edit, lock, export and replay local curves. It provides no hardware fan-curve writer. A lock protects saved revisions from editing in Desk.

## 4.5.1 · Reader health and recovery

**Components** shows a green Active status when both supported drives are reporting or safely idle. The detail line counts reporting and idle drives. Missing, stale or failed channels remain flagged. An unavailable service query shows **Unverified**. The PSys detail uses the main sampler's screening result when timestamps match. Until then, PSys can remain under review.

If a managed service operation is interrupted, choose **Recover interrupted change** to restore its verified prior state. **Repair** remembers startup preferences. For a legacy installation without a saved preference or unit file, Desk asks how the service should start. See the [installation and recovery guide](COMPONENTS.md).

## 4.5 · Native packages

See the [Arch and CachyOS installation guide](COMPONENTS.md) to build the app, optional monitoring and storage packages, plus the separate driver. The local packaging checks use an empty temporary root. Building leaves existing installations alone.

## 4.1 · Components

Open **Components** in the header to check support, service health, latest sample age, memory and CPU time. Checks run only while the dialog is open. The inventory reads existing service state and runtime samples. Missing measurements stay blank. A partial PSys result can coexist with valid CPU readings. External means the service was installed independently of this manager.

## 4.2 · Installation

The optional monitoring package adds a fixed, system-owned helper. Select compatible readers in **Components**, review the list and authenticate once. CPU limits, extended energy and per-account IP totals are validated independently. A failed component rolls back without undoing other successful components. A private primary group is required. Existing standalone services and unrecognized files are protected.

## 4.3 · Lifecycle

**Components** can start and enable, stop and disable, restart, test fresh samples, repair missing files, update or remove readers registered by this manager. Select the operation first, then tick the readers. The package upgrade hook checks registered versions and preserves stopped readers. Changed files and external installations require separate review. **Test local IP** sends 4 KiB over each of TCP and UDP on IPv4 loopback as your desktop user. It checks for increases in both directions in the calling group. Other traffic in that group can contribute. **Diagnostics** summarizes health without exporting journals, addresses or application names.

## 4.4 · Hardware readers

Components recognizes kernel SPD5118 readings, the guarded DDR5 fallback and the read-only tachometer module. **Verify and start fan monitoring** uses the separately installed driver and pinned certificate for this boot. The original loader still checks the hardware, ACPI table and module signature. Desk never installs signing keys or unloads modules. WD monitoring needs **aorus-desk-storage**, the reviewed USB bridge and two supported WD drives with distinct simple labels. The service pins their identities locally and skips inactive drives. Idle and sleeping drives count as healthy when both expected devices are accounted for. Their temperatures can be unavailable until ordinary traffic resumes.

## 4.0 · Incident analysis

In **Resources → Timeline**, select a capture and choose **Explain this spike**. The report compares available readings up to 60 seconds before and 30 seconds after the trigger. Within five seconds on either side belongs to the middle column. It shows peaks, except for minimum available RAM and battery charge. Gaps are excluded. Coverage counts populated rows and can include cached readings. Missing counters never become zero. A live or held comparison ends at the selected time. A capture still in progress has a partial after column.

**Trigger details** includes concurrent drive and group waits, app activity, CPU and GPU load, power, swap and network observations. **Inspect** includes a separate Application IP source. Names stay in bounded memory only. Saved incident charts omit group and process details. Positive signals show timing and association. An independent experiment is needed to establish causality.

## Monitoring setup

The desktop and tray work with the existing readers. The new hardware and network services remain optional. Without them, their measurements are unavailable. The CPU package total, sensor charts, swap counters, incident comparisons and TCP process samples continue to work where Linux exposes the underlying readings.

## 3.6 · Swap and Timeline

The ZRAM table separates net occupancy from logical pages moved in each direction using cgroup v2 memory.stat. Rates use the actual sample interval. Totals cover observed intervals for active groups while this view collects data. Missing counters stay blank. The first observation, a reset or a long gap starts a new rate baseline. An application can span several processes. A group can also contain several applications.

Timeline labels live, captured and saved windows separately. Peak temperature, CPU power and swap rates retain maxima over new Desk samples. Thermal milliseconds sum once per observed interval. Check sample span and age when comparing sources. A peak shorter than a sensor interval can escape detection.

## 3.7 · Performance limits

Resources → CPU → Performance limits uses an optional service on bare-metal Intel family 6 model B7h. Its fixed read of the package status register 0x64F separates active bits from latched logs. The graph counts observed samples under PL1 or PL2/PL3. Overlapping limits count once. No precise durations or event counts are inferred. No hardware logs are cleared.

To build the optional helper, run `g++ -std=c++20 -O2 limits_reader.cpp -o limits-reader` and `./limits-reader --test`. The self-test uses synthetic flags. The service requires an existing Linux MSR device. Stage the reviewed binary under `/usr/lib/aorus-desk/limits-reader` with root ownership and the rendered `aorus-desk-limits.service` under `/etc/systemd/system`. Render `@DESK_GROUP@` with a trusted local group using `tools/prepare_local.py`. No service is activated by the desktop installer. The helper opens only CPU 0 read-only, drops its capabilities and publishes a summary twice per second. An optional `--diagnose` argument on the service command samples at 10 Hz for 600 samples and exits. Stopping it releases the descriptor and removes the runtime directory.

## 3.8 · Energy coverage

The optional energy service can now read cores, PP1 and raw PSys through separate read-only file descriptors when installed from the updated template. The installer discovers domains and the reader verifies each name and descriptor. Intel PP1 labelled uncore is accepted only on the tested CPU family and model. Package power includes overlapping domains. Never sum their Wh columns. Each percentage describes covered Desk intervals with fresh readings.

Resources → Battery shows raw PSys, quality and accepted estimates separately. Screening requires eight distinct observations, at least 3 W of package variation, at least 1 W of platform variation and a positive response to load. Values below the CPU package are rejected immediately. On battery, the moving mean must also match discharge within 5 W or 25%, whichever is larger. Invalid intervals contribute no PSys Wh. Older trials retain their original values. These heuristics cannot certify accuracy. For an independent check compare steady idle and load against a meter with charging stopped, accounting for adapter losses.

## 3.9 · Application IP totals

Resources → Network → Application IP totals uses a separate, optional cgroup v2 byte counter. The default installation keeps the TCP process sample and existing systemd counters. The new reader covers IPv4 and IPv6 socket traffic under one user manager, including UDP and short connections. It always passes traffic. It exports only group IDs, timestamps and byte totals to a restricted runtime file. No addresses, ports or payloads are copied. The user reader resolves names locally. A short-lived group that disappears before identification stays unassigned. Loopback and tunnels can cause traffic to appear on both sides. Session totals start at the first valid reader baseline. A restart of either reader starts a new baseline. A full 4096-entry map puts additional traffic into the unassigned total. Timelines keep only the busiest eight active groups in memory.

Build separately with `bash build-traffic.sh /path/to/traffic-reader` using Clang with a BPF backend, bpftool, libbpf and GCC. The compiled object is embedded. The helper and rendered `aorus-desk-network@.service` belong under `/usr/lib/aorus-desk/` and `/etc/systemd/system/` respectively, owned by root. Use a private group dedicated to the selected user for `@DESK_GROUP@`. Start the instance for that numeric UID only during a logged-in session. The helper drops capabilities after attaching. Stopping the instance releases both links and its runtime file. No hooks are pinned. The desktop installer never installs or starts it.

## Tray status in 3.5.2

The tray separates live readings, thermal activity in the Cooling window and fan-reference checks. A warning on the thermal row means the most recent complete interval reported limiting. An older boot, kernel or resume gets an information marker when current controller status still agrees. Select **Fan reference → Review…** to see the comparison. **Compare now…** reads firmware twice and leaves the saved snapshot and fan settings unchanged. The tray never revalidates or applies a curve automatically.

## Monitoring in 3.5.1

Open **Resources** from the window or tray. `--resources`, `--processes`, `--gpu` and `--zram` select views in the running instance. Keep `resources.py` and `telemetry.py` beside the executable. Monitoring uses ordinary user permissions. Missing measurements appear as dashes.

### Where to look

| Version | View | What it measures and when |
|---|---|---|
| 2.8 | ZRAM and Resources → Memory | Logical swap, compressed payload, overhead, slot gap, effective savings, peaks, same-value and incompressible pages, zero-page rates, caches, anonymous RAM, reclaim, faults and OOM kills. Pressure averages cover 10, 60 and 300 seconds. The ZRAM table also reports application swap traffic when page counters are available. |
| 2.9 | Storage | Continuous drive latency, queue depth, IOPS, sizes, throughput and busy time. Applications shows measured I/O per cgroup and device. A scope can contain several apps. Its displayed process is a representative. Filesystems shows local capacity and Btrfs allocation. Transport shows the active USB driver, protocol, advertised UAS interface if found, queue limits, read-ahead and scheduler choices. |
| 3.0 | GPU | Intel DRM clients expose residency, allocations and shared engine time when readable. Video engines may combine decoding and encoding. Intel power requires an explicitly identified GPU energy or power counter. NVIDIA snapshots show available VRAM, peaks, load, clocks, power, limits, PCIe, video, temperatures, runtime and clients. Shared buffers can overlap. |
| 3.1 | Timeline | Choose a metric, click **Capture** or select an automatic event. **Explain this spike** summarizes concurrent observations. **Inspect** graphs individual devices and groups, blocked threads, sampled processes and system metrics. **Live** returns to the last 15 minutes. |
| 3.2 | CPU | Load, reported and average MHz, frequency caps, temperatures, idle residency, CPU pressure, context switches, interrupts, hardware errors, limit counters and the core map. Physical core values can be shared by sibling threads. PL1 and PL2 settings alone cannot identify power throttling. |
| 3.3 | Battery and Power | Capacity, wear, health, cycles, flow, runtime, battery temperature and charge ceiling where available. Plug changes and discharge while connected appear in the timeline. **Compare workloads** separates CPU, DRAM, unplugged discharge, sampled RTX and Intel PSys energy. |
| 3.4 | Network | Interface rates, link changes, Wi-Fi signal and speed, errors, drops and session totals. Virtual interfaces can duplicate traffic. Protocol activity shows IPv4 TCP opens, resets, retransmissions and UDP datagrams. Application IP totals uses the optional byte counter or existing systemd accounting. Gateway ping is opt-in and stops when the view is left. |
| 3.5 | Processes | Sort or filter the visible processes, then select a PID and choose **Inspect**. CPU 100% is one logical CPU. RSS can include shared pages. CPU, faults, swap changes, disk rates, TCP and GPU rows depend on readable counters. PID start times distinguish reused process numbers. |
| 3.5.1 | Storage → Group pressure, Desktop and Blocked threads | Per-group CPU, RAM and I/O pressure, including KWin and Plasma. Optional KDE reply timing checks existing local D-Bus service owners with a 200 ms deadline. Thread scans run when requested or periodically during pressure. Wait channels may be restricted. |

### Investigating an interruption

1. Use **Refresh → Diagnose** for a short observation, or leave **Everyday** active for longer sessions. Open **Storage → Desktop** and enable **KDE reply time** to compare service replies with Desk's own event loop.
2. Select a Timeline event. Check sample ages and missing intervals. A Resource reader failure leaves the event windows in the GUI. A monotonic timer includes delays longer than ten seconds and separates suspend time.
3. In **Inspect**, compare drive waits and in-flight requests with group pressure, top I/O groups and blocked threads. Some pressure measures waits affecting at least one task. Full measures concurrent stalls among non-idle tasks. Linux weights by active time, so high I/O pressure alone cannot demonstrate a desktop freeze.
4. Raw SCSI command status can increase during a successful SMART query. Only separate timeout, Btrfs, EDAC and matching kernel events raise their respective alerts. A USB reset can involve a non-storage device. Journal access and sampling gaps limit detection.
5. For a busy rotating drive, compare the same workload with build files and regenerable caches on SSD, archives on HDD, and bulk indexing at lower I/O priority. The drive inspector groups observed waits by scheduler. Compare like workloads before drawing conclusions. **Filesystems → File extents** optionally counts extents of one selected local file with `filefrag`. Compression, snapshots and sparse files affect that count. Desk never moves files, changes job priority, switches schedulers or forces UAS.

### Costs, retention and coverage

- **Continuous** monitoring uses the latest Desk sensor sample and an independent Resources clock. Drive and pressure history continues in the tray. Three presets set the foreground intervals. The separate HDD service preference stays unchanged, with 10, 30 and 60 seconds available manually. No preset initiates a GPU read or ping.
- **On demand** monitoring covers process tables, visible TCP connections, Intel DRM clients, filesystem capacity and swap rankings. Process rows are sent and updated only at process cadence. Intel clients on Processes are optional. TCP rates count sockets present at both measurements. Open and closed counts are observations between samples. Very short connections and UDP cannot be reconstructed per PID.
- **Diagnostic** monitoring is opt-in. **Read RTX** requests a snapshot and **Live · 30 s** requests a short burst. These can wake the GPU. Manual bursts stop on leaving the view. **Follow active RTX** is a session switch that follows workloads even in the tray. It checks PCI runtime again before querying, polls for up to 15 seconds and releases for at least 60 seconds. A concurrent power transition is possible. No NVIDIA client stays open between queries. Other clients and the driver determine when suspension occurs.
- **Energy** shows Wh and percentage of sampled time covered for each domain. Values may overlap. RTX estimates use fresh snapshots only. Missing counters never count as zero. Δ CPU Wh estimates savings at equal measured time compared with the latest saved Work trial with the same task and power source. Positive values mean lower use. Session aggregates lack matching task names and have no delta.
- **Event storage** defaults to memory. Forty events retain up to 60 seconds before and 30 seconds after each trigger. Manual clicks bypass automatic cooldowns. Repeated stall alerts have a 90-second cooldown. Triggers include I/O full at 15%, memory full at 2%, CPU some at 25%, drive mean latency at 100 ms and Desk delay above 250 ms. Detailed windows retain bounded lists of active groups, waits and top or selected processes. The full PID history covers up to 75,000 rows or 15 minutes while Processes is sampled. Missing coverage remains missing.
- **History…** can save a private, bounded `session-events.json` in the local application data directory. It contains aggregate charts, dates, times and triggers. App names, PIDs, file paths, device identifiers, network addresses and user labels are excluded. Disable saving before clearing events and the file. Disabling alone retains the file. Standard recordings exclude application and socket details.
- Optional tools include `nvidia-smi`, `iw`, `ss`, `journalctl`, Python D-Bus, `filefrag` and `ping`. Desk never enables IP accounting, changes swap settings or requests elevated access for these views.

| Refresh category | Everyday | Economy | Diagnose |
|---|---:|---:|---:|
| Desk sensors | 1 s | 2 s | 0.2 s |
| Resources and timeline | 1 s | 5 s | 1 s |
| Application I/O | 3 s | 10 s | 2 s |
| ZRAM ranking | 5 s | 10 s | 2 s |
| Processes and TCP | 5 s | 10 s | 1 s |
| Filesystems | 30 s | 60 s | 10 s |
| Intel clients | 2 s | 5 s | 1 s |
| RTX bursts | 2 s | 5 s | 1 s |
| Gateway ping when enabled | 5 s | 10 s | 5 s |

Existing explicit preferences take precedence at startup. **Slow down in tray** is enabled by default and **On battery too** is optional. These modes impose the Economy minimum intervals without replacing slower choices. Recordings and timed trials keep the foreground settings. Detail intervals are minimum targets evaluated at the next parent tick. The HDD interval is independent.


## ZRAM and swap

Open **ZRAM** or launch `./aorus-desk --zram` after building. This read-only view works without the AORUS driver. The status shows whether Linux reports other swap devices or a ZRAM writeback device.

- **Logical swap used** counts allocated ZRAM swap slots. **RAM occupied** measures what ZRAM actually allocates, including allocator overhead. Slot allocation includes zero pages Linux can reconstruct without storing their data. See Resources → Memory → ZRAM accounting for the difference.
- **Compression** divides the original data size by the compressed payload. **RAM saved** subtracts RAM occupied from the original data size. Desk hides savings when it cannot confirm RAM-only backing.
- **Swap in** and **Swap out** measure traffic across all swap devices. The two pressure readings show the 10-second averages for some or all active tasks waiting for memory. Gaps and missing counters display a dash.
- **Top swap users** ranks up to ten application and service groups by logical swap usage. Desk checks roughly every five seconds by default while this tab is live and visible. Process estimates on systems without cgroup accounting omit shared memory. Application names stay out of recordings.

## Which machines work?

| Device | Available features |
|---|---|
| AORUS 16X ASG, verified FF2 configuration | Standard monitoring and offline tools. Optional RPM and snapshot driver, guarded CPU sessions and lighting after separate hardware checks. |
| AORUS 16X AKG, 9SG, 9KG or different firmware | Standard Linux sensors, storage health where supported, lighting preview and offline editing. Model recognition tested using fixtures. |
| Other Linux machines | Best-effort monitoring and offline tools. Sensor availability varies. |

The [manufacturer's specifications](https://www.gigabyte.com/us/Laptop/AORUS-16X--2024/sp) list multiple configurations in this family. Shared branding alone does not establish hardware compatibility. See [Compatibility and setup](docs/Compatibility.md) for precise checks and optional readers.

## Engineering notes

- [Design and testing](docs/Design.md) covers the sampling pipeline, safety checks, curve analysis and test coverage.
- [Sensor driver](driver/README.md) covers hardware scope, build checks and licensing.
- [Licensing and credits](NOTICE.md) records upstream provenance and the license boundaries.

Original application code is licensed under [GPL-3.0-only](LICENSE). The separate kernel driver retains [GPL-2.0-or-later](driver/COPYING).
