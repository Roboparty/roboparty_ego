#!/usr/bin/env bash
# Stage 4 CI & local ARM64 Debian four-package builder (RL-03 / RL-08 / RL-09 / RL-24 / RL-26).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
OUT_DIR="${1:-${REPO_ROOT}/out/deb}"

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
mv -f "${PARENT_DIR}"/roboparty-ego*_arm64.deb "${OUT_DIR}/"

echo "[build_deb] Running lintian (0 error gate, RL-26)..."
if command -v lintian >/dev/null 2>&1; then
    lintian --fail-on error "${OUT_DIR}"/roboparty-ego*_arm64.deb
else
    if [ "${CI:-}" = "true" ]; then
        echo "ERROR: lintian is required in CI package stage (RL-26)" >&2
        exit 1
    fi
    echo "WARN: lintian not installed locally; skipped lintian."
fi

echo "[build_deb] Running linkage & four-package layout verification..."
"${SCRIPT_DIR}/linkage_check.sh" "${OUT_DIR}"

echo "PASS: ARM64 Debian packages built and verified in ${OUT_DIR}"
