#!/usr/bin/env bash
# Generate a dedicated (non-personal) RoboParty APT GPG release signing keypair (SUP-09 / RL-14 / RL-29).
# Run ONLY on an offline/ops admin workstation — NEVER commit private keys into git!
set -euo pipefail

OUT_DIR="${1:-./roboparty-apt-keys}"
KEY_NAME="${KEY_NAME:-RoboParty APT Release Signing Key}"
KEY_EMAIL="${KEY_EMAIL:-apt-release@roboparty.ai}"
KEY_EXPIRE="${KEY_EXPIRE:-2y}"

if ! command -v gpg >/dev/null 2>&1; then
    echo "ERROR: gpg is required" >&2
    exit 1
fi

mkdir -p "${OUT_DIR}"
chmod 700 "${OUT_DIR}"

GNUPGHOME="$(mktemp -d)"
chmod 700 "${GNUPGHOME}"
export GNUPGHOME
trap 'rm -rf "${GNUPGHOME}"' EXIT

cat > "${GNUPGHOME}/keygen.batch" <<EOF
%echo Generating RoboParty dedicated APT signing key...
Key-Type: RSA
Key-Length: 4096
Name-Real: ${KEY_NAME}
Name-Email: ${KEY_EMAIL}
Expire-Date: ${KEY_EXPIRE}
%no-protection
%commit
EOF

gpg --batch --generate-key "${GNUPGHOME}/keygen.batch"

KEY_ID="$(gpg --list-secret-keys --with-colons | awk -F: '$1=="fpr"{print $10; exit}')"
if [ -z "${KEY_ID}" ]; then
    echo "ERROR: Failed to obtain generated GPG key fingerprint" >&2
    exit 1
fi

# Binary keyring for /usr/share/keyrings/roboparty-ego.gpg (apt signed-by)
gpg --export "${KEY_ID}" > "${OUT_DIR}/roboparty-ego.gpg"
# ASCII-armored public key for distribution / key rotation archive
gpg --armor --export "${KEY_ID}" > "${OUT_DIR}/roboparty-ego.asc"
# Private key to upload ONLY into GitHub Actions Secret ROBOPARTY_APT_GPG_PRIVATE_KEY
gpg --armor --export-secret-keys "${KEY_ID}" > "${OUT_DIR}/PRIVATE_DO_NOT_COMMIT.asc"
chmod 600 "${OUT_DIR}/PRIVATE_DO_NOT_COMMIT.asc"
chmod 644 "${OUT_DIR}/roboparty-ego.gpg" "${OUT_DIR}/roboparty-ego.asc"

cat <<EOF
=== RoboParty APT GPG Keypair Ready (${OUT_DIR}) ===
Key Fingerprint (ROBOPARTY_APT_GPG_KEY_ID):
  ${KEY_ID}

Next steps for repository owner / ops:
  1. Add GitHub Actions Secret ROBOPARTY_APT_GPG_KEY_ID = ${KEY_ID}
  2. Add GitHub Actions Secret ROBOPARTY_APT_GPG_PRIVATE_KEY = contents of ${OUT_DIR}/PRIVATE_DO_NOT_COMMIT.asc
  3. Publish ${OUT_DIR}/roboparty-ego.gpg to the APT server root & bake into host base images (/usr/share/keyrings/roboparty-ego.gpg)
  4. Move ${OUT_DIR}/PRIVATE_DO_NOT_COMMIT.asc to the company vault and delete the local copy.
  5. When rotating keys, keep the old public key in roboparty-ego.gpg for >= 90 days (DOC-EGO-SR 6.4).
EOF
