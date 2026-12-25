#pragma once

#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace roboparty::ego {

struct FirmwareImageInfo {
    std::string path;
    std::string extension;       // ".bin" or ".img"
    std::string target_model;    // Parsed from image header/script (e.g. "RPE1-2" / "EGO" / "WristCam" / "UMI")
    std::string version;         // Parsed from header or filename
    std::string md5_hex;         // Computed MD5 of payload (SigmaStar EGO BIN format)
    uint64_t file_size = 0;
    bool checksum_valid = false;
    bool script_valid = false;
};

struct OtaRequest {
    std::string image_path;
    std::string topology_selector;     // Optional USB topology selector for multi-device hosts
    std::string expected_model;        // Optional explicit target model override
    bool allow_downgrade = false;      // REQ-EGO-SW-OTA-04 (default false)
    bool dry_run = false;              // RL-30: full validation/enumeration/lock check without flashing
    std::string state_dir = "/var/lib/roboparty/ego";
};

struct OtaStageEvent {
    OtaStage stage = OtaStage::Prepare;
    int percent = 0;
    std::string status; // "started", "progress", "ok", "failed", "skipped_dry_run"
    std::string detail;
};

struct OtaResult {
    ErrorCode code = ErrorCode::Ok;
    std::string message;
    std::string device_sn;
    std::string device_model;
    std::string topology_uid;
    std::string pre_firmware;
    std::string target_firmware;
    std::string post_firmware;
    bool dry_run = false;
    bool recovery_mode_used = false;
    bool rolled_back = false;
    std::vector<OtaStageEvent> stages;

    bool ok() const { return code == ErrorCode::Ok; }
};

// Cross-process exclusive device lock (REQ-EGO-SW-OTA-05 / RL-17).
// Shared path under <state_dir>/locks/ego-<sanitized_topology>.lock so capture programs
// and ego-cli coordinate exclusively without racing.
class ExclusiveDeviceLock {
public:
    ExclusiveDeviceLock() = default;
    ~ExclusiveDeviceLock();

    ExclusiveDeviceLock(const ExclusiveDeviceLock&) = delete;
    ExclusiveDeviceLock& operator=(const ExclusiveDeviceLock&) = delete;

    Status acquire(const std::string& state_dir,
                   const std::string& topology_uid,
                   const std::string& owner_tag);
    void release();
    bool isHeld() const { return held_; }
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

// Pure C++17 RFC 1321 MD5 helper (zero external crypto dependency).
std::string computeMd5Hex(const uint8_t* data, size_t len);

// Build a valid SigmaStar-compatible test EGO .bin image buffer (payload + 32-byte ASCII MD5 trailer).
std::vector<uint8_t> buildTestEgoBinImage(const std::string& model_tag,
                                          const std::string& version_tag,
                                          const std::string& extra_payload = "EGO_FW_PAYLOAD");

// Parse & validate firmware image file (extension, SigmaStar MD5 trailer, model & version metadata).
Result<FirmwareImageInfo> inspectFirmwareImage(const std::string& image_path);

// OTA manager implementing RL-16, RL-17, RL-18, RL-19, RL-30.
class OtaManager {
public:
    explicit OtaManager(EgoSdk& sdk);

    OtaResult execute(const OtaRequest& req, OtaProgressCallback progress_cb = nullptr);

    // Append structured OTA record to <state_dir>/ota.log and rotate keeping at most kMaxLogEntries (10).
    static constexpr size_t kMaxLogEntries = 10;
    static Status appendAndRotateOtaLog(const std::string& state_dir, const OtaResult& result,
                                        const std::string& image_path, const std::string& image_md5);
    static std::vector<std::string> readOtaLogEntries(const std::string& state_dir);

private:
    EgoSdk& sdk_;
};

} // namespace roboparty::ego
