#!/usr/bin/env bash
# Stage 2 CI gate: input-check (T04 / REQ-EGO-SW-ENUM-01 / REQ-EGO-SW-UDEV-01 / RL-08 / RL-11).
# Verifies locked V1.0 vendor SDK tarball exists locally, matches SHA256SUMS, preserves
# original vendor structure (include/lib/bin/examples/shared + OrbbecSDKConfig.xml/.cmake),
# and matches udev/90-roboparty-ego.rules byte-for-byte.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
VENDOR_DIR="${REPO_ROOT}/vendor/ego-sdk"
SUMS_FILE="${VENDOR_DIR}/SHA256SUMS"
EXPECTED_TAR="OrbbecSDK_v2.9.0_202608070730_75392ad_linux_arm64.tar.gz"
UDEV_RULES="${REPO_ROOT}/udev/90-roboparty-ego.rules"

if [ ! -f "${SUMS_FILE}" ]; then
    echo "ERROR: Missing ${SUMS_FILE} (RL-08 / T04)" >&2
    exit 1
fi

ACTIVE_LINES="$(grep -Ev '^[[:space:]]*(#|$)' "${SUMS_FILE}" || true)"
if [ -z "${ACTIVE_LINES}" ]; then
    echo "ERROR: ${SUMS_FILE} has no active SHA256 entries" >&2
    exit 1
fi

if printf '%s\n' "${ACTIVE_LINES}" | grep -q 'PENDING_'; then
    echo "ERROR: ${SUMS_FILE} contains PENDING placeholder (RL-02 / RL-08)." >&2
    exit 1
fi

if ! printf '%s\n' "${ACTIVE_LINES}" | grep -Eq "^[0-9a-fA-F]{64}[[:space:]]+${EXPECTED_TAR}$"; then
    echo "ERROR: ${SUMS_FILE} must lock exact 64-hex SHA256 for ${EXPECTED_TAR} (RL-08)" >&2
    exit 1
fi

TAR_PATH="${VENDOR_DIR}/${EXPECTED_TAR}"
if [ ! -f "${TAR_PATH}" ]; then
    echo "ERROR: Missing locked vendor tarball: ${TAR_PATH} (RL-08 / SUP-01)" >&2
    echo "Cross-repository fetching is strictly prohibited." >&2
    exit 1
fi

(
    cd "${VENDOR_DIR}"
    sha256sum -c --ignore-missing <(printf '%s\n' "${ACTIVE_LINES}")
)

# Verify preserved vendor SDK structure (REQ-EGO-SW-ENUM-01 + rp1_deploy_wbc setup_sdk.py).
TAR_LIST="$(tar -tzf "${TAR_PATH}")"
for req_entry in \
    'include/libobsensor/ObSensor\.hpp$' \
    'lib/OrbbecSDKConfig\.cmake$' \
    'lib/OrbbecSDKConfig\.xml$' \
    'lib/libOrbbecSDK\.so' \
    'lib/extensions/' \
    'bin/' \
    'examples/' \
    'shared/99-obsensor-libusb\.rules$' \
    'shared/install_udev_rules\.sh$'; do
    if ! printf '%s\n' "${TAR_LIST}" | grep -Eq "(^|/)${req_entry}"; then
        echo "ERROR: Vendor tarball missing required entry matching '${req_entry}' (REQ-EGO-SW-ENUM-01)" >&2
        exit 1
    fi
done

# RL-11 / REQ-EGO-SW-UDEV-01: Verify zero-byte diff between udev/90-roboparty-ego.rules and vendor tarball rules.
VENDOR_UDEV_ENTRY="$(printf '%s\n' "${TAR_LIST}" | grep -E '(^|/)shared/99-obsensor-libusb\.rules$' | head -n 1)"
if ! diff -u <(tar -xOf "${TAR_PATH}" "${VENDOR_UDEV_ENTRY}") "${UDEV_RULES}"; then
    echo "ERROR: RL-11 violation: udev/90-roboparty-ego.rules differs from vendor tarball ${VENDOR_UDEV_ENTRY}" >&2
    exit 1
fi

echo "PASS: input-check (T04 / RL-08 / RL-11) verified SHA256, vendor tree, and zero-diff udev rules for ${EXPECTED_TAR}"
