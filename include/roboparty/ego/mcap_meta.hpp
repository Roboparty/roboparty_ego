#pragma once

#include "roboparty/ego/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace roboparty::ego {

struct StreamMetaDescriptor {
    std::string stream_name;          // e.g. "video_left", "video_right", "imu", "audio", "event"
    std::string codec_or_format;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t rate_hz_or_fps = 0;
    uint64_t frames_written = 0;
    uint64_t frames_dropped = 0;
    uint64_t first_device_ts_us = 0;
    uint64_t last_device_ts_us = 0;
};

struct CalibrationIndex {
    std::string camera_calib_file;    // Relative path or identifier (e.g. "calib/camera_align.yaml")
    std::string camera_calib_sha256;
    std::string imu_calib_file;       // Relative path or identifier (e.g. "calib/imu.yaml")
    std::string imu_calib_sha256;
};

// Cross-platform deterministic session metadata (REQ-EGO-SW-DATA-02..04 / RL-21).
// Identical field set & serialization across RDK X5, Orin NX, RK3588, and amd64 test hosts.
struct RecordingMetadata {
    uint32_t schema_version = 1;
    std::string session_id;
    std::string device_sn;
    std::string device_model;
    std::string firmware_version;
    std::string sdk_version;
    std::string started_at_utc;
    std::string finished_at_utc;
    std::string container_format = "mcap";
    std::string mcap_file;
    std::string session_state = "recording"; // "recording", "clean_closed", "unclean_shutdown", "low_space_safe_stop"
    bool unclean_shutdown = false;
    std::string shutdown_reason;
    CalibrationIndex calibration;
    std::vector<StreamMetaDescriptor> streams;
};

// MCAP safety & deterministic metadata manager (RL-06 / RL-21).
class McapMetaManager {
public:
    // Fixed 8-byte MCAP v0 magic header/footer ("\x89MCAP0\r\n")
    static constexpr size_t kMcapMagicSize = 8;
    static const uint8_t kMcapMagic[kMcapMagicSize];

    // Serialize deterministic cross-platform JSON (identical field ordering regardless of host OS/arch).
    static std::string serializeMetadataJson(const RecordingMetadata& meta);

    // Begin a recording session: writes MCAP header + initial metadata with session_state="recording"
    // and unclean_shutdown=true until explicitly finalized (power-loss safe default!).
    static Status beginSession(const std::string& session_dir, RecordingMetadata& meta);

    // Append an opaque MCAP record (with length prefix) flushed safely for power-loss readability.
    static Status appendRecord(const std::string& mcap_path, uint8_t opcode, const uint8_t* payload, size_t size);

    // Cleanly finalize session (writes MCAP footer magic + updates metadata to clean_closed or low_space_safe_stop).
    static Status finalizeSession(const std::string& session_dir,
                                  RecordingMetadata& meta,
                                  const std::string& close_state = "clean_closed",
                                  const std::string& reason = "");

    // Inspect an existing session directory after power loss or cable disconnect:
    //  - Verifies the MCAP file has valid magic header and readable complete records
    //  - Detects missing MCAP footer magic or unclosed metadata state
    //  - Marks metadata with unclean_shutdown=true so downstream scripts identify it (T08 / RL-21)
    struct InspectionResult {
        bool readable = false;
        bool has_valid_header = false;
        bool has_valid_footer = false;
        bool marked_unclean_shutdown = false;
        size_t readable_records = 0;
        std::string meta_path;
        std::string detail;
    };

    static InspectionResult inspectAndMarkPowerLoss(const std::string& session_dir,
                                                    const std::string& mcap_filename);
};

} // namespace roboparty::ego
