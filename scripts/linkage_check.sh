#!/usr/bin/env bash
# Stage 4 post-package verification: linkage, single-package layout, and no static libusb (RL-03 / RL-09 / RL-24).
set -euo pipefail

DEB_DIR="${1:-..}"
FAILURES=0

fail() {
    echo "FAIL: $*" >&2
    FAILURES=$((FAILURES + 1))
}

# 1. RL-03: Zero amd64/x86_64 .deb packages allowed.
if find "${DEB_DIR}" -maxdepth 1 -type f \( -name 'roboparty-ego*_amd64.deb' -o -name 'roboparty-ego*_x86_64.deb' \) | grep -q .; then
    fail "RL-03 violation: amd64/x86_64 .deb package detected in ${DEB_DIR}"
fi

shopt -s nullglob
debs=("${DEB_DIR}"/roboparty-ego*.deb)
if [[ ${#debs[@]} != 1 || ${debs[0]} != */roboparty-ego_*_arm64.deb ]]; then
    echo "Expected exactly one unified arm64 package" >&2
    exit 1
fi
deb=${debs[0]}
[[ $(dpkg-deb -f "$deb" Package) == roboparty-ego ]]
[[ $(dpkg-deb -f "$deb" Architecture) == arm64 ]]
deps=$(dpkg-deb -f "$deb" Depends)
for dep in libusb-1.0-0 libudev1 libstdc++6 udev; do
    grep -Fqx "$dep" < <(tr ',' '\n' <<< "$deps" | awk '{print $1}') || fail "Missing dependency: $dep"
done
files=$(dpkg-deb -c "$deb")
for req_path in \
    './opt/roboparty/ego/sdk/lib/libroboparty_ego_sdk.so' \
    './opt/roboparty/ego/sdk/lib/libOrbbecSDK.so.2.9.0' \
    './usr/lib/udev/rules.d/90-roboparty-ego.rules' \
    './etc/roboparty/ego/orbbec_sdk_usb_only.xml' \
    './usr/bin/ego-cli' \
    '/pkgconfig/roboparty-ego.pc' \
    './etc/profile.d/roboparty-ego.sh' \
    './etc/environment.d/90-roboparty-ego.conf' \
    './etc/ld.so.conf.d/roboparty-ego.conf'; do
    if ! grep -Fq "${req_path}" <<< "${files}"; then
        fail "RL-24 violation: roboparty-ego missing '${req_path}'"
    fi
done

# 4. RL-09 (V1.0 Decision A): Inspect ELF binaries to confirm zero statically embedded libusb
#    in all RoboParty-built artifacts and non-exempt libraries. Per stakeholder Decision A (2026-12-25),
#    RL-08 requires shipping upstream prebuilt libOrbbecSDK.so.2.9.0 verbatim in V1.0; static libusb
#    removal from OrbbecSDK itself is deferred to V1.x source builds.
TMP_EXTRACT="$(mktemp -d)"
trap 'rm -rf "${TMP_EXTRACT}"' EXIT
dpkg-deb -x "$deb" "$TMP_EXTRACT"

CHECKED_ROBOPARTY_ELFS=0

check_no_static_libusb() {
    local bin_path="$1"
    local base_name nm_out readelf_out
    base_name="$(basename "${bin_path}")"
    if [ "${base_name}" = "libOrbbecSDK.so.2.9.0" ]; then
        echo "INFO: RL-08/RL-09 V1.0 Decision A exemption applied to locked verbatim vendor binary: ${base_name} (tracked for V1.x source build)"
        return 0
    fi
    if [ "${base_name}" = "ego-cli" ] || grep -Eq '^libroboparty_ego_sdk\.so' <<< "${base_name}"; then
        CHECKED_ROBOPARTY_ELFS=$((CHECKED_ROBOPARTY_ELFS + 1))
    fi
    if command -v nm >/dev/null 2>&1; then
        nm_out="$(nm -D --defined-only "${bin_path}" 2>/dev/null || true)"
        if grep -Eq '[[:space:]][TtWw][[:space:]]+libusb_' <<< "${nm_out}"; then
            fail "RL-09 violation: statically defined libusb_* symbol found in ${bin_path}"
        fi
    fi
    if command -v readelf >/dev/null 2>&1; then
        readelf_out="$(readelf -sW "${bin_path}" 2>/dev/null || true)"
        if grep -Eq 'FUNC[[:space:]]+GLOBAL[[:space:]]+DEFAULT[[:space:]]+[0-9]+[[:space:]]+libusb_' <<< "${readelf_out}"; then
            fail "RL-09 violation: embedded libusb_* function definition in ${bin_path}"
        fi
    fi
}

while IFS= read -r -d '' elf; do
    check_no_static_libusb "${elf}"
done < <(find "${TMP_EXTRACT}" -type f \( -name '*.so*' -o -name 'ego-cli' \) -print0)

if [ "${CHECKED_ROBOPARTY_ELFS}" -lt 2 ]; then
    fail "RL-09 check incomplete: expected >=2 RoboParty ELF targets (libroboparty_ego_sdk.so* & ego-cli), checked ${CHECKED_ROBOPARTY_ELFS}"
fi

if [ "${FAILURES}" -gt 0 ]; then
    echo "linkage_check failed with ${FAILURES} error(s)" >&2
    exit 1
fi

echo "PASS: linkage_check verified single-package arm64 layout, dependencies, and zero static libusb in RoboParty binaries (V1.0 Decision A)"
