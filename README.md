# AORUS Desk - Public

<img src="aorus-desk.svg" width="64" alt="AORUS Desk monitor icon">

A Linux dashboard for the **AORUS 16X (2024)**. Compare CPU temperatures with actual fan speeds, inspect a spike across charts and replay a workload against an offline fan curve.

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

Open **AORUS Desk** from the application menu. Setup builds locally, adds a desktop entry and keeps the application under your user data directory. It leaves system services, kernel modules, fan settings and CPU policies alone.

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
