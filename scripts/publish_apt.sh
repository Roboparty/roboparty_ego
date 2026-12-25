#!/usr/bin/env bash
# Stage 7 CI gate: publish signed APT repository (DOC-EGO-SR 6.3-6.4 / RL-03 / RL-14 / RL-15 / RL-25 / RL-26 / RL-29).
# Enforces:
#  - Tag-only release (v<major>.<minor>.<patch>)
#  - arm64-only publishing (zero amd64 packages, RL-03)
#  - ALLOW_PUBLIC_SDK_REDIST=false default (RL-15 / EGO-SW-04 compliance gate)
#  - Standard pool/ + dists/<suite>/main/binary-arm64/ layout (stable & testing)
#  - GPG Release signing (Release.gpg + InRelease) + mandatory signature & index-vs-package SHA256 verification (RL-29)
set -euo pipefail

DEB_DIR=""
PUBLIC_REPO_DIR=""
INTERNAL_REPO_DIR=""
SUITE="testing"
GIT_TAG="${GITHUB_REF_NAME:-}"
GPG_KEY_ID="${ROBOPARTY_APT_GPG_KEY_ID:-}"
ALLOW_PUBLIC_SDK_REDIST="${ALLOW_PUBLIC_SDK_REDIST:-false}"
EGO_SW_04_APPROVAL_REF="${EGO_SW_04_APPROVAL_REF:-}"

while [ $# -gt 0 ]; do
    case "$1" in
        --deb-dir)
            DEB_DIR="${2:-}"
            shift 2
            ;;
        --public-repo-dir)
            PUBLIC_REPO_DIR="${2:-}"
            shift 2
            ;;
        --internal-repo-dir)
            INTERNAL_REPO_DIR="${2:-}"
            shift 2
            ;;
        --suite)
            SUITE="${2:-}"
            shift 2
            ;;
        --tag)
            GIT_TAG="${2:-}"
            shift 2
            ;;
        --gpg-key-id)
            GPG_KEY_ID="${2:-}"
            shift 2
            ;;
        -h|--help)
            echo "Usage: $0 --deb-dir <dir> --public-repo-dir <dir> [--internal-repo-dir <dir>] --suite <stable|testing> --tag <vX.Y.Z> --gpg-key-id <id>"
            exit 0
            ;;
        *)
            echo "ERROR: Unknown option: $1" >&2
            exit 2
            ;;
    esac
done

# 1. RL-25 / RL-26: Strict v<major>.<minor>.<patch> tag check and suite check.
if ! printf '%s\n' "${GIT_TAG}" | grep -Eq '^v[0-9]+\.[0-9]+\.[0-9]+$'; then
    echo "ERROR: RL-25/RL-26 violation: publish is allowed ONLY on tag v<major>.<minor>.<patch> (got '${GIT_TAG}')" >&2
    exit 1
fi

if [ "${SUITE}" != "stable" ] && [ "${SUITE}" != "testing" ]; then
    echo "ERROR: RL-26 violation: APT suite must be 'stable' or 'testing' (got '${SUITE}')" >&2
    exit 1
fi

if [ -z "${DEB_DIR}" ] || [ ! -d "${DEB_DIR}" ] || [ -z "${PUBLIC_REPO_DIR}" ]; then
    echo "ERROR: --deb-dir and --public-repo-dir are required" >&2
    exit 2
fi

if [ -z "${GPG_KEY_ID}" ]; then
    echo "ERROR: RL-29 violation: ROBOPARTY_APT_GPG_KEY_ID / --gpg-key-id is required for signed Release" >&2
    exit 1
fi

# 2. RL-03: Unconditionally reject any amd64/x86_64 package.
if find "${DEB_DIR}" -maxdepth 1 -type f \( -name '*_amd64.deb' -o -name '*_x86_64.deb' \) | grep -q .; then
    echo "ERROR: RL-03 violation: amd64/x86_64 .deb found in publish input ${DEB_DIR}" >&2
    exit 1
fi

# 3. RL-15 / EGO-SW-04: Compliance gate for public SDK binary redistribution.
if [ "${ALLOW_PUBLIC_SDK_REDIST}" = "true" ]; then
    if [ -z "${EGO_SW_04_APPROVAL_REF}" ]; then
        echo "ERROR: RL-15 violation: ALLOW_PUBLIC_SDK_REDIST=true requires written EGO_SW_04_APPROVAL_REF" >&2
        exit 1
    fi
else
    if [ -z "${INTERNAL_REPO_DIR}" ]; then
        echo "ERROR: RL-15 (EGO-SW-04 restricted mode): --internal-repo-dir is required for roboparty-ego-sdk" >&2
        exit 1
    fi
fi

publish_suite_repo() {
    local repo_root="$1"
    local repo_label="$2"
    shift 2
    local debs=("$@")

    local pool_dir="${repo_root}/pool/${SUITE}/main/r/roboparty-ego"
    local dist_dir="${repo_root}/dists/${SUITE}"
    local bin_dir="${dist_dir}/main/binary-arm64"
    mkdir -p "${pool_dir}" "${bin_dir}"

    for d in "${debs[@]}"; do
        cp -f "${d}" "${pool_dir}/"
    done

    (
        cd "${repo_root}"
        dpkg-scanpackages --arch arm64 --multiversion "pool/${SUITE}/main" > "${bin_dir}/Packages"
        gzip -kf9 "${bin_dir}/Packages"

        # Generate Release file with SHA256 hashes (RL-29).
        {
            echo "Origin: RoboParty"
            echo "Label: RoboParty EGO (${repo_label})"
            echo "Suite: ${SUITE}"
            echo "Codename: ${SUITE}"
            echo "Architectures: arm64"
            echo "Components: main"
            echo "Date: $(LC_ALL=C date -Ru)"
            echo "SHA256:"
            for idx in "main/binary-arm64/Packages" "main/binary-arm64/Packages.gz"; do
                local h s
                h="$(sha256sum "${dist_dir}/${idx}" | awk '{print $1}')"
                s="$(wc -c < "${dist_dir}/${idx}" | tr -d ' ')"
                printf ' %s %16s %s\n' "${h}" "${s}" "${idx}"
            done
        } > "${dist_dir}/Release"

        rm -f "${dist_dir}/Release.gpg" "${dist_dir}/InRelease"
        gpg --batch --yes --armor --local-user "${GPG_KEY_ID}" --detach-sign -o "${dist_dir}/Release.gpg" "${dist_dir}/Release"
        gpg --batch --yes --local-user "${GPG_KEY_ID}" --clearsign -o "${dist_dir}/InRelease" "${dist_dir}/Release"

        # RL-29: Mandatory post-publish signature & index-vs-package consistency verification.
        gpg --verify "${dist_dir}/Release.gpg" "${dist_dir}/Release"
        gpg --verify "${dist_dir}/InRelease"

        # Verify every Filename + SHA256 + Size listed in Packages matches pool/ verbatim.
        python3 - "${repo_root}" "${bin_dir}/Packages" <<'PYEOF'
import hashlib, os, sys

repo_root, packages_path = sys.argv[1], sys.argv[2]
with open(packages_path, "r", encoding="utf-8") as f:
    blocks = [b.strip() for b in f.read().split("\n\n") if b.strip()]

if not blocks:
    sys.exit("ERROR: Packages index is empty")

for block in blocks:
    fields = {}
    for line in block.splitlines():
        if ": " in line and not line.startswith(" "):
            k, v = line.split(": ", 1)
            fields[k] = v.strip()
    arch = fields.get("Architecture", "")
    if arch != "arm64":
        sys.exit(f"ERROR: RL-03 violation in Packages index: Architecture={arch}")
    rel = fields["Filename"]
    expected_sha = fields["SHA256"]
    expected_size = int(fields["Size"])
    abs_path = os.path.join(repo_root, rel)
    if not os.path.isfile(abs_path):
        sys.exit(f"ERROR: RL-29 index mismatch: missing file {rel}")
    actual_size = os.path.getsize(abs_path)
    actual_sha = hashlib.sha256(open(abs_path, "rb").read()).hexdigest()
    if actual_size != expected_size or actual_sha != expected_sha:
        sys.exit(f"ERROR: RL-29 hash/size mismatch for {rel}")
print(f"PASS: Verified {len(blocks)} arm64 package(s) in {packages_path} against pool/")
PYEOF
    )
}

PUBLIC_DEBS=()
INTERNAL_DEBS=()
while IFS= read -r -d '' deb; do
    base="$(basename "${deb}")"
    if [ "${ALLOW_PUBLIC_SDK_REDIST}" = "true" ]; then
        PUBLIC_DEBS+=("${deb}")
    else
        case "${base}" in
            roboparty-ego-tools_*_arm64.deb|roboparty-ego-udev_*_arm64.deb)
                PUBLIC_DEBS+=("${deb}")
                # Keep internal repo self-contained so internal hosts can apt install roboparty-ego directly.
                INTERNAL_DEBS+=("${deb}")
                ;;
            roboparty-ego-sdk_*_arm64.deb|roboparty-ego_*_arm64.deb)
                INTERNAL_DEBS+=("${deb}")
                ;;
            *)
                echo "ERROR: Unexpected package filename: ${base}" >&2
                exit 1
                ;;
        esac
    fi
done < <(find "${DEB_DIR}" -maxdepth 1 -type f -name 'roboparty-ego*_arm64.deb' -print0)

if [ "${#PUBLIC_DEBS[@]}" -eq 0 ]; then
    echo "ERROR: No eligible arm64 packages found to publish" >&2
    exit 1
fi

publish_suite_repo "${PUBLIC_REPO_DIR}" "public" "${PUBLIC_DEBS[@]}"
if [ "${#INTERNAL_DEBS[@]}" -gt 0 ]; then
    publish_suite_repo "${INTERNAL_REPO_DIR}" "internal-sdk" "${INTERNAL_DEBS[@]}"
fi

echo "PASS: APT publish completed for tag ${GIT_TAG} suite=${SUITE} (ALLOW_PUBLIC_SDK_REDIST=${ALLOW_PUBLIC_SDK_REDIST})"
