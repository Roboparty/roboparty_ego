// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/ota_manager.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <utility>

namespace roboparty::ego {

namespace {

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

bool configsEqual(const RecordingConfig& a, const RecordingConfig& b) {
    return a.video_width == b.video_width &&
           a.video_height == b.video_height &&
           a.video_fps == b.video_fps &&
           a.imu_sample_rate_hz == b.imu_sample_rate_hz &&
           a.container_format == b.container_format &&
           a.split_duration_min == b.split_duration_min &&
           a.storage_location == b.storage_location &&
           a.audio_enabled == b.audio_enabled &&
           a.recording_directory == b.recording_directory &&
           a.recording_filename == b.recording_filename;
}

std::string describeConfigMismatch(const RecordingConfig& expected, const RecordingConfig& actual) {
    std::vector<std::string> diffs;
    auto addUintDiff = [&](const char* name, uint32_t exp_v, uint32_t act_v) {
        if (exp_v != act_v) {
            diffs.push_back(std::string(name) + " (expected=" + std::to_string(exp_v) +
                            ", readback=" + std::to_string(act_v) + ")");
        }
    };
    auto addStrDiff = [&](const char* name, const std::string& exp_v, const std::string& act_v) {
        if (exp_v != act_v) {
            diffs.push_back(std::string(name) + " (expected='" + exp_v + "', readback='" + act_v + "')");
        }
    };
    addUintDiff("video_width", expected.video_width, actual.video_width);
    addUintDiff("video_height", expected.video_height, actual.video_height);
    addUintDiff("video_fps", expected.video_fps, actual.video_fps);
    addUintDiff("imu_sample_rate_hz", expected.imu_sample_rate_hz, actual.imu_sample_rate_hz);
    if (expected.container_format != actual.container_format) {
        addStrDiff("container_format", toString(expected.container_format), toString(actual.container_format));
    }
    addUintDiff("split_duration_min", expected.split_duration_min, actual.split_duration_min);
    if (expected.storage_location != actual.storage_location) {
        addStrDiff("storage_location", toString(expected.storage_location), toString(actual.storage_location));
    }
    if (expected.audio_enabled != actual.audio_enabled) {
        addStrDiff("audio_enabled", expected.audio_enabled ? "true" : "false", actual.audio_enabled ? "true" : "false");
    }
    addStrDiff("recording_directory", expected.recording_directory, actual.recording_directory);
    addStrDiff("recording_filename", expected.recording_filename, actual.recording_filename);

    std::ostringstream oss;
    for (size_t i = 0; i < diffs.size(); ++i) {
        if (i > 0) oss << "; ";
        oss << diffs[i];
    }
    return oss.str();
}

// Per-stream internal runtime tracker captured by value in startStreams callback (zero header bloat).
struct StreamTrackerEntry {
    uint64_t first_ts_us = 0;
    uint64_t last_seq = 0;
    bool has_seq = false;
};

} // namespace

// --- types.hpp helper implementations ---

std::string toString(ErrorCode code) {
    switch (code) {
        case ErrorCode::Ok: return "OK";
        case ErrorCode::UnknownError: return "UNKNOWN_ERROR";
        case ErrorCode::InvalidArgument: return "INVALID_ARGUMENT";
        case ErrorCode::DeviceNotFound: return "DEVICE_NOT_FOUND";
        case ErrorCode::PermissionDenied: return "PERMISSION_DENIED";
        case ErrorCode::ProtocolUnsupported: return "PROTOCOL_UNSUPPORTED";
        case ErrorCode::ModelMismatch: return "MODEL_MISMATCH";
        case ErrorCode::CrossFlashRejected: return "CROSS_FLASH_REJECTED";
        case ErrorCode::DowngradeNotAllowed: return "DOWNGRADE_NOT_ALLOWED";
        case ErrorCode::ChecksumMismatch: return "CHECKSUM_MISMATCH";
        case ErrorCode::DeviceBusy: return "DEVICE_BUSY";
        case ErrorCode::StorageSwitchForbidden: return "STORAGE_SWITCH_FORBIDDEN";
        case ErrorCode::ConfigReadbackMismatch: return "CONFIG_READBACK_MISMATCH";
        case ErrorCode::TfCardNonCompliant: return "TF_CARD_NON_COMPLIANT";
        case ErrorCode::TfCardLowSpace: return "TF_CARD_LOW_SPACE";
        case ErrorCode::SdkVersionMismatch: return "SDK_VERSION_MISMATCH";
        case ErrorCode::BackendUnavailable: return "BACKEND_UNAVAILABLE";
        case ErrorCode::OtaStagePrepareFailed: return "OTA_STAGE_PREPARE_FAILED";
        case ErrorCode::OtaStageTransferFailed: return "OTA_STAGE_TRANSFER_FAILED";
        case ErrorCode::OtaStageVerifyFailed: return "OTA_STAGE_VERIFY_FAILED";
        case ErrorCode::OtaStageWriteFailed: return "OTA_STAGE_WRITE_FAILED";
        case ErrorCode::OtaStageRebootFailed: return "OTA_STAGE_REBOOT_FAILED";
        case ErrorCode::OtaRollbackFailed: return "OTA_ROLLBACK_FAILED";
        case ErrorCode::IoError: return "IO_ERROR";
    }
    return "UNKNOWN_ERROR";
}

ExitCode toExitCode(ErrorCode code) {
    // Fixed mapping per Section 4.9 / RL-16 / RL-23 / DESIGN.md adjudication #2.
    switch (code) {
        case ErrorCode::Ok:
            return ExitCode::Ok;
        case ErrorCode::InvalidArgument:
            return ExitCode::InvalidArgs;
        case ErrorCode::DeviceNotFound:
            return ExitCode::DeviceNotFound;
        case ErrorCode::PermissionDenied:
            return ExitCode::PermissionDenied;
        case ErrorCode::ModelMismatch:
        case ErrorCode::CrossFlashRejected:
        case ErrorCode::DowngradeNotAllowed:
        case ErrorCode::SdkVersionMismatch:
            return ExitCode::VersionOrModelMismatch;
        default:
            return ExitCode::GeneralError;
    }
}

std::string toString(DeviceKind kind) {
    switch (kind) {
        case DeviceKind::Unknown: return "unknown";
        case DeviceKind::Ego: return "EGO";
        case DeviceKind::Umi: return "UMI";
        case DeviceKind::WristCam: return "WristCam";
        case DeviceKind::EgoPro: return "EgoPro";
        case DeviceKind::EgoD3B: return "EGO-D3B";
        case DeviceKind::RecoveryRom: return "RecoveryRom";
        case DeviceKind::RecoveryUboot: return "RecoveryUboot";
    }
    return "unknown";
}

DeviceKind classifyUsbIds(uint16_t vid, uint16_t pid) {
    if (vid == 0x2bc5) {
        switch (pid) {
            case 0x1201: return DeviceKind::Ego;
            case 0x1202: return DeviceKind::Umi;
            case 0x1203: return DeviceKind::WristCam;
            case 0x1204:
            case 0x1211: return DeviceKind::EgoPro;
            case 0x1207: return DeviceKind::EgoD3B;
            default: return DeviceKind::Unknown;
        }
    }
    if (vid == 0x1b20) {
        if (pid == 0x0300) {
            return DeviceKind::RecoveryRom;
        }
        if (pid == 0x0301) {
            return DeviceKind::RecoveryUboot;
        }
    }
    return DeviceKind::Unknown;
}

bool isEgoTargetKind(DeviceKind kind) {
    return kind == DeviceKind::Ego ||
           kind == DeviceKind::RecoveryRom ||
           kind == DeviceKind::RecoveryUboot;
}

bool isRecoveryKind(DeviceKind kind) {
    return kind == DeviceKind::RecoveryRom || kind == DeviceKind::RecoveryUboot;
}

std::string toString(UsbSpeed speed) {
    switch (speed) {
        case UsbSpeed::Unknown: return "unknown";
        case UsbSpeed::Low_1_5Mbps: return "USB1.0 (1.5 Mbps)";
        case UsbSpeed::Full_12Mbps: return "USB1.1 (12 Mbps)";
        case UsbSpeed::High_480Mbps: return "USB2.0 (480 Mbps)";
        case UsbSpeed::Super_5Gbps: return "USB3.0 (5 Gbps)";
        case UsbSpeed::SuperPlus_10Gbps: return "USB3.1 (10 Gbps)";
    }
    return "unknown";
}

uint32_t usbSpeedMbps(UsbSpeed speed) {
    switch (speed) {
        case UsbSpeed::Low_1_5Mbps: return 1;
        case UsbSpeed::Full_12Mbps: return 12;
        case UsbSpeed::High_480Mbps: return 480;
        case UsbSpeed::Super_5Gbps: return 5000;
        case UsbSpeed::SuperPlus_10Gbps: return 10000;
        case UsbSpeed::Unknown: return 0;
    }
    return 0;
}

std::string toString(EgoWorkState state) {
    switch (state) {
        case EgoWorkState::Unknown: return "unknown";
        case EgoWorkState::Booting: return "booting";
        case EgoWorkState::SelfTesting: return "self_testing";
        case EgoWorkState::Ready: return "ready";
        case EgoWorkState::RecordCountdown: return "record_countdown";
        case EgoWorkState::Recording: return "recording";
        case EgoWorkState::StoppingRecord: return "stopping_record";
        case EgoWorkState::Saving: return "saving";
        case EgoWorkState::FwUpgrading: return "fw_upgrading";
        case EgoWorkState::ShuttingDown: return "shutting_down";
        case EgoWorkState::Fault: return "fault";
        case EgoWorkState::RecordSaved: return "record_saved";
        case EgoWorkState::RecoveryMode: return "recovery_mode";
    }
    return "unknown";
}

std::string toString(EgoLedState led) {
    switch (led) {
        case EgoLedState::Unknown: return "unknown";
        case EgoLedState::Ready: return "ready";
        case EgoLedState::Recording: return "recording";
        case EgoLedState::StoppedOrSaved: return "stopped_or_saved";
        case EgoLedState::RecoveryYellow: return "recovery_yellow";
        case EgoLedState::Fault: return "fault";
    }
    return "unknown";
}

EgoLedState inferLedState(EgoWorkState work_state, bool in_recovery_mode) {
    if (in_recovery_mode || work_state == EgoWorkState::RecoveryMode) {
        return EgoLedState::RecoveryYellow;
    }
    switch (work_state) {
        case EgoWorkState::Ready:
            return EgoLedState::Ready;
        case EgoWorkState::RecordCountdown:
        case EgoWorkState::Recording:
            return EgoLedState::Recording;
        case EgoWorkState::StoppingRecord:
        case EgoWorkState::Saving:
        case EgoWorkState::RecordSaved:
            return EgoLedState::StoppedOrSaved;
        case EgoWorkState::Fault:
            return EgoLedState::Fault;
        default:
            return EgoLedState::Unknown;
    }
}

std::string toString(StreamType type) {
    switch (type) {
        case StreamType::VideoLeft: return "video_left";
        case StreamType::VideoRight: return "video_right";
        case StreamType::Imu: return "imu";
        case StreamType::Audio: return "audio";
        case StreamType::Event: return "event";
    }
    return "unknown";
}

std::string toString(StorageLocation loc) {
    switch (loc) {
        case StorageLocation::SdCard: return "sd_card";
        case StorageLocation::Host: return "host";
    }
    return "unknown";
}

std::string toString(ContainerFormat fmt) {
    switch (fmt) {
        case ContainerFormat::Mcap: return "mcap";
        case ContainerFormat::Mp4: return "mp4";
    }
    return "unknown";
}

SemVer SemVer::parse(const std::string& text) {
    SemVer v;
    size_t pos = 0;
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) {
        ++pos;
    }
    if (pos < text.size() && (text[pos] == 'v' || text[pos] == 'V')) {
        ++pos;
    }
    auto readPart = [&](int& out) -> bool {
        if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos]))) {
            return false;
        }
        int val = 0;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]))) {
            val = val * 10 + (text[pos] - '0');
            ++pos;
        }
        out = val;
        return true;
    };

    if (!readPart(v.major)) {
        return SemVer{};
    }
    if (pos >= text.size() || text[pos] != '.') {
        return SemVer{};
    }
    ++pos;
    if (!readPart(v.minor)) {
        return SemVer{};
    }
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        if (!readPart(v.patch)) {
            return SemVer{};
        }
    }
    if (pos < text.size() && text[pos] == '.') {
        ++pos;
        if (!readPart(v.build)) {
            return SemVer{};
        }
    }
    v.valid = true;
    return v;
}

int SemVer::compare(const SemVer& other) const {
    if (major != other.major) {
        return major < other.major ? -1 : 1;
    }
    if (minor != other.minor) {
        return minor < other.minor ? -1 : 1;
    }
    if (patch != other.patch) {
        return patch < other.patch ? -1 : 1;
    }
    if (build != other.build) {
        return build < other.build ? -1 : 1;
    }
    return 0;
}

std::string utcNowIso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_utc{};
#ifdef _WIN32
    gmtime_s(&tm_utc, &t);
#else
    gmtime_r(&t, &tm_utc);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_utc, "%Y-%m-%dT%H:%M:%SZ");
    return oss.str();
}

// --- EgoSdk implementation ---

namespace {

std::string resolveSdkLockStateDir() {
    if (const char* env_dir = std::getenv("ROBOPARTY_EGO_STATE_DIR")) {
        if (*env_dir != '\0') {
            return std::string(env_dir);
        }
    }
#ifdef _WIN32
    return (std::filesystem::temp_directory_path() / "roboparty_ego").string();
#else
    std::error_code ec;
    if (std::filesystem::is_directory("/var/lib/ego", ec)) {
        return "/var/lib/ego";
    }
    return (std::filesystem::temp_directory_path(ec) / "roboparty_ego").string();
#endif
}

} // namespace

struct EgoSdk::ActiveLockTable {
    struct Entry {
        std::unique_ptr<ExclusiveDeviceLock> lock;
        bool streaming = false;
        bool recording = false;
    };
    std::mutex mutex;
    std::unordered_map<std::string, Entry> entries;
};

EgoSdk::EgoSdk(std::shared_ptr<IEgoSdkBackend> backend)
    : backend_(backend ? std::move(backend) : createOrbbecSdkBackend()),
      lock_table_(std::make_unique<ActiveLockTable>()) {}

EgoSdk::~EgoSdk() = default;

Status EgoSdk::acquireUsageLock(const std::string& topology_uid, bool for_stream, const char* owner_tag) {
    if (!lock_table_ || topology_uid.empty()) {
        return Status::success();
    }
    std::lock_guard<std::mutex> lk(lock_table_->mutex);
    auto it = lock_table_->entries.find(topology_uid);
    if (it != lock_table_->entries.end() && it->second.lock && it->second.lock->isHeld()) {
        if (for_stream) {
            it->second.streaming = true;
        } else {
            it->second.recording = true;
        }
        return Status::success();
    }

    auto lock = std::make_unique<ExclusiveDeviceLock>();
    const Status st = lock->acquire(resolveSdkLockStateDir(), topology_uid, owner_tag);
    if (!st.ok()) {
        return st;
    }

    ActiveLockTable::Entry entry;
    entry.lock = std::move(lock);
    entry.streaming = for_stream;
    entry.recording = !for_stream;
    lock_table_->entries[topology_uid] = std::move(entry);
    return Status::success();
}

void EgoSdk::releaseUsageLock(const std::string& topology_uid, bool for_stream) {
    if (!lock_table_ || topology_uid.empty()) {
        return;
    }
    std::lock_guard<std::mutex> lk(lock_table_->mutex);
    auto it = lock_table_->entries.find(topology_uid);
    if (it == lock_table_->entries.end()) {
        return;
    }
    if (for_stream) {
        it->second.streaming = false;
    } else {
        it->second.recording = false;
    }
    if (!it->second.streaming && !it->second.recording) {
        if (it->second.lock) {
            it->second.lock->release();
        }
        lock_table_->entries.erase(it);
    }
}

std::string EgoSdk::sdkPackageVersion() const {
#ifdef ROBOPARTY_EGO_SDK_PACKAGE_VERSION
    return ROBOPARTY_EGO_SDK_PACKAGE_VERSION;
#else
    return "2.9.0-1";
#endif
}

std::string EgoSdk::sdkRuntimeVersion() const {
    return backend_ ? backend_->sdkRuntimeVersion() : std::string("unavailable");
}

std::string EgoSdk::backendName() const {
    return backend_ ? backend_->backendName() : std::string("none");
}

Result<std::vector<DeviceDescriptor>> EgoSdk::enumerateDevices(bool filter_ego_only) {
    if (!backend_) {
        return Result<std::vector<DeviceDescriptor>>::failure(ErrorCode::BackendUnavailable,
                                                              "No SDK backend configured");
    }
    auto res = backend_->enumerateDevices();
    if (!res.ok()) {
        return res;
    }

    std::vector<DeviceDescriptor> normalized;
    normalized.reserve(res.value.size());
    for (auto dev : res.value) {
        if (dev.kind == DeviceKind::Unknown && dev.vid != 0) {
            dev.kind = classifyUsbIds(dev.vid, dev.pid);
        }
        if (isRecoveryKind(dev.kind)) {
            dev.in_recovery_mode = true;
        }
        if (dev.usb_topology_path.empty()) {
            dev.usb_topology_path = dev.uid;
        }
        if (dev.uid.empty()) {
            dev.uid = dev.usb_topology_path;
        }
        if (!filter_ego_only || isEgoTargetKind(dev.kind)) {
            normalized.push_back(std::move(dev));
        }
    }
    return Result<std::vector<DeviceDescriptor>>::success(std::move(normalized));
}

Result<DeviceDescriptor> EgoSdk::resolveTargetDevice(const std::string& topology_selector,
                                                     bool include_recovery) {
    auto all_res = enumerateDevices(/*filter_ego_only=*/false);
    if (!all_res.ok()) {
        return Result<DeviceDescriptor>::failure(all_res.code, all_res.message);
    }

    if (!topology_selector.empty()) {
        for (const auto& dev : all_res.value) {
            if (dev.usb_topology_path == topology_selector || dev.uid == topology_selector) {
                if (!isEgoTargetKind(dev.kind)) {
                    return Result<DeviceDescriptor>::failure(
                        ErrorCode::ModelMismatch,
                        "Device at USB topology '" + topology_selector + "' is " +
                            (dev.model.empty() ? toString(dev.kind) : dev.model) +
                            ", not an EGO (RPE1-2) device");
                }
                if (!include_recovery && (dev.in_recovery_mode || isRecoveryKind(dev.kind))) {
                    return Result<DeviceDescriptor>::failure(
                        ErrorCode::DeviceNotFound,
                        "EGO device at '" + topology_selector +
                            "' is in recovery mode (yellow LED); run ego-cli ota to recover");
                }
                if (!dev.accessible) {
                    return Result<DeviceDescriptor>::failure(
                        dev.access_error != ErrorCode::Ok ? dev.access_error : ErrorCode::PermissionDenied,
                        "Permission denied accessing EGO device at '" + topology_selector +
                            "'; verify /etc/udev/rules.d/90-ego.rules");
                }
                return Result<DeviceDescriptor>::success(dev);
            }
        }
        return Result<DeviceDescriptor>::failure(
            ErrorCode::DeviceNotFound,
            "No device found matching USB topology selector: " + topology_selector);
    }

    std::vector<DeviceDescriptor> candidates;
    bool found_recovery_only = false;
    for (const auto& dev : all_res.value) {
        if (!isEgoTargetKind(dev.kind)) {
            continue;
        }
        const bool is_rec = dev.in_recovery_mode || isRecoveryKind(dev.kind);
        if (is_rec && !include_recovery) {
            found_recovery_only = true;
            continue;
        }
        candidates.push_back(dev);
    }

    if (candidates.empty()) {
        if (found_recovery_only) {
            return Result<DeviceDescriptor>::failure(
                ErrorCode::DeviceNotFound,
                "EGO device detected only in recovery mode (yellow LED); run ego-cli ota to re-flash");
        }
        return Result<DeviceDescriptor>::failure(ErrorCode::DeviceNotFound, "No EGO device detected");
    }

    if (candidates.size() > 1) {
        std::ostringstream oss;
        oss << "Multiple EGO devices detected (" << candidates.size()
            << "); specify --device <usb_topology_path>. Available: ";
        for (size_t i = 0; i < candidates.size(); ++i) {
            if (i > 0) {
                oss << ", ";
            }
            oss << candidates[i].usb_topology_path;
        }
        return Result<DeviceDescriptor>::failure(ErrorCode::InvalidArgument, oss.str());
    }

    const DeviceDescriptor& target = candidates.front();
    if (!target.accessible) {
        return Result<DeviceDescriptor>::failure(
            target.access_error != ErrorCode::Ok ? target.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing EGO device at '" + target.usb_topology_path +
                "'; verify udev rules and video group membership");
    }
    return Result<DeviceDescriptor>::success(target);
}

Result<EgoStateReport> EgoSdk::queryState(const std::string& topology_uid) {
    if (!backend_) {
        return Result<EgoStateReport>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->queryState(topology_uid);
}

Status EgoSdk::subscribeState(const std::string& topology_uid, EgoStateCallback cb) {
    if (!backend_) {
        return Status::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->subscribeState(topology_uid, std::move(cb));
}

Status EgoSdk::startRecording(const std::string& topology_uid, StorageLocation dest) {
    if (!backend_) {
        return Status::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    const Status lock_st = acquireUsageLock(topology_uid, /*for_stream=*/false, "ego-sdk-record");
    if (!lock_st.ok()) {
        return lock_st;
    }
    const Status st = backend_->startRecording(topology_uid, dest);
    if (!st.ok()) {
        releaseUsageLock(topology_uid, /*for_stream=*/false);
    }
    return st;
}

Status EgoSdk::stopRecording(const std::string& topology_uid) {
    if (!backend_) {
        return Status::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    const Status st = backend_->stopRecording(topology_uid);
    releaseUsageLock(topology_uid, /*for_stream=*/false);
    return st;
}

Result<TfCardStatus> EgoSdk::queryTfCard(const std::string& topology_uid) {
    if (!backend_) {
        return Result<TfCardStatus>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->queryTfCard(topology_uid);
}

TfCardComplianceResult EgoSdk::evaluateTfCardCompliance(const TfCardStatus& status,
                                                        const TfCardPolicy& policy) const {
    TfCardComplianceResult res;
    res.compliant = true;

    if (!status.inserted) {
        res.compliant = false;
        res.reasons.push_back("TF card is not inserted (must be inserted before power-on per RL-06)");
        return res;
    }
    if (!status.is_micro_sdxc) {
        res.compliant = false;
        res.reasons.push_back("TF card is not microSDXC");
    }
    const std::string fs = toLowerAscii(status.filesystem);
    if (fs != "exfat") {
        res.compliant = false;
        res.reasons.push_back("Unsupported TF card filesystem '" + status.filesystem + "' (required: exfat)");
    }
    if (!status.write_speed_measured) {
        res.reasons.push_back(
            "Warning (SDK limitation): OrbbecSDK v2.9.0 OBTFCardCapacity does not expose TF filesystem type "
            "or sustained write speed; exFAT format and >=50 MB/s write speed are unverified");
    } else if (status.sustained_write_mbps < policy.min_sustained_write_mbps) {
        res.compliant = false;
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1)
            << "Sustained write speed " << status.sustained_write_mbps
            << " MB/s is below required " << policy.min_sustained_write_mbps << " MB/s";
        res.reasons.push_back(oss.str());
    }
    if (status.read_only) {
        res.compliant = false;
        res.reasons.push_back("TF card is mounted read-only");
    }
    if (status.write_error) {
        res.compliant = false;
        res.reasons.push_back("TF card reported write error");
    }

    if (status.free_bytes <= policy.safe_stop_bytes) {
        res.low_space_warning = true;
        res.requires_safe_stop = true;
        res.reasons.push_back("TF card free space at or below safe-stop threshold; safe finalization required");
    } else if (status.free_bytes <= policy.low_space_warn_bytes) {
        res.low_space_warning = true;
        res.reasons.push_back("TF card free space is low; prepare to finalize recording");
    }

    return res;
}

BandwidthAssessment EgoSdk::assessUsb2Bandwidth(const DeviceDescriptor& dev,
                                                const RecordingConfig& requested,
                                                const DegradationPolicy& policy) const {
    BandwidthAssessment out;
    out.link_speed = dev.usb_speed != UsbSpeed::Unknown ? dev.usb_speed : UsbSpeed::High_480Mbps;
    out.effective_config = requested;

    // RL-04: Never assume USB 3.x bandwidth even if host reports SuperSpeed; cap at USB 2.0 policy budget.
    double effective_budget = policy.usb2_budget_mbps;
    if (out.link_speed == UsbSpeed::Full_12Mbps || out.link_speed == UsbSpeed::Low_1_5Mbps) {
        const double link_cap = static_cast<double>(usbSpeedMbps(out.link_speed)) * 0.70;
        effective_budget = std::min(effective_budget, link_cap);
        out.warnings.push_back("USB link enumerated below USB 2.0 High-Speed (" + toString(out.link_speed) + ")");
    }
    out.budget_mbps = effective_budget;

    // Dual-eye stereo compressed transfer (~2.0 bits/pixel effective USB 2.0 payload) + IMU + audio.
    constexpr double kStereoStreams = 2.0;
    constexpr double kEffectiveBitsPerPixel = 2.0;
    const double video_mbps =
        (static_cast<double>(requested.video_width) *
         static_cast<double>(requested.video_height) *
         static_cast<double>(requested.video_fps) *
         kStereoStreams * kEffectiveBitsPerPixel) / 1e6;
    const double imu_mbps = (static_cast<double>(requested.imu_sample_rate_hz) * 64.0 * 8.0) / 1e6;
    const double audio_mbps = requested.audio_enabled ? 1.536 : 0.0; // 48kHz 16-bit stereo PCM
    out.estimated_mbps = video_mbps + imu_mbps + audio_mbps;

    const bool fps_exceeds_baseline = requested.video_fps > 30;
    if (fps_exceeds_baseline) {
        out.warnings.push_back("Requested video_fps (" + std::to_string(requested.video_fps) +
                               ") exceeds RPE1-2 USB 2.0 30fps baseline");
    }

    if (out.estimated_mbps > effective_budget || fps_exceeds_baseline) {
        out.degraded = true;
        out.effective_config.video_width = policy.fallback_width;
        out.effective_config.video_height = policy.fallback_height;
        out.effective_config.video_fps = policy.fallback_fps;
        if (out.effective_config.video_fps < requested.video_fps) {
            out.fps_warning = true;
        }
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(1)
            << "Estimated bandwidth " << out.estimated_mbps
            << " Mbps exceeds USB 2.0 budget " << effective_budget
            << " Mbps; degrading to " << policy.fallback_width << "x" << policy.fallback_height
            << "@" << policy.fallback_fps << "fps";
        out.warnings.push_back(oss.str());
    }

    return out;
}

Result<RecordingConfig> EgoSdk::applyRecordingConfig(const std::string& topology_uid,
                                                     const RecordingConfigPatch& patch) {
    if (!backend_) {
        return Result<RecordingConfig>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }

    auto current_res = backend_->readRecordingConfig(topology_uid);
    if (!current_res.ok()) {
        return current_res;
    }
    const RecordingConfig previous = current_res.value;

    // RL-22: Check active recording state and forbid switching storage location during recording.
    auto state_res = backend_->queryState(topology_uid);
    if (state_res.ok() && state_res.value.isRecordingActive()) {
        if (patch.storage_location.has_value() && *patch.storage_location != previous.storage_location) {
            return Result<RecordingConfig>::failure(
                ErrorCode::StorageSwitchForbidden,
                "Cannot switch storage location from '" + toString(previous.storage_location) +
                    "' to '" + toString(*patch.storage_location) +
                    "' while recording is active; stop recording first");
        }
    }

    // Patch semantics: unspecified fields retain the device's previous values (Section 4.8 / RL-22).
    RecordingConfig merged = previous;
    if (patch.video_width.has_value()) merged.video_width = *patch.video_width;
    if (patch.video_height.has_value()) merged.video_height = *patch.video_height;
    if (patch.video_fps.has_value()) merged.video_fps = *patch.video_fps;
    if (patch.imu_sample_rate_hz.has_value()) merged.imu_sample_rate_hz = *patch.imu_sample_rate_hz;
    if (patch.container_format.has_value()) merged.container_format = *patch.container_format;
    if (patch.split_duration_min.has_value()) merged.split_duration_min = *patch.split_duration_min;
    if (patch.storage_location.has_value()) merged.storage_location = *patch.storage_location;
    if (patch.audio_enabled.has_value()) merged.audio_enabled = *patch.audio_enabled;
    if (patch.recording_directory.has_value()) merged.recording_directory = *patch.recording_directory;
    if (patch.recording_filename.has_value()) merged.recording_filename = *patch.recording_filename;

    if (merged.video_width == 0 || merged.video_height == 0 ||
        merged.video_fps == 0 || merged.split_duration_min == 0) {
        return Result<RecordingConfig>::failure(ErrorCode::InvalidArgument,
                                                "Recording config contains zero dimension, fps, or split duration");
    }

    const Status write_status = backend_->writeRecordingConfig(topology_uid, merged);
    if (!write_status.ok()) {
        return Result<RecordingConfig>::failure(write_status.code, write_status.message);
    }

    // Mandatory readback verification (Section 4.8 / RL-22).
    auto readback_res = backend_->readRecordingConfig(topology_uid);
    if (!readback_res.ok()) {
        return readback_res;
    }
    if (!configsEqual(merged, readback_res.value)) {
        const std::string diff = describeConfigMismatch(merged, readback_res.value);
        std::string msg = "Device recording config readback did not match written parameters";
        if (!diff.empty()) {
            msg += ": " + diff;
        }
        if (!readback_res.message.empty()) {
            msg += " [" + readback_res.message + "]";
        }
        return Result<RecordingConfig>::failure(ErrorCode::ConfigReadbackMismatch, msg);
    }
    return Result<RecordingConfig>::success(readback_res.value);
}

Result<RecordingConfig> EgoSdk::readRecordingConfig(const std::string& topology_uid) {
    if (!backend_) {
        return Result<RecordingConfig>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->readRecordingConfig(topology_uid);
}

Status EgoSdk::startStreams(const std::string& topology_uid,
                            const RecordingConfig& cfg,
                            FrameCallback consumer_cb) {
    if (!backend_) {
        return Status::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    const Status lock_st = acquireUsageLock(topology_uid, /*for_stream=*/true, "ego-sdk-stream");
    if (!lock_st.ok()) {
        return lock_st;
    }
    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        stream_stats_.clear();
    }

    auto trackers = std::make_shared<std::unordered_map<int, StreamTrackerEntry>>();
    const Status st = backend_->startStreams(
        topology_uid,
        cfg,
        [this, trackers, consumer_cb = std::move(consumer_cb)](const FrameView& frame) {
            {
                std::lock_guard<std::mutex> lock(stats_mutex_);
                const int key = static_cast<int>(frame.stream_type);
                StreamStats& st = stream_stats_[key];
                StreamTrackerEntry& tr = (*trackers)[key];

                if (st.frames_received > 0) {
                    // Paired ACCEL + GYRO frames share StreamType::Imu and can carry equal hardware timestamps.
                    const bool non_monotonic = (frame.stream_type == StreamType::Imu)
                        ? (frame.device_timestamp_us < st.last_device_timestamp_us)
                        : (frame.device_timestamp_us <= st.last_device_timestamp_us);
                    if (non_monotonic) {
                        ++st.non_monotonic_count;
                    }
                    if (tr.has_seq && frame.sequence > tr.last_seq + 1) {
                        st.frames_dropped += (frame.sequence - tr.last_seq - 1);
                    }
                } else {
                    tr.first_ts_us = frame.device_timestamp_us;
                }

                ++st.frames_received;
                st.last_device_timestamp_us = frame.device_timestamp_us;
                tr.last_seq = frame.sequence;
                tr.has_seq = true;

                if (st.frames_received >= 2 && frame.device_timestamp_us > tr.first_ts_us) {
                    const double elapsed_s =
                        static_cast<double>(frame.device_timestamp_us - tr.first_ts_us) / 1e6;
                    if (elapsed_s > 0.0) {
                        st.observed_fps = static_cast<double>(st.frames_received - 1) / elapsed_s;
                    }
                }
            }
            // RL-10 & RL-20: pass exact const FrameView& directly with zero copy and untouched device timestamp.
            if (consumer_cb) {
                consumer_cb(frame);
            }
        });
    if (!st.ok()) {
        releaseUsageLock(topology_uid, /*for_stream=*/true);
    }
    return st;
}

Status EgoSdk::stopStreams(const std::string& topology_uid) {
    if (!backend_) {
        return Status::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    const Status st = backend_->stopStreams(topology_uid);
    releaseUsageLock(topology_uid, /*for_stream=*/true);
    return st;
}

StreamStats EgoSdk::getStreamStats(StreamType type) const {
    std::lock_guard<std::mutex> lock(stats_mutex_);
    auto it = stream_stats_.find(static_cast<int>(type));
    if (it == stream_stats_.end()) {
        return StreamStats{};
    }
    return it->second;
}

bool EgoSdk::isFpsInsufficient(StreamType type, uint32_t target_fps, double warn_ratio) const {
    if (target_fps == 0) {
        return false;
    }
    const StreamStats st = getStreamStats(type);
    if (st.frames_received < 2) {
        return false;
    }
    return st.observed_fps < static_cast<double>(target_fps) * warn_ratio;
}

Result<std::string> EgoSdk::readCameraCalibrationYaml(const std::string& topology_uid) {
    if (!backend_) {
        return Result<std::string>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->readCameraCalibrationYaml(topology_uid);
}

Result<std::string> EgoSdk::readImuCalibrationYaml(const std::string& topology_uid) {
    if (!backend_) {
        return Result<std::string>::failure(ErrorCode::BackendUnavailable, "No SDK backend configured");
    }
    return backend_->readImuCalibrationYaml(topology_uid);
}

} // namespace roboparty::ego
