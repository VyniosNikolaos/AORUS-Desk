<!-- SPDX-License-Identifier: GPL-3.0-only -->
# AORUS Desk 4.5.1 on Arch and CachyOS

## Build and verify locally

Use an unprivileged account with base-devel, Python, Qt 6 Base and SVG, desktop-file-utils, Clang, bpf, libbpf, DKMS, OpenSSL, kmod, systemd and zstd installed. Run the following from the source directory. Use a new destination each time.

```sh
bash tests/run.sh
bash tools/build_packages.sh "$HOME/desk-build-4.5.1"
cd "$HOME/desk-build-4.5.1"
sha256sum -c SHA256SUMS
```

The script stages an explicit list of source files. It builds three split packages and the separate DKMS package. It runs reader tests, checks the policy, launches the extracted desktop binary with `--version` and verifies the four archives under a temporary root. The source hash checks consistency of the local build input. The packages are unsigned. Arch build metadata can identify the build machine or installed packages. Keep local outputs private.

## Choose components

Use your package manager to review local packages and dependencies. Install the desktop package by itself for monitoring, history and offline editing. Add the monitoring package for service management. The following example installs those two local archives after reviewing them.

```sh
sudo pacman -U ./aorus-desk-4.5.1-1-x86_64.pkg.tar.zst ./aorus-desk-monitoring-4.5.1-1-x86_64.pkg.tar.zst
```

The optional storage package adds the supported WD reader and needs smartmontools. Packages do not enroll drives or start readers on first install. Leave the separate DKMS package alone unless you have checked the hardware, matching kernel headers, local signing configuration and the driver instructions. Installing DKMS packages can trigger kernel build hooks.

Start Desk and open **Components**. Choose an action, check individual rows and confirm the list. One administrator authentication covers the selected batch. An active desktop authorization agent and a private primary group matching your account are required. The user interface runs unprivileged. The helper accepts fixed operations and component names. It reads its payload from system-owned files. No user-supplied scripts, unit paths or device paths are accepted.

| Reader | What runs | Coverage and limits |
|---|---|---|
| CPU performance limits | Fixed CPU 0 MSR reader | Reviewed Intel model and existing MSR device required. Sampling can miss transient events. |
| Extended energy | Read-only systemd file descriptors | Package energy is required. PSys below package is flagged as partial. |
| Application IP totals | Linux BPF accounting on this user's systemd subtree | IP byte totals per group. No packet contents. Other users, system services and some shared groups are outside the attribution boundary. |
| DDR5 | Linux hwmon or fallback service | The fallback is restricted to the verified board and two recognized unbound thermometers. |
| External WD drives | Temperature-only SMART helper | Two matching WD60NDZW-11C8XS0 devices on 1058:2621 bridges, SMART enabled, each with a distinct simple volume label. The reader needs disk group membership and raw I/O restricted by a two-device allowlist. It skips idle drives. |
| Fan tachometers | Separate signed monitoring driver | AORUS 16X ASG, FF2, matching EC and ACPI table on the reviewed kernel. Starting it can leave a module loaded until reboot. No curves or power changes. |

The network reader starts with the user manager. Other managed readers start at boot when enabled. **Test live samples** verifies the service and sample permissions. HDD testing accepts a recent reading within its own polling interval, including a safe idle state. **Test local IP** is a separate, optional user-level loopback check. The desktop inventory polls only while the dialog is open.

## Update, repair or remove

- **External** indicates existing readers outside this manager. They remain protected. Do not remove or replace a working standalone deployment just to change this label.
- Package upgrades compare the version, package release and source fingerprints for each registered reader. Locally modified files, different owners, changed disk identities and unexpected overrides block updates. If hardware or a login session is missing, retry **Update** once available. Disabled readers stay stopped.
- **Repair** restores missing managed files. **Remove** stops and removes the selected managed service, executable and ownership record. Preferences and saved work remain. Use this before uninstalling a helper package. Pacman owns the templates, while the manager owns activated copies.
- If a service check fails, the manager attempts to restore its previous files, running state and startup setting. Other successes stand. Review **Diagnostics** and the system journal when a rollback is incomplete. An interrupted change leaves a private recovery record with the previous files, permissions, startup choice and expected file hashes. Select **Recover interrupted change** to verify and restore it. Existing overrides, a different owner or changed files require manual review. A failed verification remains pending until systemd can confirm the result. The driver uses its separate signed loader.
- An idle or low-power WD drive is healthy. Temperatures expire after the selected interval plus 15 seconds. **Partial** indicates a missing channel, stale data, an error or an unknown state. A missing systemd reply is **Unverified**. Fresh samples alone do not prove the service is running.
- A repaired reader with a missing unit uses its saved startup preference. When an older record lacks that choice, Desk asks whether to enable it. Cancel leaves it untouched.
- Native builds keep profiles, drafts and snapshots under `$XDG_DATA_HOME/aorus-desk-native` (default `$HOME/.local/share/aorus-desk-native`). Existing desktop preferences remain in their normal config location. A user-installed launcher may take precedence. Close other instances before manually switching builds.

## Release gate

Before public distribution, run the suite on both variants, review the complete public tree and inspect package metadata in a clean build environment. Verify fresh install, authorization cancellation, live activation, suspend and resume, upgrade failure, removal and reboot on a disposable compatible system. Archive extraction and simulated service tests cannot verify those host-level behaviors.
