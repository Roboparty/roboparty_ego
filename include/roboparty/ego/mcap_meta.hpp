// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file mcap_meta.hpp
 * @brief Power-loss-safe MCAP recording container helpers and deterministic session metadata.
 */

#pragma once

#include "roboparty/ego/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace roboparty::ego {

/**
 * @brief Per-stream metadata summary recorded in session metadata JSON.
 */
struct StreamMetaDescriptor {
    std::string stream_name;          ///< Logical stream name (e.g. "video_left", "video_right", "imu", "audio", "event").
    std::string codec_or_format;      ///< Pixel, compression, or sample format string.
    uint32_t width = 0;               ///< Video frame width in pixels (0 for non-video streams).
    uint32_t height = 0;              ///< Video frame height in pixels (0 for non-video streams).
    uint32_t rate_hz_or_fps = 0;      ///< Nominal sample rate in Hz or frame rate in FPS.
    uint64_t frames_written = 0;      ///< Total frames/records written to the container.
    uint64_t frames_dropped = 0;      ///< Total frames detected as dropped.
    uint64_t first_device_ts_us = 0;  ///< Device timestamp (microseconds) of the first record.
    uint64_t last_device_ts_us = 0;   ///< Device timestamp (microseconds) of the last record.
};

/**
 * @brief Calibration file references and SHA256 digests bound to a recording session.
 */
struct CalibrationIndex {
    std::string camera_calib_file;    ///< Relative path or identifier (e.g. "calib/camera_align.yaml").
    std::string camera_calib_sha256;  ///< Hex-encoded SHA256 digest of camera calibration data.
    std::string imu_calib_file;       ///< Relative path or identifier (e.g. "calib/imu.yaml").
    std::string imu_calib_sha256;     ///< Hex-encoded SHA256 digest of IMU calibration data.
};

/**
 * @brief Cross-platform deterministic session metadata structure.
 * @note Maintains identical field set and serialization order across ARM64 targets and amd64 hosts.
 */
struct RecordingMetadata {
    uint32_t schema_version = 1;            ///< Metadata JSON schema revision.
    std::string session_id;                 ///< Unique recording session identifier.
    std::string device_sn;                  ///< Source EGO device serial number.
    std::string device_model;               ///< Canonical device model string.
    std::string firmware_version;           ///< Device firmware version at recording start.
    std::string sdk_version;                ///< Host SDK package version.
    std::string started_at_utc;             ///< ISO-8601 UTC start timestamp.
    std::string finished_at_utc;            ///< ISO-8601 UTC finish timestamp (empty while active).
    std::string container_format = "mcap";  ///< Container format identifier ("mcap").
    std::string mcap_file;                  ///< Relative MCAP file name inside the session directory.
    std::string session_state = "recording";///< Lifecycle state ("recording", "clean_closed", "unclean_shutdown", "low_space_safe_stop").
    bool unclean_shutdown = false;          ///< True if the session was not cleanly finalized.
    std::string shutdown_reason;            ///< Human-readable close or fault reason.
    CalibrationIndex calibration;           ///< Associated camera and IMU calibration index.
    std::vector<StreamMetaDescriptor> streams; ///< Per-stream recording statistics.
};

/**
 * @brief Manager for power-loss-safe MCAP file lifecycle and deterministic JSON metadata.
 */
class McapMetaManager {
public:
    /** @brief Byte length of the MCAP v0 magic header/footer sequence. */
    static constexpr size_t kMcapMagicSize = 8;
    /** @brief Fixed 8-byte MCAP v0 magic header/footer ("\x89MCAP0\r\n"). */
    static const uint8_t kMcapMagic[kMcapMagicSize];

    /**
     * @brief Serialize recording metadata into deterministic cross-platform JSON.
     * @param meta Session metadata struct to serialize.
     * @return Compact JSON string with fixed key ordering independent of OS/architecture.
     * @note Pure function with no filesystem side effects.
     */
    static std::string serializeMetadataJson(const RecordingMetadata& meta);

    /**
     * @brief Initialize a new recording session directory, MCAP header, and initial metadata file.
     * @param session_dir Target directory path for the session; created if it does not exist.
     * @param meta In/out session metadata; updated with session_state="recording" and unclean_shutdown=true.
     * @return Status::Ok on success, or ErrorCode::IoError / ErrorCode::InvalidArgument on failure.
     * @note Side effects: creates @p session_dir, writes the MCAP file header, and persists metadata.json
     *       marked unclean_shutdown=true by default so unexpected power loss is always detectable.
     */
    static Status beginSession(const std::string& session_dir, RecordingMetadata& meta);

    /**
     * @brief Append a length-prefixed opaque MCAP record and flush it for power-loss readability.
     * @param mcap_path Path to an initialized MCAP file.
     * @param opcode MCAP record opcode byte.
     * @param payload Pointer to record payload bytes (may be nullptr only when @p size == 0).
     * @param size Payload length in bytes.
     * @return Status::Ok on success, or ErrorCode::InvalidArgument / ErrorCode::IoError on failure.
     * @note Side effects: appends binary record bytes to @p mcap_path and flushes output stream.
     */
    static Status appendRecord(const std::string& mcap_path, uint8_t opcode, const uint8_t* payload, size_t size);

    /**
     * @brief Cleanly finalize a recording session by appending the MCAP footer magic and updating metadata.
     * @param session_dir Session directory containing the MCAP file and metadata.json.
     * @param meta In/out session metadata updated with final state, reason, and unclean_shutdown=false.
     * @param close_state Final session state string (default "clean_closed", e.g. "low_space_safe_stop").
     * @param reason Optional human-readable close reason.
     * @return Status::Ok on success, or ErrorCode::IoError / ErrorCode::InvalidArgument on failure.
     * @note Side effects: appends 8-byte MCAP footer magic and rewrites metadata.json on disk.
     */
    static Status finalizeSession(const std::string& session_dir,
                                  RecordingMetadata& meta,
                                  const std::string& close_state = "clean_closed",
                                  const std::string& reason = "");

    /**
     * @brief Diagnostic outcome returned by inspectAndMarkPowerLoss().
     */
    struct InspectionResult {
        bool readable = false;                ///< True when header is valid and records can be parsed sequentially.
        bool has_valid_header = false;        ///< True when the leading 8-byte MCAP magic matches.
        bool has_valid_footer = false;        ///< True when the trailing 8-byte MCAP magic matches.
        bool marked_unclean_shutdown = false; ///< True when metadata was confirmed/updated as unclean_shutdown.
        size_t readable_records = 0;          ///< Number of complete records parsed before EOF or truncation.
        std::string meta_path;                ///< Path to the session metadata.json file.
        std::string detail;                   ///< Human-readable inspection summary.
    };

    /**
     * @brief Inspect an existing session directory after power loss or unexpected cable disconnect.
     * @param session_dir Directory containing the MCAP file and metadata.json.
     * @param mcap_filename MCAP file name relative to @p session_dir.
     * @return InspectionResult describing header/footer validity, readable record count, and metadata status.
     * @note Side effects: if the MCAP footer is missing or metadata indicates an unclosed session,
     *       rewrites metadata.json to mark unclean_shutdown=true so downstream pipelines flag it.
     */
    static InspectionResult inspectAndMarkPowerLoss(const std::string& session_dir,
                                                    const std::string& mcap_filename);
};

} // namespace roboparty::ego
