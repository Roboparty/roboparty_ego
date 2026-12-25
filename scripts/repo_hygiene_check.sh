#!/usr/bin/env bash
# Repository hygiene & security redline checker (RL-01 / RL-08 / RL-14 / RL-25 / RL-27).
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
FAILURES=0

fail() {
    echo "FAIL: $*" >&2
    FAILURES=$((FAILURES + 1))
}

IN_GIT_REPO=0
if command -v git >/dev/null 2>&1 && git -C "${REPO_ROOT}" rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    IN_GIT_REPO=1
fi

TRACKED_FILES=""
REPO_FILES=""
if [ "${IN_GIT_REPO}" -eq 1 ]; then
    TRACKED_FILES="$(git -C "${REPO_ROOT}" -c core.quotepath=false ls-files --cached)"
    UNTRACKED_FILES="$(git -C "${REPO_ROOT}" -c core.quotepath=false ls-files --others --exclude-standard)"
    REPO_FILES="$(printf '%s\n%s\n' "${TRACKED_FILES}" "${UNTRACKED_FILES}" | sed '/^$/d' | sort -u)"
else
    REPO_FILES="$(
        find "${REPO_ROOT}" -type f \
            -not -path '*/.git/*' \
            -not -path '*/.zcode/*' \
            -not -path '*/.embedded-flow/*' \
            -not -path '*/build/*' \
            -not -path '*/build-*/*' \
            -not -path '*/obj-*/*' \
            -not -path '*/out/*' \
            -not -path '*/downloaded-debs/*' \
            -not -path '*/apt-public/*' \
            -not -path '*/apt-internal/*' \
            -not -path '*/vendor/ego-sdk/extracted/*' \
            -not -path '*/debian/tmp/*' \
            -not -path '*/debian/tmp-vendor/*' \
            -not -path '*/debian/.debhelper/*' \
            -not -path '*/debian/roboparty-ego/*' \
            -not -path '*/debian/roboparty-ego-*/*' |
            sed "s|^${REPO_ROOT}/||" | sort -u
    )"
fi

# 1. RL-14: Ensure no personal tokens, PATs, or private keys exist in tracked/repo files.
# Exclude .git, ignored local workflow dirs, build/packaging/APT staging outputs, and binary archives (-I).
SECRET_REGEX='(ghp_[A-Za-z0-9]{20,}|github_pat_[A-Za-z0-9_]{20,}|gho_[A-Za-z0-9]{20,}|-----BEGIN (RSA |OPENSSH |EC |PGP )?PRIVATE KEY-----)'
if grep -rnEI \
    --exclude-dir=.git \
    --exclude-dir=.zcode \
    --exclude-dir=.embedded-flow \
    --exclude-dir=build \
    --exclude-dir='build-*' \
    --exclude-dir='obj-*' \
    --exclude-dir=out \
    --exclude-dir=downloaded-debs \
    --exclude-dir=apt-public \
    --exclude-dir=apt-internal \
    --exclude-dir=.debhelper \
    --exclude-dir=tmp \
    --exclude-dir=tmp-vendor \
    --exclude-dir='roboparty-ego' \
    --exclude-dir='roboparty-ego-*' \
    --exclude-dir=extracted \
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

# 3. RL-01/RL-25: Ensure forbidden workspace/workflow directories or Windows binaries are not committed.
# For ignored local tool directories (.embedded-flow, .zcode), check git tracked files inside git repos
# to avoid local false positives while still hard-blocking git add -f; fall back to [ -e ] outside git.
for workflow_dir in ".embedded-flow" ".zcode"; do
    if [ "${IN_GIT_REPO}" -eq 1 ]; then
        while IFS= read -r rel_path; do
            case "${rel_path}" in
                "${workflow_dir}"|"${workflow_dir}"/*)
                    fail "RL-01/RL-25 violation: workspace/workflow artifact '${workflow_dir}' must not be tracked in git (${rel_path})"
                    break
                    ;;
            esac
        done <<< "${TRACKED_FILES}"
    else
        if [ -e "${REPO_ROOT}/${workflow_dir}" ]; then
            fail "RL-01/RL-25 violation: workspace/workflow artifact '${workflow_dir}' must not reside inside roboparty_ego"
        fi
    fi
done

for forbidden_dir in "参考文件" "需求输入"; do
    if [ -e "${REPO_ROOT}/${forbidden_dir}" ]; then
        fail "RL-01/RL-25 violation: workspace/workflow artifact '${forbidden_dir}' must not reside inside roboparty_ego"
    elif [ "${IN_GIT_REPO}" -eq 1 ]; then
        while IFS= read -r rel_path; do
            case "${rel_path}" in
                "${forbidden_dir}"|"${forbidden_dir}"/*|*/"${forbidden_dir}"|*/"${forbidden_dir}"/*)
                    fail "RL-01/RL-25 violation: workspace/workflow artifact '${forbidden_dir}' must not reside inside roboparty_ego (${rel_path})"
                    break
                    ;;
            esac
        done <<< "${REPO_FILES}"
    fi
done

if [ "${IN_GIT_REPO}" -eq 1 ]; then
    if printf '%s\n' "${TRACKED_FILES}" | grep -Eq '(^|/)(roboparty-apt-keys/|PRIVATE_DO_NOT_COMMIT\.asc$)'; then
        fail "RL-14 violation: APT GPG key directory or PRIVATE_DO_NOT_COMMIT.asc must not be tracked in git"
    fi
    if printf '%s\n' "${REPO_FILES}" | grep -iEq '\.(exe|dll)$'; then
        fail "RL-01 violation: Windows binary (.exe/.dll) found in tracked or non-ignored repository files"
    fi
else
    if find "${REPO_ROOT}" \
        -not -path '*/.git/*' \
        -not -path '*/.zcode/*' \
        -not -path '*/.embedded-flow/*' \
        -not -path '*/build/*' \
        -not -path '*/build-*/*' \
        -not -path '*/obj-*/*' \
        -not -path '*/out/*' \
        -not -path '*/downloaded-debs/*' \
        -not -path '*/apt-public/*' \
        -not -path '*/apt-internal/*' \
        -not -path '*/vendor/ego-sdk/extracted/*' \
        -not -path '*/debian/tmp/*' \
        -not -path '*/debian/tmp-vendor/*' \
        -not -path '*/debian/.debhelper/*' \
        -not -path '*/debian/roboparty-ego/*' \
        -not -path '*/debian/roboparty-ego-*/*' \
        \( -iname '*.exe' -o -iname '*.dll' \) | grep -q .; then
        fail "RL-01 violation: Windows binary (.exe/.dll) found outside build/ in repository"
    fi
fi

# 4. Repository documentation hygiene hard gate:
# (a) Forbid doc/ and docs/ directories and any paths under them.
for doc_dir in "doc" "docs"; do
    if [ -d "${REPO_ROOT}/${doc_dir}" ]; then
        fail "Doc hygiene violation: forbidden directory '${doc_dir}/' must not exist in repository"
    fi
done

DOC_PATTERN_RE='(.*_(PLAN|REPORT|SETUP|GUIDE|NOTES|CHECKLIST|SUMMARY|HANDOFF)\.md$|^TEST_.*\.md$|^TODO.*\.md$|^CHANGELOG.*\.md$)'

while IFS= read -r rel_path; do
    [ -z "${rel_path}" ] && continue

    case "${rel_path}" in
        doc/*|docs/*|*/doc/*|*/docs/*)
            fail "Doc hygiene violation: forbidden doc/ or docs/ path '${rel_path}'"
            continue
            ;;
    esac

    base_name="${rel_path##*/}"

    # (b) Forbid Chinese / non-ASCII filenames for .md or .txt files (path/filename only).
    case "${base_name}" in
        *.[mM][dD]|*.[tT][xX][tT])
            if printf '%s' "${rel_path}" | LC_ALL=C grep -q '[^ -~]'; then
                fail "Doc hygiene violation: non-ASCII/Chinese .md/.txt filename is forbidden '${rel_path}'"
            fi
            ;;
    esac

    # (b) & (c) Forbid process/test/plan/handoff docs and enforce strict Markdown whitelist.
    case "${base_name}" in
        *.[mM][dD])
            if printf '%s\n' "${base_name}" | grep -iEq "${DOC_PATTERN_RE}"; then
                fail "Doc hygiene violation: forbidden process/test/plan document '${rel_path}'"
            fi
            case "${rel_path}" in
                README.md|vendor/ego-sdk/README.md) ;;
                *)
                    fail "Doc hygiene violation: Markdown file outside whitelist (README.md, vendor/ego-sdk/README.md): '${rel_path}'"
                    ;;
            esac
            ;;
    esac
done <<< "${REPO_FILES}"

# 5. RL-27: Ensure C++ source never bypasses OrbbecSDK with raw libusb/V4L2 device opens.
BYPASS_REGEX='(libusb_open|libusb_open_device_with_vid_pid|/dev/video|VIDIOC_)'
if grep -rnE "${BYPASS_REGEX}" "${REPO_ROOT}/src" "${REPO_ROOT}/include" >/dev/null 2>&1; then
    fail "RL-27 violation: raw libusb/V4L2 bypass detected in src/ or include/"
fi

if [ "${FAILURES}" -gt 0 ]; then
    echo "repo_hygiene_check failed with ${FAILURES} issue(s)" >&2
    exit 1
fi

echo "PASS: repo_hygiene_check verified RL-01, RL-08, RL-14, RL-25, RL-27, and doc hygiene"
