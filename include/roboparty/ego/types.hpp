// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file types.hpp
 * @brief Core enumerations, data transfer structs, error wrappers, and SemVer utilities for RoboParty EGO.
 */

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace roboparty::ego {

/**
 * @brief Fixed process exit codes returned by `ego-cli`.
 */
enum class ExitCode : int {
    Ok = 0,                     ///< Command completed successfully.
    GeneralError = 1,           ///< Generic runtime, I/O, or device busy failure.
    InvalidArgs = 2,            ///< Invalid CLI options or ambiguous multi-device selection.
    DeviceNotFound = 3,         ///< No matching EGO device discovered.
    PermissionDenied = 4,       ///< USB permission denied (check /etc/udev/rules.d/90-ego.rules).
    VersionOrModelMismatch = 5, ///< Cross-flash, unauthorized downgrade, or SDK/model mismatch.
};

/**
 * @brief Machine-readable SDK error codes for JSON output and programmatic handling.
 */
enum class ErrorCode {
    Ok = 0,                  ///< Success.
    UnknownError,            ///< Unclassified error.
    InvalidArgument,         ///< Invalid input parameter or ambiguous selector.
    DeviceNotFound,          ///< Target device not present.
    PermissionDenied,        ///< Insufficient OS permission to open device or state path.
    ProtocolUnsupported,     ///< Device firmware does not support requested command.
    ModelMismatch,           ///< Firmware image model does not match connected device.
    CrossFlashRejected,      ///< Firmware image extension/format incompatible with device family.
    DowngradeNotAllowed,     ///< Target firmware version is older than current without override.
    ChecksumMismatch,        ///< Firmware image checksum verification failed.
    DeviceBusy,              ///< Device is locked by another process or actively recording.
    StorageSwitchForbidden,  ///< Attempted to change storage location during active recording.
    ConfigReadbackMismatch,  ///< Device readback configuration differed from written values.
    TfCardNonCompliant,      ///< TF card missing, wrong filesystem, or below speed requirement.
    TfCardLowSpace,          ///< TF card free space below safe operating threshold.
    SdkVersionMismatch,      ///< Runtime SDK version incompatible with wrapper expectations.
    BackendUnavailable,      ///< Production OrbbecSDK backend not compiled or failed to initialize.
    OtaStagePrepareFailed,   ///< OTA failed during Prepare stage.
    OtaStageTransferFailed,  ///< OTA failed during Transfer stage.
    OtaStageVerifyFailed,    ///< OTA failed during Verify stage.
    OtaStageWriteFailed,     ///< OTA failed during Write stage.
    OtaStageRebootFailed,    ///< OTA failed during Reboot/re-enumeration stage.
    OtaRollbackFailed,       ///< Post-failure firmware rollback failed.
    IoError,                 ///< Filesystem or stream I/O error.
};

/**
 * @brief Convert an ErrorCode enum value to its canonical snake_case string name.
 * @param code Error code enum value.
 * @return Stable string identifier (e.g. "ok", "device_not_found").
 * @note Pure function with no side effects.
 */
std::string toString(ErrorCode code);

/**
 * @brief Map an SDK ErrorCode to the corresponding fixed CLI ExitCode.
 * @param code Error code enum value.
 * @return ExitCode in [0, 5] matching `ego-cli` exit status contract.
 * @note Pure function with no side effects.
 */
ExitCode toExitCode(ErrorCode code);

/**
 * @brief Known Orbbec / SigmaStar USB VID/PID device classifications.
 */
enum class DeviceKind {
    Unknown = 0,   ///< Unrecognized USB VID/PID.
    Ego,           ///< 2bc5:1201 (RPE1-2 stereo EGO).
    Umi,           ///< 2bc5:1202 (UMI - uses .img, not .bin).
    WristCam,      ///< 2bc5:1203 (WristCam - uses .bin, distinct model from EGO).
    EgoPro,        ///< 2bc5:1204 / 2bc5:1211 (uses .img).
    EgoD3B,        ///< 2bc5:1207.
    RecoveryRom,   ///< 1b20:0300 (SigmaStar ROM recovery / yellow LED).
    RecoveryUboot, ///< 1b20:0301 (SigmaStar U-Boot recovery / yellow LED).
};

/**
 * @brief Convert a DeviceKind enum value to its human-readable model class string.
 * @param kind DeviceKind enum value.
 * @return Canonical string identifier.
 * @note Pure function with no side effects.
 */
std::string toString(DeviceKind kind);

/**
 * @brief Classify a USB device from its 16-bit Vendor ID and Product ID.
 * @param vid USB Vendor ID (e.g. 0x2bc5 or 0x1b20).
 * @param pid USB Product ID (e.g. 0x1201 or 0x0300).
 * @return Matching DeviceKind, or DeviceKind::Unknown if unrecognized.
 * @note Pure function with no side effects.
 */
DeviceKind classifyUsbIds(uint16_t vid, uint16_t pid);

/**
 * @brief Check whether a DeviceKind represents a normal RPE1-2 EGO target device.
 * @param kind DeviceKind enum value.
 * @return True if @p kind is DeviceKind::Ego, false otherwise.
 * @note Pure function with no side effects.
 */
bool isEgoTargetKind(DeviceKind kind);

/**
 * @brief Check whether a DeviceKind represents a SigmaStar ROM/U-Boot recovery device.
 * @param kind DeviceKind enum value.
 * @return True if @p kind is RecoveryRom or RecoveryUboot, false otherwise.
 * @note Pure function with no side effects.
 */
bool isRecoveryKind(DeviceKind kind);

/**
 * @brief Negotiated USB link speed tiers.
 */
enum class UsbSpeed {
    Unknown = 0,       ///< Link speed unavailable.
    Low_1_5Mbps,       ///< USB 1.0 Low Speed (1.5 Mbps).
    Full_12Mbps,       ///< USB 1.1 Full Speed (12 Mbps).
    High_480Mbps,      ///< USB 2.0 High Speed (480 Mbps) — baseline link for RPE1-2.
    Super_5Gbps,       ///< USB 3.0 SuperSpeed (5 Gbps).
    SuperPlus_10Gbps,  ///< USB 3.1/3.2 SuperSpeed+ (10 Gbps).
};

/**
 * @brief Convert a UsbSpeed enum value to a descriptive string.
 * @param speed USB link speed enum value.
 * @return Human-readable speed string (e.g. "usb2_high_480mbps").
 * @note Pure function with no side effects.
 */
std::string toString(UsbSpeed speed);

/**
 * @brief Return the nominal wire rate in Mbps for a UsbSpeed tier.
 * @param speed USB link speed enum value.
 * @return Nominal link speed in Mbps (0 for Unknown, up to 10000 for SuperPlus_10Gbps).
 * @note Pure function with no side effects.
 */
uint32_t usbSpeedMbps(UsbSpeed speed);

/**
 * @brief Device work state mirroring OrbbecSDK OBEgoWorkState plus host-side RecoveryMode.
 */
enum class EgoWorkState {
    Unknown = -1,        ///< State could not be queried.
    Booting = 0,         ///< Device is booting.
    SelfTesting = 1,     ///< Power-on self-test in progress.
    Ready = 2,           ///< Idle and ready to record or accept commands.
    RecordCountdown = 3, ///< Countdown before active recording begins.
    Recording = 4,       ///< Actively recording.
    StoppingRecord = 5,  ///< Stopping active recording.
    Saving = 6,          ///< Flushing and finalizing recording files.
    FwUpgrading = 7,     ///< Firmware OTA upgrade in progress.
    ShuttingDown = 8,    ///< Device shutting down.
    Fault = 9,           ///< Device fault state.
    RecordSaved = 10,    ///< Recording successfully saved.
    RecoveryMode = 100,  ///< Host-detected SigmaStar recovery mode.
};

/**
 * @brief Convert an EgoWorkState enum value to its canonical string identifier.
 * @param state Work state enum value.
 * @return Lowercase string name (e.g. "ready", "recording", "recovery_mode").
 * @note Pure function with no side effects.
 */
std::string toString(EgoWorkState state);

/**
 * @brief Inferred physical LED light-language status for diagnostics.
 */
enum class EgoLedState {
    Unknown = 0,    ///< LED state cannot be inferred.
    Ready,          ///< Solid ready indicator.
    Recording,      ///< Active recording indicator.
    StoppedOrSaved, ///< Recording stopped / saved indicator.
    RecoveryYellow, ///< Yellow LED indicating recovery mode.
    Fault,          ///< Fault / error indicator.
};

/**
 * @brief Convert an EgoLedState enum value to its canonical string identifier.
 * @param led LED state enum value.
 * @return Lowercase string name.
 * @note Pure function with no side effects.
 */
std::string toString(EgoLedState led);

/**
 * @brief Infer physical LED state from device work state and recovery flag.
 * @param work_state Reported EgoWorkState.
 * @param in_recovery_mode True if device is in SigmaStar recovery mode.
 * @return Corresponding EgoLedState value.
 * @note Pure function with no side effects.
 */
EgoLedState inferLedState(EgoWorkState work_state, bool in_recovery_mode);

/** @name Device Error Flag Bitmasks (mirroring OrbbecSDK OBEgoErrorFlag) */
///@{
constexpr uint64_t kEgoErrNone = 0ULL;
constexpr uint64_t kEgoErrStorageNotFound = 1ULL << 7;
constexpr uint64_t kEgoErrStorageReadOnly = 1ULL << 8;
constexpr uint64_t kEgoErrStorageLowSpace = 1ULL << 9;
constexpr uint64_t kEgoErrStorageFull = 1ULL << 10;
constexpr uint64_t kEgoErrStorageWrite = 1ULL << 11;
constexpr uint64_t kEgoErrFileSave = 1ULL << 12;
constexpr uint64_t kEgoErrPower = 1ULL << 13;
constexpr uint64_t kEgoErrOverTemp = 1ULL << 14;
constexpr uint64_t kEgoErrFwUpgrade = 1ULL << 18;
constexpr uint64_t kEgoErrRecordAborted = 1ULL << 19;
///@}

/**
 * @brief Snapshot of device operational state, storage free bytes, and error flags.
 */
struct EgoStateReport {
    uint32_t protocol_version = 1;            ///< State report protocol version.
    uint32_t sequence = 0;                    ///< Monotonic report sequence number.
    EgoWorkState work_state = EgoWorkState::Unknown; ///< Current device work state.
    uint32_t state_flags = 0;                 ///< Raw backend state flags bitmask.
    uint64_t error_flags = kEgoErrNone;       ///< Active kEgoErr* bitmask.
    uint64_t storage_free_bytes = 0;          ///< Free bytes on device storage.
    uint64_t recording_duration_ms = 0;       ///< Active recording duration in milliseconds.
    bool recording_duration_valid = false;    ///< True when @ref recording_duration_ms is valid.
    bool in_recovery_mode = false;            ///< True if device is enumerated in recovery mode.
    bool triggered_by_physical_button = false;///< True when transition originated from physical button.

    /**
     * @brief Compute the inferred physical LED light-language state.
     * @return EgoLedState corresponding to @ref work_state and @ref in_recovery_mode.
     */
    EgoLedState ledState() const {
        return inferLedState(work_state, in_recovery_mode);
    }

    /**
     * @brief Check whether recording or recording finalization is currently active.
     * @return True during RecordCountdown, Recording, StoppingRecord, or Saving; false otherwise.
     */
    bool isRecordingActive() const {
        return work_state == EgoWorkState::RecordCountdown ||
               work_state == EgoWorkState::Recording ||
               work_state == EgoWorkState::StoppingRecord ||
               work_state == EgoWorkState::Saving;
    }
};

/**
 * @brief Shared USB device enumeration descriptor used by SDK and `ego-cli`.
 */
struct DeviceDescriptor {
    std::string uid;               ///< OrbbecSDK UID or USB topology path (e.g. "usb-1-2.3").
    std::string usb_topology_path; ///< Canonical USB port path for multi-device differentiation.
    std::string serial_number;     ///< Device serial number.
    std::string model;             ///< Canonical model name (e.g. "RPE1-2", "EGO", "WristCam", "UMI").
    std::string firmware_version;  ///< Device firmware string (e.g. "1.2.0" or "recovery").
    uint16_t vid = 0;              ///< USB Vendor ID.
    uint16_t pid = 0;              ///< USB Product ID.
    DeviceKind kind = DeviceKind::Unknown;  ///< Classified device kind.
    UsbSpeed usb_speed = UsbSpeed::Unknown; ///< Negotiated USB link speed.
    bool in_recovery_mode = false; ///< True if device is in SigmaStar recovery mode.
    bool accessible = true;        ///< False if udev rules or permissions prevent opening the device.
    ErrorCode access_error = ErrorCode::Ok; ///< Specific error encountered when opening failed.
};

/**
 * @brief Logical multi-stream channels exposed by EGO.
 */
enum class StreamType {
    VideoLeft = 0,  ///< Left stereo video stream.
    VideoRight = 1, ///< Right stereo video stream.
    Imu = 2,        ///< 9-DoF IMU telemetry stream.
    Audio = 3,      ///< Audio stream.
    Event = 4,      ///< Device event/button notification stream.
};

/**
 * @brief Convert a StreamType enum value to its canonical lowercase name.
 * @param type StreamType enum value.
 * @return String name ("video_left", "video_right", "imu", "audio", "event", or "unknown").
 * @note Pure function with no side effects.
 */
std::string toString(StreamType type);

/**
 * @brief Zero-copy view of a single stream frame backed by SDK buffer ownership.
 * @note @ref device_timestamp_us is always the device hardware timestamp and is never overwritten by host clock.
 */
struct FrameView {
    StreamType stream_type = StreamType::VideoLeft; ///< Channel type of this frame.
    uint64_t sequence = 0;                          ///< Per-stream frame sequence counter.
    uint64_t device_timestamp_us = 0;               ///< Hardware device timestamp in microseconds.
    uint64_t host_recv_timestamp_us = 0;            ///< Diagnostic host arrival timestamp in microseconds.
    uint32_t width = 0;                             ///< Frame width in pixels (0 for non-video).
    uint32_t height = 0;                            ///< Frame height in pixels (0 for non-video).
    uint32_t stride_bytes = 0;                      ///< Row stride in bytes (0 for non-video).
    std::string pixel_or_sample_format;             ///< Pixel or sample format identifier.
    const uint8_t* data = nullptr;                  ///< Zero-copy pointer into underlying SDK buffer.
    size_t size_bytes = 0;                          ///< Valid payload size in bytes.
    std::shared_ptr<const void> owner;              ///< Reference-counted owner keeping @ref data alive.
};

/**
 * @brief Raw TF card status and performance metrics reported by the device.
 */
struct TfCardStatus {
    bool inserted = false;            ///< True if a TF card is detected.
    bool is_micro_sdxc = false;       ///< True if card conforms to microSDXC.
    std::string filesystem;           ///< Detected filesystem string (expected "exfat").
    double sustained_write_mbps = 0.0;///< Measured sustained write throughput in MB/s.
    bool write_speed_measured = true; ///< False when firmware reports capacity without write-speed metrics.
    uint64_t total_bytes = 0;         ///< Total card capacity in bytes.
    uint64_t free_bytes = 0;          ///< Remaining free bytes on the card.
    bool read_only = false;           ///< True if filesystem is mounted read-only.
    bool write_error = false;         ///< True if write errors have been flagged.
};

/**
 * @brief Result of evaluating TfCardStatus against TfCardPolicy thresholds.
 */
struct TfCardComplianceResult {
    bool compliant = false;          ///< True if card meets all recording prerequisites.
    bool low_space_warning = false;  ///< True if free space is below warning threshold.
    bool requires_safe_stop = false; ///< True if free space is below safe finalization threshold.
    std::vector<std::string> reasons;///< Human-readable compliance failures or warnings.
};

/**
 * @brief Recording storage destination selector.
 */
enum class StorageLocation {
    SdCard = 0, ///< Record onto device-local TF/microSDXC card.
    Host = 1,   ///< Stream and record onto host filesystem.
};

/**
 * @brief Convert a StorageLocation enum value to its canonical lowercase name.
 * @param loc StorageLocation enum value.
 * @return "sd_card", "host", or "unknown".
 * @note Pure function with no side effects.
 */
std::string toString(StorageLocation loc);

/**
 * @brief Recording container format selector.
 */
enum class ContainerFormat {
    Mcap = 0, ///< MCAP container format (default).
    Mp4 = 1,  ///< MP4 video container format.
};

/**
 * @brief Convert a ContainerFormat enum value to its canonical lowercase name.
 * @param fmt ContainerFormat enum value.
 * @return "mcap", "mp4", or "unknown".
 * @note Pure function with no side effects.
 */
std::string toString(ContainerFormat fmt);

/**
 * @brief Full capture and recording configuration parameters.
 */
struct RecordingConfig {
    uint32_t video_width = 1600;                           ///< Video width in pixels (default 1600).
    uint32_t video_height = 1300;                          ///< Video height in pixels (default 1300).
    uint32_t video_fps = 30;                               ///< Video frame rate in FPS (default 30).
    uint32_t imu_sample_rate_hz = 200;                     ///< 9-DoF IMU sample rate in Hz (default 200).
    ContainerFormat container_format = ContainerFormat::Mcap; ///< Output container format.
    uint32_t split_duration_min = 5;                       ///< Recording split segment duration in minutes.
    StorageLocation storage_location = StorageLocation::SdCard; ///< Storage destination.
    bool audio_enabled = true;                             ///< Whether audio recording is enabled.
    std::string recording_directory;                       ///< Optional target recording directory.
    std::string recording_filename;                        ///< Optional target recording file name.
};

/**
 * @brief Partial update patch applied on top of current RecordingConfig.
 * @note Unset `std::optional` fields preserve the device's existing configuration values.
 */
struct RecordingConfigPatch {
    std::optional<uint32_t> video_width;
    std::optional<uint32_t> video_height;
    std::optional<uint32_t> video_fps;
    std::optional<uint32_t> imu_sample_rate_hz;
    std::optional<ContainerFormat> container_format;
    std::optional<uint32_t> split_duration_min;
    std::optional<StorageLocation> storage_location;
    std::optional<bool> audio_enabled;
    std::optional<std::string> recording_directory;
    std::optional<std::string> recording_filename;
};

/**
 * @brief Result of USB link bandwidth estimation and automatic degradation planning.
 */
struct BandwidthAssessment {
    UsbSpeed link_speed = UsbSpeed::High_480Mbps; ///< Detected USB link speed.
    double estimated_mbps = 0.0;                  ///< Estimated aggregate stream throughput in Mbps.
    double budget_mbps = 320.0;                   ///< Practical payload budget in Mbps.
    bool degraded = false;                        ///< True if @ref effective_config was downgraded from requested.
    bool fps_warning = false;                     ///< True if bandwidth margins risk FPS drops.
    RecordingConfig effective_config;             ///< Resulting safe configuration to apply.
    std::vector<std::string> warnings;            ///< Human-readable diagnostic warnings.
};

/**
 * @brief Generic value-or-error wrapper returned by SDK operations.
 * @tparam T Value type carried when @ref code equals ErrorCode::Ok.
 */
template <typename T>
struct Result {
    ErrorCode code = ErrorCode::Ok; ///< Operation error code.
    std::string message;            ///< Optional diagnostic or error description.
    T value{};                      ///< Result payload (valid when ok() is true).

    /**
     * @brief Check whether the result represents success.
     * @return True when @ref code == ErrorCode::Ok, false otherwise.
     */
    bool ok() const { return code == ErrorCode::Ok; }

    /**
     * @brief Construct a successful Result wrapping @p val.
     * @param val Result payload to move into the wrapper.
     * @param msg Optional informational message.
     * @return Result<T> with ErrorCode::Ok.
     */
    static Result<T> success(T val, std::string msg = {}) {
        Result<T> r;
        r.code = ErrorCode::Ok;
        r.message = std::move(msg);
        r.value = std::move(val);
        return r;
    }

    /**
     * @brief Construct a failed Result with the specified error code and message.
     * @param c Non-Ok ErrorCode describing the failure.
     * @param msg Human-readable diagnostic message.
     * @return Result<T> with default-initialized value and error metadata.
     */
    static Result<T> failure(ErrorCode c, std::string msg) {
        Result<T> r;
        r.code = c;
        r.message = std::move(msg);
        return r;
    }
};

/**
 * @brief Void-payload status wrapper returned by SDK commands.
 */
struct Status {
    ErrorCode code = ErrorCode::Ok; ///< Operation error code.
    std::string message;            ///< Optional diagnostic or error description.

    /**
     * @brief Check whether the command succeeded.
     * @return True when @ref code == ErrorCode::Ok, false otherwise.
     */
    bool ok() const { return code == ErrorCode::Ok; }

    /**
     * @brief Construct a successful Status.
     * @param msg Optional informational message.
     * @return Status with ErrorCode::Ok.
     */
    static Status success(std::string msg = {}) {
        return Status{ErrorCode::Ok, std::move(msg)};
    }

    /**
     * @brief Construct a failed Status with an error code and diagnostic message.
     * @param c Non-Ok ErrorCode describing the failure.
     * @param msg Human-readable error message.
     * @return Failed Status instance.
     */
    static Status failure(ErrorCode c, std::string msg) {
        return Status{c, std::move(msg)};
    }
};

/**
 * @brief Semantic version helper supporting 3-part and 4-part versions (e.g. "1.2.11.04").
 */
struct SemVer {
    int major = 0;      ///< Major version component.
    int minor = 0;      ///< Minor version component.
    int patch = 0;      ///< Patch version component.
    int build = 0;      ///< Optional 4th build component.
    bool valid = false; ///< True when parsed from a valid version string.

    /**
     * @brief Parse a version string (with optional leading 'v'/'V' and suffixes) into SemVer.
     * @param text Input version string (e.g. "v2.9.0-4" or "1.2.11.04").
     * @return Parsed SemVer with @ref valid set to true on success, false on parse failure.
     * @note Pure function with no side effects.
     */
    static SemVer parse(const std::string& text);

    /**
     * @brief Three-way lexicographical comparison against another SemVer.
     * @param other Other SemVer to compare against.
     * @return -1 if `*this < other`, 0 if equal, +1 if `*this > other`.
     * @note Pure function with no side effects.
     */
    int compare(const SemVer& other) const;

    bool operator<(const SemVer& other) const { return compare(other) < 0; }
    bool operator==(const SemVer& other) const { return compare(other) == 0; }
    bool operator>(const SemVer& other) const { return compare(other) > 0; }
    bool operator>=(const SemVer& other) const { return compare(other) >= 0; }
};

/**
 * @brief Return the current wall-clock timestamp formatted in ISO-8601 UTC (`YYYY-MM-DDTHH:MM:SSZ`).
 * @return UTC timestamp string.
 * @note Reads system wall clock; no persistent side effects.
 */
std::string utcNowIso8601();

} // namespace roboparty::ego
