# Licensing and provenance

The original AORUS Desk application, user-space helpers, tests, icons and documentation in this repository are distributed under the **GNU General Public License, version 3 only** ([GPL-3.0-only](LICENSE)). The standard license text includes examples of other licensing choices. The grant for this project applies to version 3 only.

The optional [sensor driver package](driver/README.md) is separately licensed under **GPL-2.0-or-later**. Its [license text](driver/COPYING), original copyright notice and SPDX identifier are retained.

- Upstream source is [gigabyte-laptop-wmi, aorus-laptop.c](https://github.com/tangalbert919/gigabyte-laptop-wmi/blob/0fe01a8b836122b75479a0e20d579e7414be61b5/aorus-laptop.c), copyright 2023 Albert Tang.
- Desk limits that interface to the reviewed FF2 model, removes control methods, serializes observations and provides monitoring and snapshot endpoints.
- The [driver package manifest](driver/PKGBUILD) records hashes for the distributed module and packaging files.

Qt 6, Python, the Linux kernel, D-Bus, UDisks2, smartmontools and other dependencies are supplied separately by the operating system. See [Qt licensing](https://doc.qt.io/qt-6/licensing.html) for the toolkit's terms. No Qt binaries, firmware, vendor applications, registry exports or signing keys are included.

The lighting implementation uses the Linux [hidraw interface](https://docs.kernel.org/hid/hidraw.html). [Public controller protocol notes](https://github.com/pete-roman/gcc-rgb-fusion-warden/blob/main/docs/HOW-IT-WORKS.md) informed compatibility research. AORUS and GIGABYTE names identify supported products. This independent project has no vendor affiliation.
