# Vendor EGO SDK Input Directory (`vendor/ego-sdk/`)

## Locked V1.0 Vendor Archive (`REQ-EGO-SW-ENUM-01` / `RL-08` / `T04`)

1. **Exact V1.0 input tarball (locked and verified)**:
   - File: `OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz` (9.5 MB)
   - Authoritative source: `Roboparty/rp1_deploy_wbc` (branch `dexhand`, commit `cd97f9fdb58db0c24c79023cfccd50b36d677d1e`), path `src/capture_recorder/vendor/ego-sdk/`
   - Verified SHA256 (matching `src/capture_recorder/scripts/sdk_manifest.json` `aarch64`):
     `dcb17ed110d02d4aba09c5494273b26693def39c331c7b8bd9b313b18bdefadc`
2. **Zero cross-repository fetch**:
   - Local builds, Debian packaging (`debian/rules`), and GitHub CI (`input-check` / `build` / `package`) MUST ONLY read this local `vendor/ego-sdk/` directory.
   - Cross-repo `git clone`, `curl`, or `wget` against private repos or upstream `OrbbecSDK_v2` / `2.10.6` is strictly forbidden in V1.0 builds.
3. **Preserved directory layout**:
   - After installation into `/opt/roboparty/ego/sdk`, the original vendor directory tree is preserved verbatim (satisfying both `REQ-EGO-SW-ENUM-01` and `rp1_deploy_wbc` `setup_sdk.py::validate_sdk` / `find_package(OrbbecSDK CONFIG)`):
     - `include/` (`include/libobsensor/ObSensor.hpp`, ...)
     - `lib/` (`libOrbbecSDK.so*`, `OrbbecSDKConfig.cmake`, `OrbbecSDKConfig.xml`, `extensions/`)
     - `bin/` (`ob_benchmark`, `ob_multi_devices_firmware_update`, `ob_timestamp_tracker`)
     - `examples/`
     - `shared/` (`99-obsensor-libusb.rules`, `install_udev_rules.sh`, `OrbbecSDKConfig.xml`, `OrbbecSDKConfig.md`)
     - `setup.sh`, `build_examples.sh`
4. **Verification (`T04`)**:
   - Run `../scripts/input_check.sh` to verify SHA256, archive layout, and zero-byte diff against `udev/90-roboparty-ego.rules`.
5. **V1.x reference (not part of V1.0 build)**:
   - Upstream `https://github.com/orbbec/OrbbecSDK_v2-EGO` (`v2.10.6-EGO-20261019`, MIT) is referenced for compile-time compatibility (`DataAcquisitionDevice` API) and future V1.x evaluation (`EGO-SW-05`), and is NOT pulled into V1.0 builds.
