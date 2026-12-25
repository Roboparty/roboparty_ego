#!/usr/bin/env bash
# Configure RoboParty EGO signed ARM64 APT source on a host or inside a base-image chroot (SUP-23 / RL-14 / RL-29).
# Idempotent: safe to re-run without duplicating entries.
set -euo pipefail

APT_BASE_URL=""
DISTRO=""
SUITE="stable"
KEYRING_SRC=""
AUTH_TOKEN_FILE=""
AUTH_USER="roboparty-apt-ro"
ROOT_DIR=""

usage() {
    cat <<'EOF'
Usage:
  sudo ./install_apt_source.sh \
    --url <https://apt.example.com/ego> \
    --keyring <path/to/roboparty-ego.gpg> \
    [--distro ubuntu-22.04|ubuntu-20.04] \
    [--suite stable|testing] \
    [--auth-token-file <path/to/readonly_token_file>] \
    [--auth-user <username>] \
    [--root <chroot_rootfs_dir>]

After configuration, install with a single command:
  sudo apt-get update && sudo apt-get install -y roboparty-ego
EOF
}

while [ $# -gt 0 ]; do
    case "$1" in
        --url) APT_BASE_URL="${2:-}"; shift 2 ;;
        --distro) DISTRO="${2:-}"; shift 2 ;;
        --suite) SUITE="${2:-}"; shift 2 ;;
        --keyring) KEYRING_SRC="${2:-}"; shift 2 ;;
        --auth-token-file) AUTH_TOKEN_FILE="${2:-}"; shift 2 ;;
        --auth-user) AUTH_USER="${2:-}"; shift 2 ;;
        --root) ROOT_DIR="${2:-}"; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) echo "ERROR: Unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done

if [ -z "${APT_BASE_URL}" ] || [ -z "${KEYRING_SRC}" ]; then
    echo "ERROR: --url and --keyring are required" >&2
    usage >&2
    exit 2
fi

if [ ! -f "${KEYRING_SRC}" ]; then
    echo "ERROR: Keyring file not found: ${KEYRING_SRC}" >&2
    exit 1
fi

if [ "${SUITE}" != "stable" ] && [ "${SUITE}" != "testing" ]; then
    echo "ERROR: --suite must be 'stable' or 'testing' (got '${SUITE}')" >&2
    exit 2
fi

# Strip trailing slash from URL
APT_BASE_URL="${APT_BASE_URL%/}"

# Auto-detect Ubuntu 20.04 / 22.04 if --distro not specified
if [ -z "${DISTRO}" ]; then
    OS_RELEASE="${ROOT_DIR}/etc/os-release"
    if [ -f "${OS_RELEASE}" ]; then
        VERSION_ID="$(awk -F= '$1=="VERSION_ID"{gsub(/"/, "", $2); print $2}' "${OS_RELEASE}")"
        case "${VERSION_ID}" in
            20.04*) DISTRO="ubuntu-20.04" ;;
            22.04*) DISTRO="ubuntu-22.04" ;;
            *)
                echo "ERROR: Unsupported or undetected Ubuntu VERSION_ID='${VERSION_ID}'; pass --distro ubuntu-22.04|ubuntu-20.04" >&2
                exit 1
                ;;
        esac
    else
        echo "ERROR: Cannot detect OS version; pass --distro ubuntu-22.04|ubuntu-20.04" >&2
        exit 1
    fi
fi

if [ "${DISTRO}" != "ubuntu-22.04" ] && [ "${DISTRO}" != "ubuntu-20.04" ]; then
    echo "ERROR: --distro must be 'ubuntu-22.04' or 'ubuntu-20.04' (got '${DISTRO}')" >&2
    exit 2
fi

KEYRING_DST="${ROOT_DIR}/usr/share/keyrings/roboparty-ego.gpg"
LIST_DST="${ROOT_DIR}/etc/apt/sources.list.d/roboparty-ego.list"
mkdir -p "$(dirname "${KEYRING_DST}")" "$(dirname "${LIST_DST}")"

# Accept either binary GPG keyring or ASCII-armored .asc key
if head -n 1 "${KEYRING_SRC}" | grep -q "BEGIN PGP PUBLIC KEY BLOCK"; then
    if ! command -v gpg >/dev/null 2>&1; then
        echo "ERROR: ASCII-armored key provided but gpg is not installed" >&2
        exit 1
    fi
    gpg --batch --yes --dearmor -o "${KEYRING_DST}" "${KEYRING_SRC}"
else
    cp -f "${KEYRING_SRC}" "${KEYRING_DST}"
fi
chmod 0644 "${KEYRING_DST}"

cat > "${LIST_DST}" <<EOF
# RoboParty EGO ARM64 APT repository (${DISTRO} / ${SUITE})
deb [arch=arm64 signed-by=/usr/share/keyrings/roboparty-ego.gpg] ${APT_BASE_URL}/${DISTRO} ${SUITE} main
EOF
chmod 0644 "${LIST_DST}"

# Optional: configure 0600 APT basic-auth token for private internal/hosted APT sources (RL-14)
if [ -n "${AUTH_TOKEN_FILE}" ]; then
    if [ ! -f "${AUTH_TOKEN_FILE}" ]; then
        echo "ERROR: Auth token file not found: ${AUTH_TOKEN_FILE}" >&2
        exit 1
    fi
    TOKEN="$(tr -d '\r\n' < "${AUTH_TOKEN_FILE}")"
    if [ -z "${TOKEN}" ]; then
        echo "ERROR: Auth token file is empty: ${AUTH_TOKEN_FILE}" >&2
        exit 1
    fi
    APT_HOST="$(printf '%s\n' "${APT_BASE_URL}" | sed -E 's#^[a-zA-Z]+://([^/]+).*#\1#')"
    AUTH_DST="${ROOT_DIR}/etc/apt/auth.conf.d/roboparty-ego.conf"
    mkdir -p "$(dirname "${AUTH_DST}")"
    umask 077
    cat > "${AUTH_DST}" <<EOF
machine ${APT_HOST}
login ${AUTH_USER}
password ${TOKEN}
EOF
    chmod 0600 "${AUTH_DST}"
    echo "Configured 0600 APT auth for host '${APT_HOST}' at ${AUTH_DST}"
fi

echo "PASS: Configured RoboParty EGO APT source (${DISTRO}/${SUITE}):"
echo "  Keyring: ${KEYRING_DST}"
echo "  Source : ${LIST_DST}"
if [ -z "${ROOT_DIR}" ]; then
    echo "Next: sudo apt-get update && sudo apt-get install -y roboparty-ego"
fi
