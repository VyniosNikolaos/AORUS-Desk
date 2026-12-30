# Compatibility and setup

Run `./setup.sh --check` in the checkout to check dependencies and read the model and firmware identifiers. The report shows only the recognized model or a generic description. The application opens on Overview.

## User installation

Desk uses `$XDG_DATA_HOME/aorus-desk`, normally `~/.local/share/aorus-desk`. The launcher is in the corresponding `applications` directory. Python scripts, icons and generated examples travel with the executable. Moving the source checkout after installation is fine.

Close Desk before updating. Running `./setup.sh --install` again refreshes the managed files and keeps saved profiles. Setup stops if it finds an unrelated launcher or an unmanaged runtime directory. Close other instances before trying a checkout because Desk routes launch requests to the running instance.

To uninstall, first back up the runtime folder if you want to keep profiles, drafts, examples or snapshots. Remove the user launcher and managed runtime directory. Qt monitoring preferences are stored separately under the user's configuration directory. Optional system services have an independent lifecycle.

## Hardware coverage

The [2024 specifications](https://www.gigabyte.com/us/Laptop/AORUS-16X--2024/sp) include i9 and i7 variants. Monitoring reads Linux interfaces and discovers the NVIDIA display controller, battery and AC adapter. Missing sensors display a dash. Model-specific controls require GIGABYTE, AORUS 16X ASG, FF2 dated 2026-01-29 and EC release 3.8. Each component has additional checks.

| Feature | Requirements and behavior |
|---|---|
| Overview, charts and tray | Linux procfs, sysfs and available hwmon sensors. The tray also needs a desktop tray host. |
| SSD health | Python D-Bus and UDisks2 with NVMe SMART support. The reader associates drives with partitions and can fall back to the NVMe subsystem identifier. |
| Fan RPM and snapshots | Matching [FF2 driver](../driver/README.md). Offline examples work without it. |
| Power control | 32 online CPUs, paired P-core threads, verified boost bins and base frequencies, active Intel P-state, powersave governor, turbo enabled, 800 MHz minimums and the expected AC adapter. |
| Lighting | Matching keyboard and exterior HID controllers. The helper checks physical interfaces and descriptors before accepting commands. Preview is available without a connection. |
| CPU energy | Intel package counter access or the optional energy service. A separate DRAM counter is optional. |
| RAM temperature | Exposed SPD5118 hwmon sensors or the optional reader for the verified I²C layout. |
| External HDD temperature | Optional two-drive reader for the explicit WD model and USB bridge in [hdd_reader.py](../hdd_reader.py). Other drives retain normal I/O monitoring. |

## Power and lighting

Installing the desktop creates no automatic power policy. Clicking a preset previews it. Authorized actions require `pkexec` and a desktop authorization agent. Run `./aorus-power --check` from the built directory for a read-only policy check.

The CPU backend detects the two 5.8 GHz P-core pairs from their factory ratings. It requires a 2.2 GHz or lower ceiling on these pairs before accepting a session. The remaining P-cores and E-cores must match the supported layout. Missing or inconsistent ratings disable control. A profile cannot silently override an unrelated stricter limit.

The optional [base-cap unit](../aorus-base-cap.service) lowers the protected ceilings on boot or resume. The separate [power service](../aorus-power-defaults.service) and [udev rule](../91-aorus-power-defaults.rules) select AC and battery presets. Both services **change settings** if installed and activated. They require explicit administrator deployment. Review them first, including existing power management tools. The public defaults are Comfort on AC and Quiet on battery. Configure the two non-timed slots in [power_default.h](../power_default.h) and rebuild the GUI and helpers together.

Lighting connects with separate authorization. Changes require an explicit Apply action. The app does not promise to restore prior lighting on exit.

## Optional monitoring templates

After building, generate local templates for inspection with

```sh
python3 -IB tools/prepare_local.py build/local
```

The destination must be new. Select an existing restricted group with `--group` when the primary group is shared with other users. To include optional external temperature templates, use a separate output directory and two distinct local volume labels.

```sh
python3 -IB tools/prepare_local.py build/with-disks --drive-labels Data1 Data2
```

The examples use placeholder labels. Replace them with labels for matching hardware. The rendered reader maps them to **Disk A** and **Disk B**. It checks the device identity, attachment sequence and power state, skips idle drives and only queries pinned devices. Polling choices are 10, 30 and 60 seconds, independent of the dashboard rate. The default is 30 seconds.

These commands only render local files. The service templates and administrative scripts are provided for review and manual deployment on matching hardware. The HDD installer supports fresh deployments only. Do not publish rendered units, local labels, device links or signing material.

## Common questions

- **No RPM readings** — Check Cooling → Diagnostics → Fan driver. A missing driver or unsupported BIOS leaves the fields empty. Keep the firmware checks in place.
- **No GPU temperature** — The GPU field reports the PCI runtime state. Desk avoids starting a graphics workload to query a sleeping GPU.
- **HDD interval disabled** — The optional reader and its group-writable interval file are required. The dashboard refresh still works.
- **Power unavailable** — See the read-only check above. Use the normal system controls on unverified hardware.
- **No desktop icon** — Check Qt SVG support and rerun user setup from your desktop account.
