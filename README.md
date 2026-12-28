[中文版](README_cn.md) | [English](README.md)

# Roboparty/roboparty_ego

The `roboparty-ego` arm64 package contains the RPE1-2 SDK in
`/usr/lib/ego`, `ego-cli`, pkg-config metadata, `/etc/ego/ego.xml`
and `/etc/udev/rules.d/90-ego.rules`. It replaces the old
SDK, tools and udev packages. `build-deb.yml` builds directly on the self-hosted Ubuntu 24.04 arm64 runner.
On amd64 the CLI uses the mock backend.

- **Persistent state**: `/var/lib/ego/` holds `last_sn.json`, `ota.log` and rollback records.

## Build (Developer Host)

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## ARM64 Debian Packaging & Operations

- Keep the locked V1.0 vendor tarball in `thirdparty/ego-sdk/` and verify `thirdparty/ego-sdk/SHA256SUMS` (following the vendoring policy of `Roboparty/rp1_deploy_wbc` `dexhand:src/capture_recorder/vendor/ego-sdk`).
- Run `./scripts/build_deb.sh` on an `arm64` host.
- The default output is `ci-debs/`. Install from the repository root:

```bash
version=$(dpkg-parsechangelog -S Version)
sudo apt-get install "./ci-debs/roboparty-ego_${version}_arm64.deb"
ego-cli version --json
```

On a `v<version>` tag matching `debian/changelog`, CI verifies version consistency,
runs security and compliance checks, builds the Ubuntu Noble `arm64` `.deb` package,
uploads it as a workflow artifact, and publishes it through the standard GitHub Release flow.

## License & Third-Party Software

- This repository is licensed under the **GNU General Public License v3.0** (see [LICENSE](LICENSE)).
- Bundled vendor SDK archive under [thirdparty/ego-sdk/](thirdparty/ego-sdk/README.md) originates from [OrbbecSDK_v2](https://github.com/orbbec/OrbbecSDK_v2) (Copyright (c) Orbbec Inc., MIT License). The vendor SDK remains governed by the license terms included in its archive; the project's GPL-3.0 license does not supersede vendor SDK terms.
