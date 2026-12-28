#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0
# Copyright (C) 2026 duanleedu
# Copyright (C) 2026 wentywenty
# Stage 4 CI & local ARM64 Debian single-package builder (RL-03 / RL-08 / RL-09 / RL-24 / RL-26).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/ci-debs}"

ARCH="$(dpkg --print-architecture)"
if [ "${ARCH}" != "arm64" ]; then
    echo "ERROR: RL-03 prohibits building Debian release packages on non-arm64 host (${ARCH})" >&2
    exit 1
fi

if [ "${ROBOPARTY_EGO_ALLOW_STUB_VENDOR:-0}" != "1" ]; then
    "${SCRIPT_DIR}/input_check.sh"
fi

mkdir -p "${OUT_DIR}"
(
    cd "${REPO_ROOT}"
    dpkg-buildpackage -us -uc -b
)

PARENT_DIR="$(cd "${REPO_ROOT}/.." && pwd)"
VERSION="$(dpkg-parsechangelog -l"${REPO_ROOT}/debian/changelog" -S Version)"
STAGE="$(mktemp -d "${OUT_DIR}/.ego.XXXXXXXX")"
trap 'rm -rf -- "${STAGE}"' EXIT
pkg=roboparty-ego
deb="${PARENT_DIR}/${pkg}_${VERSION}_arm64.deb"
if [[ "$(dpkg-deb -f "$deb" Package)" != "$pkg" ||
      "$(dpkg-deb -f "$deb" Version)" != "$VERSION" ||
      "$(dpkg-deb -f "$deb" Architecture)" != arm64 ]]; then
    echo "ERROR: Missing or inconsistent package: $deb" >&2
    exit 1
fi
mv -- "$deb" "${STAGE}/"

echo "[build_deb] Running lintian (0 error gate, RL-26)..."
if command -v lintian >/dev/null 2>&1; then
    # RoboOS runners lack a dpkg parent entry; lint against the Ubuntu target.
    DEB_VENDOR=Ubuntu lintian --profile ubuntu --fail-on error "${STAGE}"/*.deb
else
    if [ "${CI:-}" = "true" ]; then
        echo "ERROR: lintian is required in CI package stage (RL-26)" >&2
        exit 1
    fi
    echo "WARN: lintian not installed locally; skipped lintian."
fi

echo "[build_deb] Running linkage & single-package layout verification..."
"${SCRIPT_DIR}/linkage_check.sh" "${STAGE}"
mv -- "${STAGE}"/*.deb "${OUT_DIR}/"

echo "PASS: ARM64 Debian package built and verified in ${OUT_DIR}"
