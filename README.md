# Roboparty/roboparty_ego

Host-side SDK wrapper, udev rules, unified `ego-cli` management tool, four-package Debian packaging, and seven-stage CI/CD pipeline for the **RP1.3 EGO Data Acquisition Head (RPE1-2)**.

## Scope & Architecture

- **Target platform**: Ubuntu 20.04 / 22.04 (`arm64`) — RDK X5, Jetson Orin NX, RK3588. (`amd64` is used strictly for build + CLI/SDK unit tests and is never packaged or published.)
- **Four-package Debian split** (version format `<upstream>-<rev>`, e.g., `2.9.0-1`):
  - `roboparty-ego-sdk` -> `/opt/roboparty/ego/sdk` (dynamically linked against system `libusb-1.0-0`, `libudev1`, `libstdc++6`)
  - `roboparty-ego-udev` -> `/lib/udev/rules.d/90-roboparty-ego.rules` (verbatim vendor rules, non-root access)
  - `roboparty-ego-tools` -> `/usr/bin/ego-cli`, `roboparty-ego.pc`, `/etc/profile.d/roboparty-ego.sh`, `/etc/environment.d/90-roboparty-ego.conf`, `/etc/ld.so.conf.d/roboparty-ego.conf`
  - `roboparty-ego` -> metapackage locking all three packages to identical `${binary:Version}`
- **Persistent state**: `/var/lib/roboparty/ego/` (`last_sn.json`, `ota.log` rotated to 10 entries, rollback records) is preserved across install/upgrade/downgrade/remove.

## Repository Layout

```text
roboparty_ego/
├── CMakeLists.txt
├── include/roboparty/ego/     # Public C++17 SDK headers (zero-copy FrameView, OTA, MCAP meta)
├── src/sdk/                   # OrbbecSdkBackend (sole device channel), MockBackend, EgoSdk, OTA, MCAP
├── src/cli/main.cpp           # ego-cli <sn|version|ota|diag> [--json] [--quiet]
├── examples/                  # pkg-config smoke check example
├── udev/                      # Verbatim vendor udev rules (non-root USB access)
├── packaging/                 # profile.d, environment.d, ld.so.conf.d, pkg-config, ego-cli(1) manpage, apt/, USB-only XML
├── debian/                    # Four-package control/rules/changelog & idempotent maintainer scripts
├── scripts/                   # CI/CD gate scripts (lint, input-check, build_deb, linkage, smoke, device, apt)
├── vendor/ego-sdk/            # Locked V1.0 vendor tar drop-in & SHA256SUMS (zero cross-repo fetch)
├── .github/workflows/ci.yml   # ARM64 Ubuntu 20.04/22.04/24.04, debian:12-slim, optional amd64
└── tests/                     # C++ unit tests + Python static/packaging/redline verifier
```

## Build & Test (Developer Host)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
python3 tests/verify_packaging.py
```

## ARM64 Debian Packaging & Operations

- Place the locked V1.0 vendor tarball into `vendor/ego-sdk/` and verify `vendor/ego-sdk/SHA256SUMS`.
- Run `./scripts/lint_check.sh`, `./scripts/input_check.sh`, and `./scripts/build_deb.sh` on an `arm64` host/container.
- Ubuntu 24.04 (RoboOS Noble) is included in build, packaging and install checks only. APT publication targets remain Ubuntu 20.04 and 22.04.
- The default output is `ci-debs/`. Install the four packages for the current `debian/changelog` version from the repository root:

```bash
version=$(dpkg-parsechangelog -S Version)
sudo apt-get install ./ci-debs/roboparty-ego{,-sdk,-tools,-udev}_"${version}"_arm64.deb
ego-cli version --json
```
