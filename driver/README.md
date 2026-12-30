# Optional FF2 monitoring driver

This directory contains a separate Linux DKMS module derived from [Albert Tang’s gigabyte-laptop-wmi](https://github.com/tangalbert919/gigabyte-laptop-wmi/blob/0fe01a8b836122b75479a0e20d579e7414be61b5/aorus-laptop.c). The driver is licensed under [GPL-2.0-or-later](COPYING).

## Supported configuration

The module checks the GIGABYTE AORUS 16X ASG, FF2 firmware, BIOS date 2026-01-29, EC release 3.8 and the expected WMI device. The [loader](verify-sensors.py) also checks the ACPI table digest, module location, signature, release and exposed files. It refuses to load alongside the conflicting laptop module. Its automatic loading path is limited to recognized main CachyOS kernels. LTS compilation is a separate compatibility check.

The monitoring interface provides tachometers, a raw PWM channel, controller status and an explicit snapshot query. Only two fan channels are used in the charts. The second PWM method is intentionally absent because the corresponding firmware method can alter fan-related state. The module has no fan mode, curve, charging or GPU control endpoint.

A snapshot requests indexed firmware reads. Desk compares two observations and surrounding status. A successful read does not establish a safe hardware write or recovery protocol.

## Build without installing

From the repository root, run

```sh
bash tests/build-driver.sh
```

Install matching kernel headers and the toolchain for the kernel first. The check selects LLVM for Clang-built kernels. It builds in temporary directories, checks all [PKGBUILD](PKGBUILD) input hashes and leaves the running system alone.

## Deployment boundary

Desktop setup skips the driver. This source package is intended for experienced administrators on matching hardware. Review [the module](aorus_desk_sensors.c), [DKMS registration](dkms.conf), [service](aorus-desk-sensors.service) and loader before deployment. DKMS registration can trigger kernel package hooks.

The loader expects a locally signed artifact and the administrator's corresponding public certificate at `/etc/aorus-desk/sensor-cert.der`. It checks root ownership and rejects group or world write access. No certificate, private key or prebuilt module is distributed. Loader verification is separate from kernel trust and Secure Boot enforcement. Do not bypass identity or signature checks to support a different BIOS.

The dashboard, offline editor and synthetic workload examples remain usable without this module.
