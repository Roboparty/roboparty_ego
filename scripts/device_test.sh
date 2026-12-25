#!/usr/bin/env bash
# Stage 6 CI gate: device-test on self-hosted ARM64 hardware runner (DOC-EGO-SR 6.3 L232 / RL-11 / RL-28 / RL-30).
# Verifies non-root enumeration, SN/version consistency & latency budgets (<=3s / <=1s), diag, and safe OTA dry-run.
set -euo pipefail

OTA_DRYRUN_IMAGE="${OTA_DRYRUN_IMAGE:-}"
REQUIRE_NON_ROOT="${REQUIRE_NON_ROOT:-1}"
ALLOW_NO_TF_CARD="${ALLOW_NO_TF_CARD:-0}"

if [ "${REQUIRE_NON_ROOT}" = "1" ] && [ "$(id -u)" -eq 0 ]; then
    echo "ERROR: device-test MUST run as a non-root user to verify RL-11 (no sudo mask)." >&2
    exit 1
fi

echo "[device-test] Running ego-cli diag --json..."
DIAG_RC=0
DIAG_OUT="$(ego-cli diag --json)" || DIAG_RC=$?
echo "${DIAG_OUT}"
if [ "${DIAG_RC}" -ne 0 ]; then
    if [ "${ALLOW_NO_TF_CARD}" = "1" ] &&
       printf '%s\n' "${DIAG_OUT}" | grep -q '"fault_class":"tf_card_non_compliant"' &&
       printf '%s\n' "${DIAG_OUT}" | grep -q '"udev_rule_present":true' &&
       printf '%s\n' "${DIAG_OUT}" | grep -q '"accessible":true' &&
       printf '%s\n' "${DIAG_OUT}" | grep -q '"inserted":false'; then
        echo "[device-test] WARN: No TF card inserted (ALLOW_NO_TF_CARD=1); udev/enumeration/permissions verified OK."
    else
        echo "ERROR: ego-cli diag --json failed (exit=${DIAG_RC})" >&2
        exit "${DIAG_RC}"
    fi
fi

echo "[device-test] Checking ego-cli version --json x10 latency (<=1000 ms avg, RL-28) & consistency (T05)..."
FIRST_VER=""
TOTAL_VER_MS=0
for i in $(seq 1 10); do
    t0="$(date +%s%3N)"
    out="$(ego-cli version --json)"
    t1="$(date +%s%3N)"
    elapsed=$((t1 - t0))
    TOTAL_VER_MS=$((TOTAL_VER_MS + elapsed))
    if [ "${i}" -eq 1 ]; then
        FIRST_VER="${out}"
    elif [ "${out}" != "${FIRST_VER}" ]; then
        echo "ERROR: ego-cli version --json output drifted on iteration ${i}" >&2
        exit 1
    fi
done
AVG_VER_MS=$((TOTAL_VER_MS / 10))
echo "[device-test] version avg latency = ${AVG_VER_MS} ms"
if [ "${AVG_VER_MS}" -gt 1000 ]; then
    echo "ERROR: RL-28 latency violation: ego-cli version avg ${AVG_VER_MS} ms > 1000 ms" >&2
    exit 1
fi

echo "[device-test] Checking ego-cli sn x20 consistency (T05) & latency (<=3000 ms avg, RL-28)..."
FIRST_SN=""
TOTAL_SN_MS=0
for i in $(seq 1 20); do
    t0="$(date +%s%3N)"
    sn_out="$(ego-cli sn --quiet)"
    t1="$(date +%s%3N)"
    elapsed=$((t1 - t0))
    TOTAL_SN_MS=$((TOTAL_SN_MS + elapsed))
    if [ -z "${sn_out}" ]; then
        echo "ERROR: Empty SN on iteration ${i}" >&2
        exit 1
    fi
    if [ "${i}" -eq 1 ]; then
        FIRST_SN="${sn_out}"
    elif [ "${sn_out}" != "${FIRST_SN}" ]; then
        echo "ERROR: SN mismatch on iteration ${i}: expected '${FIRST_SN}', got '${sn_out}'" >&2
        exit 1
    fi
done
AVG_SN_MS=$((TOTAL_SN_MS / 20))
echo "[device-test] sn avg latency = ${AVG_SN_MS} ms, SN = ${FIRST_SN}"
if [ "${AVG_SN_MS}" -gt 3000 ]; then
    echo "ERROR: RL-28 latency violation: ego-cli sn avg ${AVG_SN_MS} ms > 3000 ms" >&2
    exit 1
fi

if [ -n "${OTA_DRYRUN_IMAGE}" ]; then
    if [ ! -f "${OTA_DRYRUN_IMAGE}" ]; then
        echo "ERROR: OTA_DRYRUN_IMAGE not found: ${OTA_DRYRUN_IMAGE}" >&2
        exit 1
    fi
    echo "[device-test] Running safe OTA dry-run (RL-30: no Flash erase/wear)..."
    DRY_OUT="$(ego-cli ota --image "${OTA_DRYRUN_IMAGE}" --dry-run --json)"
    echo "${DRY_OUT}"
    printf '%s\n' "${DRY_OUT}" | grep -q '"dry_run":true'
    printf '%s\n' "${DRY_OUT}" | grep -q '"ok":true'
else
    echo "ERROR: OTA_DRYRUN_IMAGE is required for CI device-test OTA dry-run gate (RL-30 / SUP-24)." >&2
    exit 1
fi

echo "PASS: device-test passed (non-root, diag, version/sn latency & consistency, OTA dry-run)"
