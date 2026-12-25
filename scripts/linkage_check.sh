#!/usr/bin/env bash
# Stage 4 post-package verification: linkage, four-package layout, and no static libusb (RL-03 / RL-09 / RL-24).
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

find_deb() {
    local pkg="$1"
    find "${DEB_DIR}" -maxdepth 1 -type f -name "${pkg}_*_arm64.deb" | sort | tail -n 1
}

SDK_DEB="$(find_deb "roboparty-ego-sdk")"
UDEV_DEB="$(find_deb "roboparty-ego-udev")"
TOOLS_DEB="$(find_deb "roboparty-ego-tools")"
META_DEB="$(find_deb "roboparty-ego")"

for name_var in "roboparty-ego-sdk:${SDK_DEB}" "roboparty-ego-udev:${UDEV_DEB}" "roboparty-ego-tools:${TOOLS_DEB}" "roboparty-ego:${META_DEB}"; do
    pkg_name="${name_var%%:*}"
    pkg_path="${name_var#*:}"
    if [ -z "${pkg_path}" ] || [ ! -f "${pkg_path}" ]; then
        fail "RL-24 violation: missing expected arm64 package ${pkg_name} in ${DEB_DIR}"
    fi
done

if [ "${FAILURES}" -gt 0 ]; then
    exit 1
fi

# 2. RL-09 & RL-24: Verify Depends metadata across all four packages.
SDK_DEPS="$(dpkg-deb -f "${SDK_DEB}" Depends)"
for dep in libusb-1.0-0 libudev1 libstdc++6; do
    if ! printf '%s\n' "${SDK_DEPS}" | grep -q "${dep}"; then
        fail "RL-09 violation: roboparty-ego-sdk missing Depends '${dep}' (got: ${SDK_DEPS})"
    fi
done

UDEV_DEPS="$(dpkg-deb -f "${UDEV_DEB}" Depends)"
if ! printf '%s\n' "${UDEV_DEPS}" | grep -q "udev"; then
    fail "RL-24 violation: roboparty-ego-udev missing Depends 'udev' (got: ${UDEV_DEPS})"
fi

SDK_VER="$(dpkg-deb -f "${SDK_DEB}" Version)"
TOOLS_DEPS="$(dpkg-deb -f "${TOOLS_DEB}" Depends)"
if ! printf '%s\n' "${TOOLS_DEPS}" | grep -q "roboparty-ego-sdk (= ${SDK_VER})"; then
    fail "RL-24 violation: roboparty-ego-tools must depend on exact roboparty-ego-sdk (= ${SDK_VER}); got: ${TOOLS_DEPS}"
fi

META_DEPS="$(dpkg-deb -f "${META_DEB}" Depends)"
for dep_pkg in roboparty-ego-sdk roboparty-ego-udev roboparty-ego-tools; do
    if ! printf '%s\n' "${META_DEPS}" | grep -q "${dep_pkg} (= ${SDK_VER})"; then
        fail "RL-24 violation: roboparty-ego metapackage missing exact dep '${dep_pkg} (= ${SDK_VER})'; got: ${META_DEPS}"
    fi
done

# 3. RL-24: Verify exact installed file placement.
SDK_FILES="$(dpkg-deb -c "${SDK_DEB}")"
if ! grep -Fq './opt/roboparty/ego/sdk/lib/libroboparty_ego_sdk.so' <<< "${SDK_FILES}"; then
    fail "RL-24 violation: roboparty-ego-sdk missing /opt/roboparty/ego/sdk/lib/libroboparty_ego_sdk.so"
fi

UDEV_FILES="$(dpkg-deb -c "${UDEV_DEB}")"
if ! grep -Fq './lib/udev/rules.d/90-roboparty-ego.rules' <<< "${UDEV_FILES}"; then
    fail "RL-11/RL-24 violation: roboparty-ego-udev missing /lib/udev/rules.d/90-roboparty-ego.rules"
fi

TOOLS_FILES="$(dpkg-deb -c "${TOOLS_DEB}")"
for req_path in \
    './usr/bin/ego-cli' \
    '/pkgconfig/roboparty-ego.pc' \
    './etc/profile.d/roboparty-ego.sh' \
    './etc/environment.d/90-roboparty-ego.conf' \
    './etc/ld.so.conf.d/roboparty-ego.conf'; do
    if ! grep -Fq "${req_path}" <<< "${TOOLS_FILES}"; then
        fail "RL-24 violation: roboparty-ego-tools missing '${req_path}'"
    fi
done

# 4. RL-09 (V1.0 Decision A): Inspect ELF binaries to confirm zero statically embedded libusb
#    in all RoboParty-built artifacts and non-exempt libraries. Per stakeholder Decision A (2026-12-25),
#    RL-08 requires shipping upstream prebuilt libOrbbecSDK.so.2.9.0 verbatim in V1.0; static libusb
#    removal from OrbbecSDK itself is deferred to V1.x source builds.
TMP_EXTRACT="$(mktemp -d)"
trap 'rm -rf "${TMP_EXTRACT}"' EXIT
dpkg-deb -x "${SDK_DEB}" "${TMP_EXTRACT}/sdk"
dpkg-deb -x "${TOOLS_DEB}" "${TMP_EXTRACT}/tools"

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

echo "PASS: linkage_check verified four-package arm64 layout, exact version locks, and zero static libusb in RoboParty binaries (V1.0 Decision A)"
