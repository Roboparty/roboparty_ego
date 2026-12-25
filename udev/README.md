# EGO / Orbbec udev Rules (`udev/`)

## Provenance & Integrity (`REQ-EGO-SW-UDEV-01` / `RL-11`)

- File installed at runtime: `/lib/udev/rules.d/90-roboparty-ego.rules` (packaged by `roboparty-ego-udev`).
- Copied **byte-for-byte verbatim** from the locked V1.0 vendor archive `vendor/ego-sdk/OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz` (`shared/99-obsensor-libusb.rules`), ensuring `diff -u` against the V1.0 vendor tarball is **empty (0 bytes)**:
  - SHA256: `d16d3dfc56d1c3eac5b0d3e667685af1c5b85448c027391f6c10db3ed0431730`
- Key EGO VID/PID entries preserved untouched:
  - `2bc5:1201` -> `Ego` (RPE1-2 target device)
  - `1b20:0300` -> SigmaStar ROM recovery mode (yellow LED)
  - `1b20:0301` -> SigmaStar U-Boot recovery mode (yellow LED)
- **Redline (`RL-11`)**: Never hand-edit VID/PID entries. `scripts/input_check.sh` continuously enforces zero-byte diff between `udev/90-roboparty-ego.rules` and `shared/99-obsensor-libusb.rules` inside the locked V1.0 vendor tarball.
- **V1.x note (`EGO-SW-05`)**: Upstream `OrbbecSDK_v2-EGO` `v2.10.6-EGO-20261019` (`sha256: 58c46b39944d7708566c37a9ab8e76078c48f9d7619dda89af8f0b6d1593dc65`) adds 7 entries (`2bc5:1202` Umi, `1203` Wrist, `1204` Ego_Pro, `1211` Ego_Pro_EC130, `1207` EGO-D3B, `2207:350e`, `2207:110f`). When upgrading the locked vendor SDK to `2.10.6` in V1.x, update both the tarball and `90-roboparty-ego.rules` verbatim together.
