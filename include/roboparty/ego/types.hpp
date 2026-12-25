#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace roboparty::ego {

// Fixed CLI exit codes (Section 4.9 / RL-16 / RL-23 / DESIGN.md adjudication #2)
enum class ExitCode : int {
    Ok = 0,
    GeneralError = 1,
    InvalidArgs = 2,
    DeviceNotFound = 3,
    PermissionDenied = 4,
    VersionOrModelMismatch = 5,
};

// Machine-readable error codes for JSON/stderr diagnostics
enum class ErrorCode {
    Ok = 0,
    UnknownError,
    InvalidArgument,
    DeviceNotFound,
    PermissionDenied,
    ProtocolUnsupported,
    ModelMismatch,
    CrossFlashRejected,
    DowngradeNotAllowed,
    ChecksumMismatch,
    DeviceBusy,
    StorageSwitchForbidden,
    ConfigReadbackMismatch,
    TfCardNonCompliant,
    TfCardLowSpace,
    SdkVersionMismatch,
    BackendUnavailable,
    OtaStagePrepareFailed,
    OtaStageTransferFailed,
    OtaStageVerifyFailed,
    OtaStageWriteFailed,
    OtaStageRebootFailed,
    OtaRollbackFailed,
    IoError,
};

std::string toString(ErrorCode code);
ExitCode toExitCode(ErrorCode code);

// Known Orbbec / SigmaStar VID/PID device classes (verbatim from 99-obsensor-libusb.rules)
enum class DeviceKind {
    Unknown = 0,
    Ego,           // 2bc5:1201 (RPE1-2 stereo EGO)
    Umi,           // 2bc5:1202 (UMI - uses .img, NOT .bin)
    WristCam,      // 2bc5:1203 (WristCam - uses .bin, distinct model from EGO)
    EgoPro,        // 2bc5:1204 / 2bc5:1211 (uses .img)
    EgoD3B,        // 2bc5:1207
    RecoveryRom,   // 1b20:0300 (SigmaStar ROM recovery / yellow LED)
    RecoveryUboot, // 1b20:0301 (SigmaStar U-Boot recovery / yellow LED)
};

std::string toString(DeviceKind kind);
DeviceKind classifyUsbIds(uint16_t vid, uint16_t pid);
bool isEgoTargetKind(DeviceKind kind);
bool isRecoveryKind(DeviceKind kind);

enum class UsbSpeed {
    Unknown = 0,
    Low_1_5Mbps,
    Full_12Mbps,
    High_480Mbps,  // USB 2.0 (480 Mbps) — baseline link for RPE1-2 (RL-04)
    Super_5Gbps,
    SuperPlus_10Gbps,
};

std::string toString(UsbSpeed speed);
uint32_t usbSpeedMbps(UsbSpeed speed);

// Mirrors OrbbecSDK OBEgoWorkState + RecoveryMode (RL-07)
enum class EgoWorkState {
    Unknown = -1,
    Booting = 0,
    SelfTesting = 1,
    Ready = 2,
    RecordCountdown = 3,
    Recording = 4,
    StoppingRecord = 5,
    Saving = 6,
    FwUpgrading = 7,
    ShuttingDown = 8,
    Fault = 9,
    RecordSaved = 10,
    RecoveryMode = 100,
};

std::string toString(EgoWorkState state);

// Light-language status queryable by software and ego-cli diag (RL-07 / Section 3 & 4.6)
enum class EgoLedState {
    Unknown = 0,
    Ready,
    Recording,
    StoppedOrSaved,
    RecoveryYellow,
    Fault,
};

std::string toString(EgoLedState led);
EgoLedState inferLedState(EgoWorkState work_state, bool in_recovery_mode);

// Mirrors OBEgoErrorFlag bitmask from OrbbecSDK_v2-EGO ObTypes.h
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

struct EgoStateReport {
    uint32_t protocol_version = 1;
    uint32_t sequence = 0;
    EgoWorkState work_state = EgoWorkState::Unknown;
    uint32_t state_flags = 0;
    uint64_t error_flags = kEgoErrNone;
    uint64_t storage_free_bytes = 0;
    uint64_t recording_duration_ms = 0;
    bool recording_duration_valid = false;
    bool in_recovery_mode = false;
    bool triggered_by_physical_button = false;

    EgoLedState ledState() const {
        return inferLedState(work_state, in_recovery_mode);
    }
    bool isRecordingActive() const {
        return work_state == EgoWorkState::RecordCountdown ||
               work_state == EgoWorkState::Recording ||
               work_state == EgoWorkState::StoppingRecord ||
               work_state == EgoWorkState::Saving;
    }
};

// Shared device enumeration descriptor (REQ-EGO-SW-ENUM-04 / RL-05 / RL-27)
struct DeviceDescriptor {
    std::string uid;               // OrbbecSDK UID / USB topology path (e.g. usb-1-2.3)
    std::string usb_topology_path; // Canonical USB port path for multi-device differentiation
    std::string serial_number;     // Device SN
    std::string model;             // Canonical model name (e.g. "RPE1-2", "EGO", "WristCam", "UMI")
    std::string firmware_version;  // Device firmware string (e.g. "1.2.0" or "recovery")
    uint16_t vid = 0;
    uint16_t pid = 0;
    DeviceKind kind = DeviceKind::Unknown;
    UsbSpeed usb_speed = UsbSpeed::Unknown;
    bool in_recovery_mode = false;
    bool accessible = true;        // false if udev/permissions prevent opening
    ErrorCode access_error = ErrorCode::Ok;
};

// Multi-stream zero-copy frame view (REQ-EGO-SW-DATA-01 / RL-10 / RL-20)
enum class StreamType {
    VideoLeft = 0,
    VideoRight = 1,
    Imu = 2,
    Audio = 3,
    Event = 4,
};

std::string toString(StreamType type);

struct FrameView {
    StreamType stream_type = StreamType::VideoLeft;
    uint64_t sequence = 0;
    uint64_t device_timestamp_us = 0;    // Strictly device timestamp, NEVER overwritten by host clock (RL-20)
    uint64_t host_recv_timestamp_us = 0; // Diagnostic arrival timestamp only
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride_bytes = 0;
    std::string pixel_or_sample_format;
    const uint8_t* data = nullptr;       // Zero-copy pointer into SDK buffer (RL-10)
    size_t size_bytes = 0;
    std::shared_ptr<const void> owner;   // Keeps underlying SDK frame alive without copying
};

// TF card compliance status (Section 3 / Section 4.6 / RL-06)
struct TfCardStatus {
    bool inserted = false;
    bool is_micro_sdxc = false;
    std::string filesystem;              // Expected: "exfat"
    double sustained_write_mbps = 0.0;   // Expected: >= 50.0 MB/s (when write_speed_measured is true)
    bool write_speed_measured = true;    // False when SDK/firmware only reports capacity, not write speed
    uint64_t total_bytes = 0;
    uint64_t free_bytes = 0;
    bool read_only = false;
    bool write_error = false;
};

struct TfCardComplianceResult {
    bool compliant = false;
    bool low_space_warning = false;
    bool requires_safe_stop = false;
    std::vector<std::string> reasons;
};

// Recording / capture configuration (Section 4.8 / RL-04 / RL-22)
enum class StorageLocation {
    SdCard = 0,
    Host = 1,
};

std::string toString(StorageLocation loc);

enum class ContainerFormat {
    Mcap = 0,
    Mp4 = 1,
};

std::string toString(ContainerFormat fmt);

struct RecordingConfig {
    uint32_t video_width = 1600;       // Section 3 default: 1600x1300
    uint32_t video_height = 1300;
    uint32_t video_fps = 30;           // Section 3 default: 30fps (60fps forbidden for host/preview)
    uint32_t imu_sample_rate_hz = 200; // Section 3 default: 200Hz 9-DoF IMU
    ContainerFormat container_format = ContainerFormat::Mcap;
    uint32_t split_duration_min = 5;
    StorageLocation storage_location = StorageLocation::SdCard;
    bool audio_enabled = true;
    std::string recording_directory;   // Optional; respects EGO-SW-06 when finalized
    std::string recording_filename;    // Optional; respects EGO-SW-06 when finalized
};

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

// USB 2.0 bandwidth degradation assessment (RL-04; thresholds configurable pending EGO-SW-07)
struct BandwidthAssessment {
    UsbSpeed link_speed = UsbSpeed::High_480Mbps;
    double estimated_mbps = 0.0;
    double budget_mbps = 320.0; // Practical USB 2.0 payload budget under 480 Mbps wire rate
    bool degraded = false;
    bool fps_warning = false;
    RecordingConfig effective_config;
    std::vector<std::string> warnings;
};

// Generic status wrapper
template <typename T>
struct Result {
    ErrorCode code = ErrorCode::Ok;
    std::string message;
    T value{};

    bool ok() const { return code == ErrorCode::Ok; }

    static Result<T> success(T val, std::string msg = {}) {
        Result<T> r;
        r.code = ErrorCode::Ok;
        r.message = std::move(msg);
        r.value = std::move(val);
        return r;
    }

    static Result<T> failure(ErrorCode c, std::string msg) {
        Result<T> r;
        r.code = c;
        r.message = std::move(msg);
        return r;
    }
};

struct Status {
    ErrorCode code = ErrorCode::Ok;
    std::string message;

    bool ok() const { return code == ErrorCode::Ok; }

    static Status success(std::string msg = {}) {
        return Status{ErrorCode::Ok, std::move(msg)};
    }

    static Status failure(ErrorCode c, std::string msg) {
        return Status{c, std::move(msg)};
    }
};

// SemVer helper for anti-downgrade & SDK compatibility checks (supports 3- and 4-part versions like 1.2.11.04)
struct SemVer {
    int major = 0;
    int minor = 0;
    int patch = 0;
    int build = 0;
    bool valid = false;

    static SemVer parse(const std::string& text);
    int compare(const SemVer& other) const;
    bool operator<(const SemVer& other) const { return compare(other) < 0; }
    bool operator==(const SemVer& other) const { return compare(other) == 0; }
    bool operator>(const SemVer& other) const { return compare(other) > 0; }
    bool operator>=(const SemVer& other) const { return compare(other) >= 0; }
};

// Utility for ISO-8601 UTC timestamps
std::string utcNowIso8601();

} // namespace roboparty::ego
