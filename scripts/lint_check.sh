#!/usr/bin/env bash
# Stage 1 CI gate: lint (DOC-EGO-SR 6.3 L227 / RL-25 / RL-30).
# Runs shellcheck (0 error), Debian control/changelog/manifest checks, and hygiene checks.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

SH_POSIX_FILES=(
    "${REPO_ROOT}/packaging/roboparty-ego.sh"
    "${REPO_ROOT}/debian/roboparty-ego-udev.postinst"
    "${REPO_ROOT}/debian/roboparty-ego-udev.postrm"
    "${REPO_ROOT}/debian/roboparty-ego-tools.postinst"
    "${REPO_ROOT}/debian/roboparty-ego-tools.prerm"
    "${REPO_ROOT}/debian/roboparty-ego-tools.postrm"
    "${REPO_ROOT}/debian/roboparty-ego-sdk.postinst"
    "${REPO_ROOT}/debian/roboparty-ego-sdk.postrm"
)

BASH_FILES=(
    "${REPO_ROOT}/scripts/input_check.sh"
    "${REPO_ROOT}/scripts/repo_hygiene_check.sh"
    "${REPO_ROOT}/scripts/lint_check.sh"
    "${REPO_ROOT}/scripts/linkage_check.sh"
    "${REPO_ROOT}/scripts/idempotency_smoke.sh"
    "${REPO_ROOT}/scripts/device_test.sh"
    "${REPO_ROOT}/scripts/publish_apt.sh"
    "${REPO_ROOT}/scripts/build_deb.sh"
    "${REPO_ROOT}/scripts/init_apt_gpg_key.sh"
    "${REPO_ROOT}/packaging/apt/install_apt_source.sh"
)

echo "[lint] Checking POSIX sh syntax..."
for f in "${SH_POSIX_FILES[@]}"; do
    sh -n "${f}"
done

echo "[lint] Checking bash syntax..."
for f in "${BASH_FILES[@]}"; do
    bash -n "${f}"
done

if command -v shellcheck >/dev/null 2>&1; then
    echo "[lint] Running shellcheck (0 error gate, RL-30)..."
    shellcheck -s sh -S warning "${SH_POSIX_FILES[@]}"
    shellcheck -s bash -S warning "${BASH_FILES[@]}"
else
    if [ "${CI:-}" = "true" ]; then
        echo "ERROR: shellcheck is required in CI lint stage (RL-30)" >&2
        exit 1
    fi
    echo "WARN: shellcheck not installed locally; skipped shellcheck (required in Linux CI)."
fi

echo "[lint] Running repo hygiene checks..."
"${SCRIPT_DIR}/repo_hygiene_check.sh"

PYTHON_BIN=""
if command -v python3 >/dev/null 2>&1; then
    PYTHON_BIN="python3"
elif command -v python >/dev/null 2>&1; then
    PYTHON_BIN="python"
else
    echo "ERROR: python3/python is required for packaging & manifest verification" >&2
    exit 1
fi

echo "[lint] Running packaging, control, changelog, udev, and CI manifest verifier..."
"${PYTHON_BIN}" "${REPO_ROOT}/tests/verify_packaging.py"

echo "PASS: lint stage passed with 0 errors"
