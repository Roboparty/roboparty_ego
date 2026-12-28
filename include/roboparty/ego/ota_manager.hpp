// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file ota_manager.hpp
 * @brief Firmware image validation, cross-process device locking, and OTA upgrade manager.
 */

#pragma once

#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace roboparty::ego {

/**
 * @brief Parsed metadata and checksum verification result for a firmware image file.
 */
struct FirmwareImageInfo {
    std::string path;            ///< Filesystem path to the firmware image.
    std::string extension;       ///< Lowercase file extension (".bin" or ".img").
    std::string target_model;    ///< Target model parsed from image header/script (e.g. "RPE1-2", "EGO", "WristCam", "UMI").
    std::string version;         ///< Firmware version string parsed from header or file name.
    std::string md5_hex;         ///< Lowercase 32-char MD5 hex digest of payload (SigmaStar EGO BIN format).
    uint64_t file_size = 0;      ///< Total file size in bytes.
    bool checksum_valid = false; ///< True when embedded checksum matches computed payload digest.
    bool script_valid = false;   ///< True when firmware header/upgrade script syntax is valid.
};

/**
 * @brief Parameters controlling an OTA firmware upgrade execution.
 */
struct OtaRequest {
    std::string image_path;                 ///< Path to the firmware image to flash.
    std::string topology_selector;          ///< Optional USB topology path/UID for multi-device hosts.
    std::string expected_model;             ///< Optional explicit target model override for validation.
    bool allow_downgrade = false;           ///< When false, rejects firmware versions lower than device version.
    bool dry_run = false;                   ///< When true, executes full validation and lock checks without flashing.
    std::string state_dir = "/var/lib/ego"; ///< Persistent state directory for locks and rotated OTA logs.
};

/**
 * @brief Structured progress event emitted for each OTA stage.
 */
struct OtaStageEvent {
    OtaStage stage = OtaStage::Prepare; ///< OTA execution stage.
    int percent = 0;                    ///< Stage completion percentage in [0, 100].
    std::string status;                 ///< Stage status ("started", "progress", "ok", "failed", "skipped_dry_run").
    std::string detail;                 ///< Human-readable stage diagnostic message.
};

/**
 * @brief Aggregated result of an OTA upgrade or dry-run invocation.
 */
struct OtaResult {
    ErrorCode code = ErrorCode::Ok;     ///< Result error code (ErrorCode::Ok on success).
    std::string message;                ///< Human-readable summary or error message.
    std::string device_sn;              ///< Serial number of the targeted device.
    std::string device_model;           ///< Model of the targeted device.
    std::string topology_uid;           ///< Resolved USB topology path/UID of the targeted device.
    std::string pre_firmware;           ///< Firmware version prior to upgrade.
    std::string target_firmware;        ///< Target firmware version parsed from image.
    std::string post_firmware;          ///< Firmware version observed after upgrade.
    bool dry_run = false;               ///< True if executed in dry-run mode.
    bool recovery_mode_used = false;    ///< True if device was upgraded via recovery mode.
    bool rolled_back = false;           ///< True if rollback was performed after a flash failure.
    std::vector<OtaStageEvent> stages;  ///< Ordered list of stage progress events.

    /**
     * @brief Check whether the OTA operation succeeded.
     * @return True if @ref code equals ErrorCode::Ok, false otherwise.
     */
    bool ok() const { return code == ErrorCode::Ok; }
};

/**
 * @brief Cross-process exclusive advisory file lock guarding device access.
 * @note Uses `<state_dir>/locks/ego-<sanitized_topology>.lock` so capture processes
 *       and `ego-cli ota` coordinate exclusively without racing.
 */
class ExclusiveDeviceLock {
public:
    ExclusiveDeviceLock() = default;

    /**
     * @brief Destructor automatically releases the lock if still held.
     * @note Side effects: closes the lock file descriptor/handle.
     */
    ~ExclusiveDeviceLock();

    ExclusiveDeviceLock(const ExclusiveDeviceLock&) = delete;
    ExclusiveDeviceLock& operator=(const ExclusiveDeviceLock&) = delete;

    /**
     * @brief Acquire a non-blocking exclusive lock for the specified device topology.
     * @param state_dir Persistent state directory (e.g. "/var/lib/ego").
     * @param topology_uid Canonical USB topology path or UID of the device.
     * @param owner_tag Diagnostic owner identifier written into the lock file.
     * @return Status::Ok if acquired, ErrorCode::DeviceBusy if already held by another process,
     *         or ErrorCode::IoError / ErrorCode::PermissionDenied on filesystem failure.
     * @note Side effects: creates `<state_dir>/locks/` if missing and holds an OS file lock until release().
     */
    Status acquire(const std::string& state_dir,
                   const std::string& topology_uid,
                   const std::string& owner_tag);

    /**
     * @brief Release the held OS file lock if currently acquired.
     * @note Idempotent; safe to call multiple times.
     */
    void release();

    /**
     * @brief Check whether this instance currently holds the lock.
     * @return True if the lock is currently held, false otherwise.
     */
    bool isHeld() const { return held_; }

    /**
     * @brief Return the resolved lock file path.
     * @return Absolute or relative lock file path string (empty before acquire()).
     */
    std::string lockPath() const { return lock_path_; }

private:
    bool held_ = false;
    std::string lock_path_;
#ifdef _WIN32
    void* handle_ = nullptr;
#else
    int fd_ = -1;
#endif
};

/**
 * @brief Compute a lowercase RFC 1321 MD5 hex digest without external crypto dependencies.
 * @param data Pointer to input buffer (may be nullptr only when @p len == 0).
 * @param len Number of bytes to hash.
 * @return 32-character lowercase hexadecimal MD5 string.
 * @note Pure function with no side effects.
 */
std::string computeMd5Hex(const uint8_t* data, size_t len);

/**
 * @brief Build a SigmaStar-compatible synthetic EGO `.bin` firmware buffer for validation.
 * @param model_tag Target model identifier embedded in header (e.g. "RPE1-2").
 * @param version_tag Version identifier embedded in header (e.g. "1.3.0").
 * @param extra_payload Optional body payload string (defaults to "EGO_FW_PAYLOAD").
 * @return Byte vector containing payload followed by a valid 32-byte ASCII MD5 trailer.
 * @note Pure function with no side effects.
 */
std::vector<uint8_t> buildTestEgoBinImage(const std::string& model_tag,
                                          const std::string& version_tag,
                                          const std::string& extra_payload = "EGO_FW_PAYLOAD");

/**
 * @brief Inspect and validate a firmware image file before flashing.
 * @param image_path Path to the candidate firmware image file.
 * @return Result containing parsed FirmwareImageInfo on success, or ErrorCode::InvalidArgument,
 *         ErrorCode::IoError, ErrorCode::ChecksumMismatch, or ErrorCode::CrossFlashRejected.
 * @note Performs read-only filesystem I/O.
 */
Result<FirmwareImageInfo> inspectFirmwareImage(const std::string& image_path);

/**
 * @brief High-level OTA firmware upgrade orchestrator with safety gates and log rotation.
 */
class OtaManager {
public:
    /**
     * @brief Construct an OtaManager bound to an EgoSdk instance.
     * @param sdk Reference to an initialized EgoSdk whose lifetime must exceed this manager.
     */
    explicit OtaManager(EgoSdk& sdk);

    /**
     * @brief Execute firmware validation, exclusive locking, flashing (unless dry-run), and logging.
     * @param req OTA request parameters including image path, topology selector, and flags.
     * @param progress_cb Optional callback invoked as each OTA stage advances.
     * @return OtaResult containing final ErrorCode, version transition info, and stage trace.
     * @note Side effects: acquires ExclusiveDeviceLock, appends to `<state_dir>/ota.log`, and
     *       when @p req.dry_run is false, flashes device firmware and reboots the target device.
     */
    OtaResult execute(const OtaRequest& req, OtaProgressCallback progress_cb = nullptr);

    /** @brief Maximum number of JSON-lines entries retained in `<state_dir>/ota.log`. */
    static constexpr size_t kMaxLogEntries = 10;

    /**
     * @brief Append a structured OTA record to `<state_dir>/ota.log` and rotate to at most kMaxLogEntries.
     * @param state_dir Persistent state directory (e.g. "/var/lib/ego").
     * @param result Completed OtaResult to serialize.
     * @param image_path Path to the firmware image used.
     * @param image_md5 Computed MD5 hex digest of the firmware image.
     * @return Status::Ok on success, or ErrorCode::IoError on write failure.
     * @note Side effects: creates @p state_dir if needed and atomically updates `<state_dir>/ota.log`.
     */
    static Status appendAndRotateOtaLog(const std::string& state_dir, const OtaResult& result,
                                        const std::string& image_path, const std::string& image_md5);

    /**
     * @brief Read all persisted OTA log lines from `<state_dir>/ota.log`.
     * @param state_dir Persistent state directory.
     * @return Ordered vector of JSON log lines (empty if the log file does not exist).
     * @note Performs read-only filesystem I/O.
     */
    static std::vector<std::string> readOtaLogEntries(const std::string& state_dir);

private:
    EgoSdk& sdk_;
};

} // namespace roboparty::ego
