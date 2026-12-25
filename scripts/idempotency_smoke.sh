#!/usr/bin/env bash
# Stage 5 CI gate: install-smoke & 3x idempotency verification (T01 / T10 / RL-11 / RL-12 / RL-19 / RL-23 / RL-24 / RL-30).
set -euo pipefail

MODE="ubuntu"
DEB_DIR=""
REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

while [ $# -gt 0 ]; do
    case "$1" in
        --mode)
            MODE="${2:-}"
            shift 2
            ;;
        --deb-dir)
            DEB_DIR="${2:-}"
            shift 2
            ;;
        -h|--help)
            echo "Usage: $0 --mode <ubuntu|debian-slim> --deb-dir <dir>"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

if [ -z "${DEB_DIR}" ] || [ ! -d "${DEB_DIR}" ]; then
    echo "ERROR: --deb-dir must point to directory containing arm64 .deb packages" >&2
    exit 2
fi

UDEV_RULE="/lib/udev/rules.d/90-roboparty-ego.rules"
STATE_DIR="/var/lib/roboparty/ego"

# Validate udev rule file syntax (RL-30).
validate_udev_syntax() {
    local rule_file="$1"
    if [ ! -f "${rule_file}" ]; then
        echo "ERROR: Missing udev rule file ${rule_file}" >&2
        exit 1
    fi
    if command -v udevadm >/dev/null 2>&1 && udevadm verify --help >/dev/null 2>&1; then
        udevadm verify "${rule_file}"
    fi
    # Basic structural regex check for all active rule lines.
    if grep -Ev '^[[:space:]]*(#|$|((SUBSYSTEMS?|ATTRS?\{[^}]+\}|MODE|OWNER|GROUP|SYMLINK|TAG|ENV\{[^}]+\}|ACTION)[+:!=]="[^"]*"(,[[:space:]]*)?)+$)' "${rule_file}"; then
        echo "ERROR: Invalid syntax line detected in ${rule_file}" >&2
        exit 1
    fi
}

# Seed /var/lib/roboparty/ego sentinel files to prove RL-19 / T10 preservation.
mkdir -p "${STATE_DIR}"
printf '{"sn":"EGO-SENTINEL-0001","model":"RPE1-2","firmware":"1.2.0","read_at":"2026-12-24T00:00:00Z"}\n' > "${STATE_DIR}/last_sn.json"
printf '{"timestamp":"2026-12-24T00:00:00Z","device_sn":"EGO-SENTINEL-0001","pre_firmware":"1.1.0","post_firmware":"1.2.0","ok":true}\n' > "${STATE_DIR}/ota.log"
SENTINEL_HASH_BEFORE="$(sha256sum "${STATE_DIR}/last_sn.json" "${STATE_DIR}/ota.log")"

if [ "${MODE}" = "debian-slim" ]; then
    echo "[smoke/debian-slim] Validating udev rule syntax and 3x maintainer-script idempotency without udevd (RL-30)..."
    UDEV_DEB="$(find "${DEB_DIR}" -maxdepth 1 -name 'roboparty-ego-udev_*_arm64.deb' | sort | tail -n 1)"
    if [ -z "${UDEV_DEB}" ]; then
        echo "ERROR: Missing roboparty-ego-udev arm64 .deb in ${DEB_DIR}" >&2
        exit 1
    fi

    for i in 1 2 3; do
        echo "[smoke/debian-slim] Install pass ${i}/3..."
        dpkg -i --force-depends "${UDEV_DEB}"
        validate_udev_syntax "${UDEV_RULE}"
    done

    RULE_COUNT="$(find /lib/udev/rules.d -maxdepth 1 -name '*roboparty-ego*.rules' | wc -l)"
    if [ "${RULE_COUNT}" -ne 1 ]; then
        echo "ERROR: Expected exactly 1 udev rule file, found ${RULE_COUNT} (RL-12)" >&2
        exit 1
    fi

    dpkg -r roboparty-ego-udev
    if [ -e "${UDEV_RULE}" ]; then
        echo "ERROR: udev rule file still exists after package removal (RL-11)" >&2
        exit 1
    fi

    # Verify profile.d script 3x source idempotency.
    if [ -f "${REPO_ROOT}/packaging/roboparty-ego.sh" ]; then
        # shellcheck disable=SC1091,SC2016
        IDEM_COUNT="$(sh -c '. "$1"; . "$1"; . "$1"; printf "%s" "${LD_LIBRARY_PATH}" | tr ":" "\n" | grep -cx "/opt/roboparty/ego/sdk/lib"' _ "${REPO_ROOT}/packaging/roboparty-ego.sh")"
        if [ "${IDEM_COUNT}" -ne 1 ]; then
            echo "ERROR: LD_LIBRARY_PATH entry duplicated (${IDEM_COUNT} times) after 3x source (RL-12)" >&2
            exit 1
        fi
    fi

    SENTINEL_HASH_AFTER="$(sha256sum "${STATE_DIR}/last_sn.json" "${STATE_DIR}/ota.log")"
    if [ "${SENTINEL_HASH_BEFORE}" != "${SENTINEL_HASH_AFTER}" ]; then
        echo "ERROR: /var/lib/roboparty/ego sentinel files changed during debian-slim test (RL-19)" >&2
        exit 1
    fi

    echo "PASS: debian:12 slim device-less udev syntax & 3x idempotency check passed"
    exit 0
fi

if [ "${MODE}" != "ubuntu" ]; then
    echo "ERROR: Unsupported mode '${MODE}' (expected ubuntu or debian-slim)" >&2
    exit 2
fi

echo "[smoke/ubuntu] Installing all four arm64 packages 3 consecutive times (RL-12 / T01)..."
mapfile -t DEBS < <(find "${DEB_DIR}" -maxdepth 1 -type f -name 'roboparty-ego*_arm64.deb' | sort)
if [ "${#DEBS[@]}" -lt 4 ]; then
    echo "ERROR: Expected 4 arm64 .deb files in ${DEB_DIR}, found ${#DEBS[@]}" >&2
    exit 1
fi

for i in 1 2 3; do
    echo "[smoke/ubuntu] Install pass ${i}/3..."
    apt-get install -y --reinstall "${DEBS[@]}"
done

# 1. Verify single-copy udev rules and syntax.
validate_udev_syntax "${UDEV_RULE}"
RULE_COUNT="$(find /lib/udev/rules.d -maxdepth 1 -name '*roboparty-ego*.rules' | wc -l)"
if [ "${RULE_COUNT}" -ne 1 ]; then
    echo "ERROR: Expected exactly 1 udev rule file, found ${RULE_COUNT} (RL-12)" >&2
    exit 1
fi

# 2. Verify login shell environment + idempotency (REQ-EGO-SW-ENUM-02 / RL-12).
# shellcheck disable=SC2016
LOGIN_OUT="$(bash -lc 'source /etc/profile.d/roboparty-ego.sh; source /etc/profile.d/roboparty-ego.sh; printf "%s|%s" "${EGO_SDK_ROOT:-}" "${LD_LIBRARY_PATH:-}"')"
LOGIN_ROOT="${LOGIN_OUT%%|*}"
LOGIN_LD="${LOGIN_OUT#*|}"
if [ "${LOGIN_ROOT}" != "/opt/roboparty/ego/sdk" ]; then
    echo "ERROR: Expected EGO_SDK_ROOT=/opt/roboparty/ego/sdk in login shell, got '${LOGIN_ROOT}'" >&2
    exit 1
fi
LD_OCCURRENCES="$(printf '%s\n' "${LOGIN_LD}" | tr ':' '\n' | grep -cx '/opt/roboparty/ego/sdk/lib')"
if [ "${LD_OCCURRENCES}" -ne 1 ]; then
    echo "ERROR: Expected /opt/roboparty/ego/sdk/lib once in LD_LIBRARY_PATH, found ${LD_OCCURRENCES}" >&2
    exit 1
fi

# 3. Verify systemd environment.d and ld.so.conf.d files exist (RL-12).
grep -q '^EGO_SDK_ROOT=/opt/roboparty/ego/sdk$' /etc/environment.d/90-roboparty-ego.conf
grep -q '^/opt/roboparty/ego/sdk/lib$' /etc/ld.so.conf.d/roboparty-ego.conf
LDCONFIG_OUT="$(ldconfig -p)"
grep -Fq 'libroboparty_ego_sdk.so' <<< "${LDCONFIG_OUT}"

# 4. Verify ego-cli version --json works with no hardware attached (REQ-EGO-SW-VER-02/03 / RL-23).
VER_JSON="$(ego-cli version --json)"
echo "[smoke/ubuntu] ego-cli version --json => ${VER_JSON}"
printf '%s\n' "${VER_JSON}" | grep -q '"sdk":'
printf '%s\n' "${VER_JSON}" | grep -q '"cli":'
printf '%s\n' "${VER_JSON}" | grep -q '"firmware":"unavailable"'
printf '%s\n' "${VER_JSON}" | grep -q '"model":"unavailable"'

# 5. Verify pkg-config compilation of examples/pkg_config_smoke.cpp (REQ-EGO-SW-ENUM-05).
if command -v g++ >/dev/null 2>&1 && command -v pkg-config >/dev/null 2>&1; then
    TMP_BIN="$(mktemp)"
    # shellcheck disable=SC2046
    g++ -std=c++17 /opt/roboparty/ego/sdk/examples/pkg_config_smoke.cpp $(pkg-config --cflags --libs roboparty-ego) -o "${TMP_BIN}"
    "${TMP_BIN}"
    rm -f "${TMP_BIN}"
fi

# 6. Verify remove + reinstall preserves /var/lib/roboparty/ego (RL-19 / T10) and cleans udev rule (RL-11).
apt-get remove -y roboparty-ego roboparty-ego-tools roboparty-ego-udev roboparty-ego-sdk
if [ -e "${UDEV_RULE}" ]; then
    echo "ERROR: udev rule persisted after apt-get remove (RL-11)" >&2
    exit 1
fi
SENTINEL_HASH_AFTER_REMOVE="$(sha256sum "${STATE_DIR}/last_sn.json" "${STATE_DIR}/ota.log")"
if [ "${SENTINEL_HASH_BEFORE}" != "${SENTINEL_HASH_AFTER_REMOVE}" ]; then
    echo "ERROR: /var/lib/roboparty/ego modified or lost during remove (RL-19)" >&2
    exit 1
fi

apt-get install -y "${DEBS[@]}"
SENTINEL_HASH_AFTER_REINSTALL="$(sha256sum "${STATE_DIR}/last_sn.json" "${STATE_DIR}/ota.log")"
if [ "${SENTINEL_HASH_BEFORE}" != "${SENTINEL_HASH_AFTER_REINSTALL}" ]; then
    echo "ERROR: /var/lib/roboparty/ego modified or lost during reinstall (RL-19)" >&2
    exit 1
fi

echo "PASS: ubuntu install-smoke, pkg-config compile, 3x idempotency, and /var/lib preservation passed"
