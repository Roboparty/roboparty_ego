# Vendored OrbbecSDK (`vendor/ego-sdk/`)

- **Locked archive**: `OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz` (Ubuntu `arm64`, SHA256 pinned in `SHA256SUMS`).
- **Build policy**: Local builds, Debian packaging (`debian/rules`), and CI consume only this vendored archive; cross-repository fetching is disabled.
- **Installed layout**: Extracted verbatim into `/opt/roboparty/ego/sdk` (`include/`, `lib/`, `bin/`, `examples/`, `shared/`, `setup.sh`).
- **Verification**: Run `./scripts/input_check.sh` from the repository root to verify SHA256, directory layout, and verbatim udev rules.
