# Roboparty/roboparty_ego

The `roboparty-ego` arm64 package contains the RPE1-2 SDK and examples in
`/opt/roboparty/ego/sdk`, `ego-cli`, pkg-config metadata, USB configuration
and `/usr/lib/udev/rules.d/90-roboparty-ego.rules`. It replaces the old
SDK, tools and udev packages. Ubuntu 20.04, 22.04 and 24.04 are built in CI.
On amd64 only the mock backend and unit tests are built.

- **Persistent state**: `/var/lib/roboparty/ego/` (`last_sn.json`, `ota.log` rotated to 10 entries, rollback records) is preserved across install/upgrade/downgrade/remove.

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
- The default output is `ci-debs/`. Install from the repository root:

```bash
version=$(dpkg-parsechangelog -S Version)
sudo apt-get install "./ci-debs/roboparty-ego_${version}_arm64.deb"
ego-cli version --json
```

On a version tag, CI publishes the Noble package to GitHub Releases for
Robo_OS APT sync only if `ALLOW_PUBLIC_SDK_REDIST=true` and the written
approval reference `EGO_SW_04_APPROVAL_REF` is set.
