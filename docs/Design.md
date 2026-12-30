# Design and testing

## One sample across views

[telemetry.py](../telemetry.py) emits one JSON response per request. A persistent process avoids starting an interpreter on each refresh. [Cooling](../cooling.h) passes the same reading to [Overview](../overview.h), [workload comparison](../power_stats.h) and the [curve monitor](../curve_review.h). The dashboard can request updates every 0.2, 0.5, 1, 2 or 5 seconds. The initial setting is one second.

Installed, reserved, used and available RAM come from one snapshot. The display rounds components together so their visible values add up. A missing firmware inventory leaves the affected fields empty. CPU load, disk rates and thermal limiting require consecutive valid observations. Gaps interrupt the comparison instead of counting sleep time as measured activity.

Slower sensors have independent timestamps. A faster display refresh cannot force a new SMART query or firmware snapshot. The GPU indicator uses PCI runtime status. An idle fan can report zero RPM, while a failed read produces a missing value.

## Power sessions

The [policy model](../power_plan.h) represents every logical CPU ceiling and energy preference. Sibling threads on each P-core must agree. The [layout check](../power_topology.h) identifies the protected pairs from their factory frequency bins. CPU indices can differ across machines.

The [helper](../power.cpp) opens the expected policy descriptors and drops elevated privileges before accepting session commands. The [session state machine](../power_session.h) checks initial conditions, applies decreases before increases and verifies readback. Sprint and Max require timers. Disconnection, expiry and explicit stop trigger restoration attempts. A conflicting external write can prevent restoration. The helper reports a failed return instead of overwriting an unrelated change.

Workload rows accumulate time-weighted readings. A profile change starts a new interval. Each optional metric tracks its own coverage. The combined row includes only complete intervals. A trial records its effective limits with its statistics so the same task can be compared under different presets.

## Offline curves

A verified FF2 snapshot contains 15 indexed raw points. The editor checks the ordering of both temperature and duty, consistency of packed words and constraints on the upper-temperature region. Each locked profile is a separate revision. A checksum detects accidental changes but does not authenticate the author.

The GCC-compatible format uses seven distinct anchors and repeats the final point through the remaining slots. Each editable document carries its own reset curve. Older edited files without the source anchors need their original reference. No Windows application or personal curve is bundled.

The [transition analysis](../curve_audit.h) examines combinations of old and proposed points. Two ordered endpoints can still require an invalid intermediate state. The [rehearsal](../rehearsal.h) simulates interruptions and recovery using memory only. Neither simulation nor a successful replay demonstrates that a firmware update would be safe. A local DKMS artifact is never automatically treated as an audited build.

## Reproducing the checks

```sh
bash tests/run.sh
bash tests/build-driver.sh
```

The first command builds a temporary copy and runs the following checks.

- Python fixtures cover telemetry, drive matching, idle guards, reconnects, sampling intervals, alternate device paths and installation behavior.
- CPU tests use a memory backend and a temporary policy tree. They exercise invalid layouts, conflicting settings, timeouts, readback delays, partial writes and rollback.
- Generated snapshots and workloads exercise offline commands, invalid input, profile history, integrity checks, timing gaps and replay.
- Qt tests use the offscreen backend in two themes. A live Linux telemetry smoke test reads available sensors. Controls use fixtures. No system service is installed.

The second command is optional. It checks the package manifest and builds temporary modules against installed CachyOS headers. It does not sign, install or load modules.

Physical coverage is limited to the supported ASG configuration. Other models are covered by simulated identities and sensor files. Keep hardware access disabled for additional boards until each interface has independent evidence.

## Source and data boundaries

The user installation contains only the executable, interactive helpers, readers, icons and generated examples. Administrative templates and kernel source remain in the project. Build artifacts, recordings, local preferences, curve libraries and firmware snapshots are excluded from normal Git staging.

Exported files may contain timestamps, hardware descriptions, configuration values, profile names or session identifiers. Inspect exports before sharing them. For a bug report, start with the app version, a reproducible sequence and the minimum relevant sensor values.
