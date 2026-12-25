# Roboparty/roboparty_ego

The `roboparty-ego` arm64 package contains the RPE1-2 SDK in
`/usr/lib/ego`, `ego-cli`, pkg-config metadata, `/etc/ego/ego.xml`
and `/etc/udev/rules.d/90-ego.rules`. It replaces the old
SDK, tools and udev packages. `build-deb.yml` builds directly on the self-hosted Ubuntu 24.04 arm64 runner.
On amd64 only the mock backend and unit tests are built.

- **Persistent state**: `/var/lib/ego/` holds `last_sn.json`, `ota.log` and rollback records.

## Build & Test (Developer Host)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure -V
```

## ARM64 Debian Packaging & Operations

- Place the locked V1.0 vendor tarball into `thirdparty/ego-sdk/` and verify `thirdparty/ego-sdk/SHA256SUMS`.
- Run `./scripts/build_deb.sh` on an `arm64` host.
- The default output is `ci-debs/`. Install from the repository root:

```bash
version=$(dpkg-parsechangelog -S Version)
sudo apt-get install "./ci-debs/roboparty-ego_${version}_arm64.deb"
ego-cli version --json
```

On a version tag, CI publishes the Noble package to GitHub Releases for
Robo_OS APT sync only if `ALLOW_PUBLIC_SDK_REDIST=true` and the written
approval reference `EGO_SW_04_APPROVAL_REF` is set.
