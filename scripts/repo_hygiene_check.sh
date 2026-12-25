#!/usr/bin/env bash
# Repository hygiene & security redline checker (RL-01 / RL-08 / RL-14 / RL-25).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
FAILURES=0

fail() {
    echo "FAIL: $*" >&2
    FAILURES=$((FAILURES + 1))
}

# 1. RL-14: Ensure no personal tokens, PATs, or private keys exist in tracked/repo files.
# Exclude .git and build outputs.
SECRET_REGEX='(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|gho_[A-Za-z0-9]{20,}|-----BEGIN (RSA |OPENSSH |EC |PGP )?PRIVATE KEY-----)'
if grep -rnE \
    --exclude-dir=.git \
    --exclude-dir=build \
    --exclude='repo_hygiene_check.sh' \
    --exclude='verify_packaging.py' \
    "${SECRET_REGEX}" "${REPO_ROOT}" >/dev/null 2>&1; then
    fail "RL-14 violation: potential personal token or private key material found in repository"
fi

# 2. RL-08: Ensure build/packaging/CI files never cross-repo fetch vendor SDKs.
FETCH_REGEX='(git[[:space:]]+clone|curl[[:space:]]|wget[[:space:]])[^\n]*(rp1_deploy_wbc|OrbbecSDK)'
for target in \
    "${REPO_ROOT}/CMakeLists.txt" \
    "${REPO_ROOT}/debian/rules" \
    "${REPO_ROOT}/.github/workflows/ci.yml" \
    "${REPO_ROOT}/scripts/build_deb.sh" \
    "${REPO_ROOT}/scripts/input_check.sh"; do
    if [ -f "${target}" ] && grep -nE "${FETCH_REGEX}" "${target}" >/dev/null 2>&1; then
        fail "RL-08 violation: forbidden cross-repo SDK fetch found in ${target}"
    fi
done

# 3. RL-01: Ensure forbidden non-Linux/out-of-scope directories or Windows binaries are not committed.
for forbidden_dir in ".embedded-flow" ".zcode" "参考文件" "需求输入"; do
    if [ -e "${REPO_ROOT}/${forbidden_dir}" ]; then
        fail "RL-01/RL-25 violation: workspace/workflow artifact '${forbidden_dir}' must not reside inside roboparty_ego"
    fi
done

if find "${REPO_ROOT}" -maxdepth 4 -not -path '*/.git/*' -not -path '*/build/*' \( -name '*.exe' -o -name '*.dll' \) | grep -q .; then
    fail "RL-01 violation: Windows binary (.exe/.dll) found outside build/ in repository"
fi

# 4. RL-27: Ensure C++ source never bypasses OrbbecSDK with raw libusb/V4L2 device opens.
BYPASS_REGEX='(libusb_open|libusb_open_device_with_vid_pid|/dev/video|VIDIOC_)'
if grep -rnE "${BYPASS_REGEX}" "${REPO_ROOT}/src" "${REPO_ROOT}/include" >/dev/null 2>&1; then
    fail "RL-27 violation: raw libusb/V4L2 bypass detected in src/ or include/"
fi

if [ "${FAILURES}" -gt 0 ]; then
    echo "repo_hygiene_check failed with ${FAILURES} issue(s)" >&2
    exit 1
fi

echo "PASS: repo_hygiene_check verified RL-01, RL-08, RL-14, RL-25, RL-27"
