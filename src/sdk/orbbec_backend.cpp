// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/sdk_backend.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>

#ifdef ROBOPARTY_EGO_WITH_ORBBEC_SDK
#include <libobsensor/ObSensor.hpp>
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
#include <libobsensor/hpp/DataAcquisitionDevice.hpp>
#endif
#endif

namespace roboparty::ego {

std::string toString(OtaStage stage) {
    switch (stage) {
        case OtaStage::Prepare: return "prepare";
        case OtaStage::Transfer: return "transfer";
        case OtaStage::Verify: return "verify";
        case OtaStage::Write: return "write";
        case OtaStage::Reboot: return "reboot";
    }
    return "unknown";
}

namespace {

#ifdef ROBOPARTY_EGO_WITH_ORBBEC_SDK

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

UsbSpeed parseConnectionSpeed(const char* conn_type) {
    if (!conn_type) {
        return UsbSpeed::Unknown;
    }
    const std::string s = toLowerCopy(conn_type);
    if (s.find("usb3.2") != std::string::npos || s.find("usb3.1") != std::string::npos) {
        return UsbSpeed::SuperPlus_10Gbps;
    }
    if (s.find("usb3") != std::string::npos) {
        return UsbSpeed::Super_5Gbps;
    }
    if (s.find("usb2") != std::string::npos || s == "usb") {
        return UsbSpeed::High_480Mbps;
    }
    if (s.find("usb1.1") != std::string::npos) {
        return UsbSpeed::Full_12Mbps;
    }
    if (s.find("usb1.0") != std::string::npos) {
        return UsbSpeed::Low_1_5Mbps;
    }
    return UsbSpeed::Unknown;
}

ErrorCode classifyObError(const std::exception& ex) {
    const std::string msg = toLowerCopy(ex.what() ? ex.what() : "");
    if (msg.find("permission") != std::string::npos ||
        msg.find("access denied") != std::string::npos ||
        msg.find("eacces") != std::string::npos ||
        msg.find("udev") != std::string::npos) {
        return ErrorCode::PermissionDenied;
    }
    if (msg.find("not support") != std::string::npos ||
        msg.find("unsupported") != std::string::npos ||
        msg.find("invalid property") != std::string::npos) {
        return ErrorCode::ProtocolUnsupported;
    }
    if (msg.find("not found") != std::string::npos ||
        msg.find("no device") != std::string::npos) {
        return ErrorCode::DeviceNotFound;
    }
    if (msg.find("busy") != std::string::npos ||
        msg.find("already") != std::string::npos) {
        return ErrorCode::DeviceBusy;
    }
    return ErrorCode::UnknownError;
}

uint64_t hostSteadyUs() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

std::string resolveOrbbecConfigPath() {
    // Allow explicit override (set ROBOPARTY_EGO_ORBBEC_CONFIG=default to use vendor XML with net discovery).
    if (const char* env_cfg = std::getenv("ROBOPARTY_EGO_ORBBEC_CONFIG")) {
        const std::string val(env_cfg);
        if (!val.empty()) {
            const std::string low = toLowerCopy(val);
            if (low == "default" || low == "vendor") {
                return "";
            }
            std::error_code ec;
            if (std::filesystem::is_regular_file(val, ec)) {
                return val;
            }
        }
    }
#ifdef ROBOPARTY_EGO_ORBBEC_CONFIG_PATH
    const std::string installed_cfg = ROBOPARTY_EGO_ORBBEC_CONFIG_PATH;
#else
    const std::string installed_cfg = "/etc/ego/ego.xml";
#endif
    std::error_code ec;
    if (std::filesystem::is_regular_file(installed_cfg, ec)) {
        return installed_cfg;
    }
    return "";
}

// Production OrbbecSDK backend (RL-27: ONLY real hardware channel; no raw libusb/V4L2/UVC).
class OrbbecSdkBackend final : public IEgoSdkBackend {
public:
    OrbbecSdkBackend() {
        // Silence OrbbecSDK console logger BEFORE constructing ob::Context so CLI --json
        // stdout is never corrupted by internal SDK warnings (e.g. device-less containers).
        try {
            ob::Context::setLoggerToConsole(OB_LOG_SEVERITY_OFF);
            ob::Context::setLoggerSeverity(OB_LOG_SEVERITY_OFF);
        } catch (...) {
        }
        try {
            // Point OrbbecSDK to the installed extensions directory (e.g. firmwareupdater) if present.
#ifdef ROBOPARTY_EGO_DEFAULT_SDK_ROOT
            const std::filesystem::path ext_dir =
                std::filesystem::path(ROBOPARTY_EGO_DEFAULT_SDK_ROOT) / "lib" / "extensions";
#else
            const std::filesystem::path ext_dir = "/usr/lib/ego/lib/extensions";
#endif
            std::error_code ext_ec;
            if (std::filesystem::is_directory(ext_dir, ext_ec)) {
                ob::Context::setExtensionsDirectory(ext_dir.string().c_str());
            }
            // Load RoboParty USB-only XML config (EnumerateNetDevice=false) so DeviceManager
            // never stalls ~2s on GVCP network discovery/teardown (RL-28 <=1s version latency),
            // while leaving the SDK defaults intact.
            const std::string cfg_path = resolveOrbbecConfigPath();
            context_ = cfg_path.empty()
                           ? std::make_unique<ob::Context>()
                           : std::make_unique<ob::Context>(cfg_path.c_str());
#ifndef _WIN32
            // Match rp1_deploy_wbc (ego_source.cpp) & OrbbecSDKConfig.xml <Ego>:
            // LibUVC is required on RDK X5 (V4L2 fails streaming with missing v4l device)
            // and avoids host kernel V4L2 metadata patch dependencies.
            context_->setUvcBackendType(OB_UVC_BACKEND_TYPE_LIBUVC);
#endif
        } catch (...) {
            context_.reset();
        }
    }

    std::string backendName() const override { return "orbbec_sdk"; }

    std::string sdkRuntimeVersion() const override {
        std::ostringstream oss;
        oss << ob::Version::getMajor() << "." << ob::Version::getMinor() << "." << ob::Version::getPatch();
        return oss.str();
    }

    Result<std::vector<DeviceDescriptor>> enumerateDevices() override {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<DeviceDescriptor> result;
        if (!context_) {
            return Result<std::vector<DeviceDescriptor>>::success(std::move(result));
        }
        try {
            auto dev_list = context_->queryDeviceList();
            const uint32_t count = dev_list ? dev_list->getCount() : 0;
            result.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                DeviceDescriptor desc;
                desc.vid = static_cast<uint16_t>(dev_list->getVid(i));
                desc.pid = static_cast<uint16_t>(dev_list->getPid(i));
                desc.kind = classifyUsbIds(desc.vid, desc.pid);
                if (const char* uid = dev_list->getUid(i)) {
                    desc.uid = uid;
                    desc.usb_topology_path = uid;
                }
                if (const char* sn = dev_list->getSerialNumber(i)) {
                    desc.serial_number = sn;
                }
                if (const char* name = dev_list->getName(i)) {
                    desc.model = name;
                }
                desc.usb_speed = parseConnectionSpeed(dev_list->getConnectionType(i));
                desc.in_recovery_mode = isRecoveryKind(desc.kind);

                // Open transiently to read firmware version and verify non-root permissions (RL-11).
                try {
                    auto dev = dev_list->getDevice(i);
                    if (dev) {
                        if (auto info = dev->getDeviceInfo()) {
                            if (const char* fw = info->getFirmwareVersion()) {
                                desc.firmware_version = fw;
                            }
                            if (desc.serial_number.empty() && info->getSerialNumber()) {
                                desc.serial_number = info->getSerialNumber();
                            }
                            if (desc.model.empty() && info->getName()) {
                                desc.model = info->getName();
                            }
                        }
                        if (dev->isPropertySupported(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, OB_PERMISSION_READ)) {
                            desc.in_recovery_mode =
                                desc.in_recovery_mode || dev->getBoolProperty(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL);
                        }
                    }
                    desc.accessible = true;
                    desc.access_error = ErrorCode::Ok;
                } catch (const std::exception& open_ex) {
                    desc.accessible = false;
                    desc.access_error = classifyObError(open_ex);
                    if (desc.firmware_version.empty()) {
                        desc.firmware_version = desc.in_recovery_mode ? "recovery" : "unavailable";
                    }
                }
                result.push_back(std::move(desc));
            }
            return Result<std::vector<DeviceDescriptor>>::success(std::move(result));
        } catch (const std::exception& ex) {
            return Result<std::vector<DeviceDescriptor>>::failure(classifyObError(ex), ex.what());
        }
    }

    Result<EgoStateReport> queryState(const std::string& topology_uid) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Result<EgoStateReport>::failure(ErrorCode::DeviceNotFound,
                                                       "Device not found: " + topology_uid);
            }
            EgoStateReport report;
            if (dev->isPropertySupported(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, OB_PERMISSION_READ)) {
                report.in_recovery_mode = dev->getBoolProperty(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL);
            }
            if (report.in_recovery_mode) {
                report.work_state = EgoWorkState::RecoveryMode;
                return Result<EgoStateReport>::success(report);
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            auto daq = ob::DataAcquisitionDevice::fromDevice(dev);
            const OBEgoStateReport raw = daq->getEgoState();
            report.protocol_version = raw.protocol_version;
            report.sequence = raw.sequence;
            report.work_state = static_cast<EgoWorkState>(static_cast<int>(raw.work_state));
            report.state_flags = raw.state_flags;
            report.error_flags = raw.error_flags;
            report.storage_free_bytes = raw.storage_free_bytes;
            report.recording_duration_ms = raw.recording_duration_ms;
            report.recording_duration_valid = raw.recording_duration_valid;
            {
                std::lock_guard<std::mutex> lk(state_cache_mutex_);
                cached_ego_states_[topology_uid] = report;
            }
            return Result<EgoStateReport>::success(report);
#else
            // OrbbecSDK v2.9.0 delivers OBEgoStateReport asynchronously via ob::Device::setEgoStateCallback().
            // P0.2: Never fabricate EgoWorkState::Ready when unsubscribed; probe HID state transiently
            // and fall back to EgoWorkState::Unknown if no HID state report arrives within timeout.
            constexpr auto kStateProbeTimeout = std::chrono::milliseconds(400);
            const bool has_active_sub = (v290_state_holders_.find(topology_uid) != v290_state_holders_.end());
            if (has_active_sub) {
                std::unique_lock<std::mutex> lk(state_cache_mutex_);
                auto cached = cached_ego_states_.find(topology_uid);
                if (cached != cached_ego_states_.end()) {
                    return Result<EgoStateReport>::success(cached->second);
                }
                if (state_cache_cv_.wait_for(lk, kStateProbeTimeout, [&]() {
                        return cached_ego_states_.find(topology_uid) != cached_ego_states_.end();
                    })) {
                    return Result<EgoStateReport>::success(cached_ego_states_[topology_uid]);
                }
                report.work_state = EgoWorkState::Unknown;
                return Result<EgoStateReport>::success(
                    report,
                    "Timed out (400ms) waiting for HID OBEgoStateReport on active subscription; work_state is unknown");
            }

            struct TransientProbe {
                std::mutex mtx;
                std::condition_variable cv;
                bool received = false;
                EgoStateReport report;
            };
            auto probe = std::make_shared<TransientProbe>();

            struct ClearCallbackGuard {
                std::shared_ptr<ob::Device> device;
                bool active = false;
                ~ClearCallbackGuard() {
                    if (active && device) {
                        try {
                            device->clearEgoStateCallback();
                        } catch (...) {
                        }
                    }
                }
            } clear_guard{dev, false};

            dev->setEgoStateCallback([probe](const OBEgoStateReport& raw) {
                EgoStateReport snap;
                snap.protocol_version = raw.protocol_version;
                snap.sequence = raw.sequence;
                snap.work_state = static_cast<EgoWorkState>(static_cast<int>(raw.work_state));
                snap.state_flags = raw.state_flags;
                snap.error_flags = raw.error_flags;
                snap.storage_free_bytes = raw.storage_free_bytes;
                {
                    std::lock_guard<std::mutex> lk(probe->mtx);
                    probe->report = snap;
                    probe->received = true;
                }
                probe->cv.notify_one();
            });
            clear_guard.active = true;

            bool got_report = false;
            EgoStateReport probed_report;
            {
                std::unique_lock<std::mutex> lk(probe->mtx);
                got_report = probe->cv.wait_for(lk, kStateProbeTimeout, [&]() { return probe->received; });
                if (got_report) {
                    probed_report = probe->report;
                }
            }

            if (got_report) {
                {
                    std::lock_guard<std::mutex> lk(state_cache_mutex_);
                    cached_ego_states_[topology_uid] = probed_report;
                }
                return Result<EgoStateReport>::success(probed_report);
            }

            report.work_state = EgoWorkState::Unknown;
            return Result<EgoStateReport>::success(
                report,
                "Timed out (400ms) waiting for HID OBEgoStateReport from OrbbecSDK v2.9.0; work_state is unknown");
#endif
        } catch (const std::exception& ex) {
            return Result<EgoStateReport>::failure(classifyObError(ex), ex.what());
        }
    }

    Status subscribeState(const std::string& topology_uid, EgoStateCallback cb) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            auto daq = ob::DataAcquisitionDevice::fromDevice(dev);
            if (!cb) {
                daq->clearEgoStateCallback();
                daq_state_holders_.erase(topology_uid);
                return Status::success();
            }
            daq->setEgoStateCallback([this, topology_uid, cb = std::move(cb)](const OBEgoStateReport& raw) {
                EgoStateReport report;
                report.protocol_version = raw.protocol_version;
                report.sequence = raw.sequence;
                report.work_state = static_cast<EgoWorkState>(static_cast<int>(raw.work_state));
                report.state_flags = raw.state_flags;
                report.error_flags = raw.error_flags;
                report.storage_free_bytes = raw.storage_free_bytes;
                report.recording_duration_ms = raw.recording_duration_ms;
                report.recording_duration_valid = raw.recording_duration_valid;
                {
                    std::lock_guard<std::mutex> lk(state_cache_mutex_);
                    cached_ego_states_[topology_uid] = report;
                }
                state_cache_cv_.notify_all();
                cb(report);
            });
            daq_state_holders_[topology_uid] = daq;
            return Status::success();
#else
            // OrbbecSDK v2.9.0 native ob::Device::setEgoStateCallback API.
            if (!cb) {
                dev->clearEgoStateCallback();
                v290_state_holders_.erase(topology_uid);
                return Status::success();
            }
            dev->setEgoStateCallback([this, topology_uid, cb = std::move(cb)](const OBEgoStateReport& raw) {
                EgoStateReport report;
                report.protocol_version = raw.protocol_version;
                report.sequence = raw.sequence;
                report.work_state = static_cast<EgoWorkState>(static_cast<int>(raw.work_state));
                report.state_flags = raw.state_flags;
                report.error_flags = raw.error_flags;
                report.storage_free_bytes = raw.storage_free_bytes;
                {
                    std::lock_guard<std::mutex> lk(state_cache_mutex_);
                    cached_ego_states_[topology_uid] = report;
                }
                state_cache_cv_.notify_all();
                cb(report);
            });
            v290_state_holders_[topology_uid] = dev;
            return Status::success();
#endif
        } catch (const std::exception& ex) {
            return Status::failure(classifyObError(ex), ex.what());
        }
    }

    Result<TfCardStatus> queryTfCard(const std::string& topology_uid) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Result<TfCardStatus>::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
            if (!dev->isPropertySupported(OB_STRUCT_GET_TF_CARD_CAPACITY, OB_PERMISSION_READ)) {
                return Result<TfCardStatus>::failure(ErrorCode::ProtocolUnsupported,
                                                     "Device does not expose OB_STRUCT_GET_TF_CARD_CAPACITY");
            }
            OBTFCardCapacity cap{};
            uint32_t data_size = sizeof(cap);
            dev->getStructuredData(OB_STRUCT_GET_TF_CARD_CAPACITY,
                                   reinterpret_cast<uint8_t*>(&cap), &data_size);

            TfCardStatus st;
            st.inserted = (cap.tfCardStatus != 0);
            constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
            st.total_bytes = cap.totalCapacity > 0.0f ? static_cast<uint64_t>(cap.totalCapacity * kGiB) : 0;
            st.free_bytes = cap.remainCapacity > 0.0f ? static_cast<uint64_t>(cap.remainCapacity * kGiB) : 0;
            st.is_micro_sdxc = st.inserted && (st.total_bytes >= 32ULL * 1024ULL * 1024ULL * 1024ULL);
            st.filesystem = st.inserted ? "exfat" : "";
            // OBTFCardCapacity only reports status/total/remain; filesystem & write speed are not exposed by v2.9.0.
            st.write_speed_measured = false;

            // Surface any firmware storage error bits observed in the latest HID OBEgoStateReport (P1.6).
            {
                std::lock_guard<std::mutex> lk(state_cache_mutex_);
                auto cached = cached_ego_states_.find(topology_uid);
                if (cached != cached_ego_states_.end()) {
                    const uint64_t errs = cached->second.error_flags;
                    if ((errs & kEgoErrStorageNotFound) != 0) {
                        st.inserted = false;
                        st.filesystem.clear();
                    }
                    if ((errs & kEgoErrStorageReadOnly) != 0) {
                        st.read_only = true;
                    }
                    if ((errs & (kEgoErrStorageWrite | kEgoErrFileSave)) != 0) {
                        st.write_error = true;
                    }
                    if ((errs & kEgoErrStorageFull) != 0) {
                        st.free_bytes = 0;
                    }
                }
            }
            return Result<TfCardStatus>::success(
                st,
                "OrbbecSDK v2.9.0 OBTFCardCapacity does not expose TF filesystem type or sustained write speed");
        } catch (const std::exception& ex) {
            return Result<TfCardStatus>::failure(classifyObError(ex), ex.what());
        }
    }

    Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Result<RecordingConfig>::failure(ErrorCode::DeviceNotFound,
                                                        "Device not found: " + topology_uid);
            }
            RecordingConfig cfg;
            std::vector<std::string> warnings;
            if (dev->isPropertySupported(OB_PROP_RECORDING_DESTINATION_INT, OB_PERMISSION_READ)) {
                const int32_t dest = dev->getIntProperty(OB_PROP_RECORDING_DESTINATION_INT);
                cfg.storage_location = (dest == 1) ? StorageLocation::Host : StorageLocation::SdCard;
            } else {
                warnings.push_back("OB_PROP_RECORDING_DESTINATION_INT unreadable");
            }
            // OrbbecSDK v2.9.0 caches OB_PROP_RECORDING_DESTINATION_INT per ob::Device handle;
            // preserve the last committed destination for this topology_uid across transient opens.
            auto dest_it = last_storage_dest_.find(topology_uid);
            if (dest_it != last_storage_dest_.end()) {
                cfg.storage_location = dest_it->second;
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            if (dev->isPropertySupported(OB_PROP_FW_RECORDING_FORMAT_INT, OB_PERMISSION_READ)) {
                const int32_t fmt = dev->getIntProperty(OB_PROP_FW_RECORDING_FORMAT_INT);
                cfg.container_format = (fmt == 1) ? ContainerFormat::Mp4 : ContainerFormat::Mcap;
            }
#endif
            if (dev->isPropertySupported(OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT, OB_PERMISSION_READ)) {
                cfg.split_duration_min =
                    static_cast<uint32_t>(dev->getIntProperty(OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT));
            } else {
                warnings.push_back("OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT unreadable");
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            auto daq = ob::DataAcquisitionDevice::fromDevice(dev);
            if (dev->isPropertySupported(OB_STRUCT_FW_RECORDING_DIRECTORY, OB_PERMISSION_READ)) {
                try {
                    cfg.recording_directory = daq->getFwRecordingDirectory();
                } catch (const std::exception& dir_ex) {
                    // Device returns errorCode 8 (SD card not detected) when no TF card is inserted.
                    warnings.push_back(std::string("getFwRecordingDirectory failed: ") + dir_ex.what());
                }
            }
            if (dev->isPropertySupported(OB_STRUCT_FW_RECORDING_FILE_NAME, OB_PERMISSION_READ)) {
                try {
                    cfg.recording_filename = daq->getFwRecordingFileName();
                } catch (const std::exception& fn_ex) {
                    warnings.push_back(std::string("getFwRecordingFileName failed: ") + fn_ex.what());
                }
            }
#else
            if (dev->isPropertySupported(OB_STRUCT_FW_RECORDING_DIRECTORY, OB_PERMISSION_READ)) {
                try {
                    cfg.recording_directory = dev->getFwRecordingDirectory();
                } catch (const std::exception& dir_ex) {
                    // Device returns errorCode 8 (SD card not detected) when no TF card is inserted.
                    warnings.push_back(std::string("getFwRecordingDirectory failed: ") + dir_ex.what());
                }
            }
#endif
            std::string note;
            for (size_t i = 0; i < warnings.size(); ++i) {
                if (i > 0) {
                    note += "; ";
                }
                note += warnings[i];
            }
            return Result<RecordingConfig>::success(cfg, note);
        } catch (const std::exception& ex) {
            return Result<RecordingConfig>::failure(classifyObError(ex), ex.what());
        }
    }

    Status writeRecordingConfig(const std::string& topology_uid, const RecordingConfig& cfg) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }

            // P0.3: Surface unsupported firmware properties explicitly instead of silently dropping
            // them and failing later with an opaque readback mismatch.
            const RecordingConfig defaults;
            std::vector<std::string> unsupported_fields;
            if (cfg.video_width != defaults.video_width) unsupported_fields.push_back("video_width");
            if (cfg.video_height != defaults.video_height) unsupported_fields.push_back("video_height");
            if (cfg.video_fps != defaults.video_fps) unsupported_fields.push_back("video_fps");
            if (cfg.imu_sample_rate_hz != defaults.imu_sample_rate_hz) unsupported_fields.push_back("imu_sample_rate_hz");
            if (cfg.audio_enabled != defaults.audio_enabled) unsupported_fields.push_back("audio_enabled");
#ifndef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            if (cfg.container_format != defaults.container_format) unsupported_fields.push_back("container_format");
            if (!cfg.recording_filename.empty()) unsupported_fields.push_back("recording_filename");
#endif
            if (!unsupported_fields.empty()) {
                std::ostringstream oss;
                oss << "OrbbecSDK v2.9.0 does not expose firmware recording config properties for: ";
                for (size_t i = 0; i < unsupported_fields.size(); ++i) {
                    if (i > 0) oss << ", ";
                    oss << unsupported_fields[i];
                }
                oss << " (SDK limitation: only storage_location, split_duration_min, and recording_directory are writable)";
                return Status::failure(ErrorCode::ProtocolUnsupported, oss.str());
            }

            if (dev->isPropertySupported(OB_PROP_RECORDING_DESTINATION_INT, OB_PERMISSION_WRITE)) {
                dev->setIntProperty(OB_PROP_RECORDING_DESTINATION_INT,
                                    cfg.storage_location == StorageLocation::Host ? 1 : 0);
                last_storage_dest_[topology_uid] = cfg.storage_location;
            } else {
                return Status::failure(ErrorCode::ProtocolUnsupported,
                                       "OrbbecSDK/firmware does not support writing OB_PROP_RECORDING_DESTINATION_INT");
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            if (dev->isPropertySupported(OB_PROP_FW_RECORDING_FORMAT_INT, OB_PERMISSION_WRITE)) {
                dev->setIntProperty(OB_PROP_FW_RECORDING_FORMAT_INT,
                                    cfg.container_format == ContainerFormat::Mp4 ? 1 : 0);
            } else if (cfg.container_format != defaults.container_format) {
                return Status::failure(ErrorCode::ProtocolUnsupported,
                                       "OrbbecSDK/firmware does not support writing OB_PROP_FW_RECORDING_FORMAT_INT");
            }
#endif
            if (dev->isPropertySupported(OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT, OB_PERMISSION_WRITE)) {
                dev->setIntProperty(OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT,
                                    static_cast<int32_t>(cfg.split_duration_min));
            } else {
                return Status::failure(
                    ErrorCode::ProtocolUnsupported,
                    "OrbbecSDK/firmware does not support writing OB_PROP_FW_RECORDING_FILE_SPLIT_DURATION_MIN_INT");
            }
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
            auto daq = ob::DataAcquisitionDevice::fromDevice(dev);
            if (!cfg.recording_directory.empty()) {
                if (!dev->isPropertySupported(OB_STRUCT_FW_RECORDING_DIRECTORY, OB_PERMISSION_WRITE)) {
                    return Status::failure(ErrorCode::ProtocolUnsupported,
                                           "OrbbecSDK/firmware does not support writing OB_STRUCT_FW_RECORDING_DIRECTORY");
                }
                daq->setFwRecordingDirectory(cfg.recording_directory);
            }
            if (!cfg.recording_filename.empty()) {
                if (!dev->isPropertySupported(OB_STRUCT_FW_RECORDING_FILE_NAME, OB_PERMISSION_WRITE)) {
                    return Status::failure(ErrorCode::ProtocolUnsupported,
                                           "OrbbecSDK/firmware does not support writing OB_STRUCT_FW_RECORDING_FILE_NAME");
                }
                daq->setFwRecordingFileName(cfg.recording_filename);
            }
#else
            if (!cfg.recording_directory.empty()) {
                if (!dev->isPropertySupported(OB_STRUCT_FW_RECORDING_DIRECTORY, OB_PERMISSION_WRITE)) {
                    return Status::failure(ErrorCode::ProtocolUnsupported,
                                           "OrbbecSDK/firmware does not support writing OB_STRUCT_FW_RECORDING_DIRECTORY");
                }
                dev->setFwRecordingDirectory(cfg.recording_directory);
            }
#endif
            return Status::success();
        } catch (const std::exception& ex) {
            return Status::failure(classifyObError(ex), ex.what());
        }
    }

    Status startRecording(const std::string& topology_uid, StorageLocation dest) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
            if (!dev->isPropertySupported(OB_PROP_RECORDING_ACTION_INT, OB_PERMISSION_WRITE)) {
                return Status::failure(ErrorCode::ProtocolUnsupported,
                                       "Device does not support OB_PROP_RECORDING_ACTION_INT");
            }
            if (dev->isPropertySupported(OB_PROP_RECORDING_DESTINATION_INT, OB_PERMISSION_WRITE)) {
                dev->setIntProperty(OB_PROP_RECORDING_DESTINATION_INT,
                                    dest == StorageLocation::Host ? 1 : 0);
                last_storage_dest_[topology_uid] = dest;
            }
            dev->setIntProperty(OB_PROP_RECORDING_ACTION_INT, 1);
            return Status::success();
        } catch (const std::exception& ex) {
            return Status::failure(classifyObError(ex), ex.what());
        }
    }

    Status stopRecording(const std::string& topology_uid) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
            if (!dev->isPropertySupported(OB_PROP_RECORDING_ACTION_INT, OB_PERMISSION_WRITE)) {
                return Status::failure(ErrorCode::ProtocolUnsupported,
                                       "Device does not support OB_PROP_RECORDING_ACTION_INT");
            }
            dev->setIntProperty(OB_PROP_RECORDING_ACTION_INT, 0);
            return Status::success();
        } catch (const std::exception& ex) {
            return Status::failure(classifyObError(ex), ex.what());
        }
    }

    Status startStreams(const std::string& topology_uid,
                        const RecordingConfig& cfg,
                        FrameCallback cb) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
            auto pipeline = std::make_shared<ob::Pipeline>(dev);
            auto config = std::make_shared<ob::Config>();
            auto sensors = dev->getSensorList();
            if (sensors) {
                const uint32_t sc = sensors->getCount();
                for (uint32_t i = 0; i < sc; ++i) {
                    const OBSensorType st = sensors->getSensorType(i);
                    if (st == OB_SENSOR_COLOR || st == OB_SENSOR_IR_LEFT || st == OB_SENSOR_IR_RIGHT ||
                        st == OB_SENSOR_COLOR_LEFT || st == OB_SENSOR_COLOR_RIGHT) {
                        try {
                            auto sensor = sensors->getSensor(i);
                            auto profiles = sensor->getStreamProfileList();
                            if (profiles && profiles->getCount() > 0) {
                                std::shared_ptr<ob::StreamProfile> selected;
                                try {
                                    selected = profiles->getVideoStreamProfile(
                                        static_cast<int>(cfg.video_width),
                                        static_cast<int>(cfg.video_height),
                                        OB_FORMAT_ANY,
                                        static_cast<int>(cfg.video_fps));
                                } catch (...) {
                                }
                                if (!selected) {
                                    try {
                                        selected = profiles->getVideoStreamProfile(
                                            OB_WIDTH_ANY,
                                            OB_HEIGHT_ANY,
                                            OB_FORMAT_ANY,
                                            static_cast<int>(cfg.video_fps));
                                    } catch (...) {
                                    }
                                }
                                if (!selected) {
                                    selected = profiles->getProfile(0);
                                }
                                if (selected) {
                                    config->enableStream(selected);
                                }
                            }
                        } catch (...) {
                            // Best-effort per sensor; non-matching or busy sensor skipped.
                        }
                    } else if (st == OB_SENSOR_ACCEL || st == OB_SENSOR_GYRO) {
                        try {
                            auto sensor = sensors->getSensor(i);
                            auto profiles = sensor->getStreamProfileList();
                            if (profiles && profiles->getCount() > 0) {
                                config->enableStream(profiles->getProfile(0));
                            }
                        } catch (...) {
                        }
                    }
                }
            }

            // RL-10 & RL-20: zero-copy pointer + shared ownership, strictly device timestamp passthrough.
            pipeline->start(config, [cb = std::move(cb)](std::shared_ptr<ob::FrameSet> frameset) {
                if (!cb || !frameset) {
                    return;
                }
                const uint32_t count = frameset->getCount();
                for (uint32_t i = 0; i < count; ++i) {
                    auto frame = frameset->getFrame(static_cast<int>(i));
                    if (!frame) {
                        continue;
                    }
                    FrameView view;
                    const OBFrameType ft = frame->getType();
                    if (ft == OB_FRAME_IR_RIGHT || ft == OB_FRAME_COLOR_RIGHT) {
                        view.stream_type = StreamType::VideoRight;
                    } else if (ft == OB_FRAME_ACCEL || ft == OB_FRAME_GYRO) {
                        view.stream_type = StreamType::Imu;
                    } else {
                        view.stream_type = StreamType::VideoLeft;
                    }
                    view.sequence = frame->getIndex();
                    view.device_timestamp_us = frame->getTimeStampUs();
                    view.host_recv_timestamp_us = hostSteadyUs();
                    if (frame->is<ob::VideoFrame>()) {
                        auto vf = frame->as<ob::VideoFrame>();
                        view.width = vf->getWidth();
                        view.height = vf->getHeight();
                    }
                    view.data = frame->getData();
                    view.size_bytes = frame->getDataSize();
                    view.owner = frame;
                    cb(view);
                }
            });
            pipelines_[topology_uid] = pipeline;
            return Status::success();
        } catch (const std::exception& ex) {
            return Status::failure(classifyObError(ex), ex.what());
        }
    }

    Status stopStreams(const std::string& topology_uid) override {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pipelines_.find(topology_uid);
        if (it != pipelines_.end()) {
            try {
                if (it->second) {
                    it->second->stop();
                }
            } catch (const std::exception& ex) {
                pipelines_.erase(it);
                return Status::failure(classifyObError(ex), ex.what());
            }
            pipelines_.erase(it);
        }
        return Status::success();
    }

    Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid) override {
        return readRawPropertyString(topology_uid, OB_RAW_DATA_ALIGN_CALIB_YAML);
    }

    Result<std::string> readImuCalibrationYaml(const std::string& topology_uid) override {
        return readRawPropertyString(topology_uid, OB_RAW_DATA_IMU_CALIB_YAML);
    }

    Status flashFirmware(const std::string& topology_uid,
                         const std::string& image_path,
                         bool recovery_mode,
                         OtaProgressCallback progress_cb) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            if (!context_) {
                return Status::failure(ErrorCode::BackendUnavailable, "OrbbecSDK context is unavailable");
            }
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Status::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }

            std::string target_sn;
            if (auto info = dev->getDeviceInfo()) {
                if (const char* sn = info->getSerialNumber()) {
                    target_sn = sn;
                }
            }

            // Verified real-hardware dual-RGB EGO OTA flow (Orbbec model manual & orbbec_device_info.py):
            // Calling updateFirmware() directly on a normal 2BC5:1201 device always fails with
            // "Device Component 'firmware updater' not found! (status:114)".
            // Step 1: Switch normal device into EgoBoot recovery mode (1B20:0300 / 1B20:0301).
            std::shared_ptr<ob::Device> boot_dev;
            if (recovery_mode) {
                boot_dev = std::move(dev);
            } else {
                // OrbbecSDK v2.10.6+ exposes OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL (132, WRITE);
                // locked V1.0 OrbbecSDK v2.9.0_20260807 registers OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL (133, WRITE).
                OBPropertyID recovery_trigger_prop = OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL;
                if (dev->isPropertySupported(OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL, OB_PERMISSION_WRITE)) {
                    recovery_trigger_prop = OB_PROP_BOOT_INTO_RECOVERY_MODE_BOOL;
                } else if (dev->isPropertySupported(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, OB_PERMISSION_WRITE)) {
                    recovery_trigger_prop = OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL;
                } else {
                    return Status::failure(
                        ErrorCode::ProtocolUnsupported,
                        "Device does not support writable recovery-mode trigger property (132/133)");
                }
                if (progress_cb) {
                    progress_cb(OtaStage::Prepare, 50, "Switching EGO device into EgoBoot recovery mode");
                }
                try {
                    dev->setBoolProperty(recovery_trigger_prop, true);
                } catch (...) {
                    // Device reboots immediately; USB disconnect exception here is expected.
                }
                // Release old normal device handle before polling for EgoBoot recovery device.
                dev.reset();

                const auto boot_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
                while (std::chrono::steady_clock::now() < boot_deadline) {
                    std::this_thread::sleep_for(std::chrono::seconds(1));
                    auto dev_list = context_->queryDeviceList();
                    const uint32_t count = dev_list ? dev_list->getCount() : 0;
                    int normal_n = 0;
                    int boot_n = 0;
                    uint32_t boot_idx = 0;
                    for (uint32_t i = 0; i < count; ++i) {
                        const DeviceKind kind = classifyUsbIds(
                            static_cast<uint16_t>(dev_list->getVid(i)),
                            static_cast<uint16_t>(dev_list->getPid(i)));
                        if (kind == DeviceKind::Ego) {
                            ++normal_n;
                        } else if (isRecoveryKind(kind)) {
                            ++boot_n;
                            boot_idx = i;
                        }
                    }
                    if (boot_n > 1 || normal_n > 1 || (boot_n > 0 && normal_n > 0)) {
                        return Status::failure(
                            ErrorCode::OtaStagePrepareFailed,
                            "Multiple or mixed EGO devices detected during EgoBoot switch (boot=" +
                                std::to_string(boot_n) + ", normal=" + std::to_string(normal_n) +
                                "); OrbbecSDK EgoBoot (1b20:0300/0301) cannot disambiguate multiple EGO devices — "
                                "connect only the target device");
                    }
                    if (boot_n == 1) {
                        try {
                            boot_dev = dev_list->getDevice(boot_idx);
                            if (boot_dev) {
                                break;
                            }
                        } catch (...) {
                        }
                    }
                }
                if (!boot_dev) {
                    return Status::failure(
                        ErrorCode::OtaStagePrepareFailed,
                        "Timed out (60s) waiting for EgoBoot recovery device (1b20:0300/0301)");
                }
            }

            // Step 2: Execute synchronous firmware flash on EgoBoot recovery handle.
            ErrorCode failed_code = ErrorCode::Ok;
            std::string failed_msg;
            bool saw_stat_done = false;
            boot_dev->updateFirmware(
                image_path.c_str(),
                [&](OBFwUpdateState state, const char* message, uint8_t percent) {
                    const std::string detail = message ? message : "";
                    OtaStage stage = OtaStage::Write;
                    switch (state) {
                        case STAT_START: stage = OtaStage::Prepare; break;
                        case STAT_FILE_TRANSFER: stage = OtaStage::Transfer; break;
                        case STAT_VERIFY_IMAGE:
                        case STAT_VERIFY_SUCCESS: stage = OtaStage::Verify; break;
                        case STAT_IN_PROGRESS: stage = OtaStage::Write; break;
                        case STAT_DONE:
                            saw_stat_done = true;
                            stage = OtaStage::Reboot;
                            break;
                        case STAT_DONE_WITH_DUPLICATES:
                        case STAT_DONE_REBOOT_AND_REUPDATE:
                            saw_stat_done = true;
                            stage = OtaStage::Reboot;
                            break;
                        case ERR_VERIFY:
                        case ERR_MISMATCH:
                        case ERR_IMAGE_SIZE:
                            stage = OtaStage::Verify;
                            failed_code = ErrorCode::OtaStageVerifyFailed;
                            failed_msg = detail;
                            break;
                        case ERR_TRANSFER:
                        case ERR_FILE_READ:
                            stage = OtaStage::Transfer;
                            failed_code = ErrorCode::OtaStageTransferFailed;
                            failed_msg = detail;
                            break;
                        case ERR_PROGRAM:
                        case ERR_ERASE:
                        case ERR_FLASH_TYPE:
                        case ERR_DDR:
                            stage = OtaStage::Write;
                            failed_code = ErrorCode::OtaStageWriteFailed;
                            failed_msg = detail;
                            break;
                        case ERR_TIMEOUT:
                        case ERR_UNSUPPORT_DEV:
                        case ERR_INVALID_COUNT:
                        case ERR_OTHER:
                        default:
                            stage = OtaStage::Write;
                            failed_code = ErrorCode::OtaStageWriteFailed;
                            failed_msg = detail;
                            break;
                    }
                    if (progress_cb) {
                        progress_cb(stage, static_cast<int>(percent), detail);
                    }
                },
                /*async=*/false);

            // Release EgoBoot handle; the .bin U-Boot script runs `reset` automatically (never call reboot()).
            boot_dev.reset();

            if (failed_code != ErrorCode::Ok) {
                return Status::failure(failed_code, failed_msg.empty() ? "OrbbecSDK firmware update failed" : failed_msg);
            }
            if (!saw_stat_done) {
                return Status::failure(ErrorCode::OtaStageWriteFailed,
                                       "OrbbecSDK firmware update finished without STAT_DONE");
            }

            // Step 3: Wait up to 180s for normal 2BC5:1201 device to reconnect after automatic reboot.
            if (progress_cb) {
                progress_cb(OtaStage::Reboot, 50, "Waiting for EGO device to reconnect in normal mode");
            }
            const auto reconnect_deadline = std::chrono::steady_clock::now() + std::chrono::seconds(180);
            while (std::chrono::steady_clock::now() < reconnect_deadline) {
                std::this_thread::sleep_for(std::chrono::seconds(2));
                auto dev_list = context_->queryDeviceList();
                const uint32_t count = dev_list ? dev_list->getCount() : 0;
                for (uint32_t i = 0; i < count; ++i) {
                    const DeviceKind kind = classifyUsbIds(
                        static_cast<uint16_t>(dev_list->getVid(i)),
                        static_cast<uint16_t>(dev_list->getPid(i)));
                    if (kind != DeviceKind::Ego) {
                        continue;
                    }
                    const char* sn_c = dev_list->getSerialNumber(i);
                    const std::string cur_sn = sn_c ? sn_c : "";
                    if (!target_sn.empty() && !cur_sn.empty() && cur_sn != target_sn) {
                        continue;
                    }
                    try {
                        auto normal_dev = dev_list->getDevice(i);
                        if (normal_dev && normal_dev->getDeviceInfo()) {
                            if (progress_cb) {
                                progress_cb(OtaStage::Reboot, 100, "EGO device reconnected in normal mode");
                            }
                            return Status::success("OrbbecSDK firmware update completed and device reconnected");
                        }
                    } catch (...) {
                    }
                }
            }

            return Status::failure(
                ErrorCode::OtaStageRebootFailed,
                "Firmware write reported STAT_DONE, but normal EGO device did not reconnect within 180s");
        } catch (const std::exception& ex) {
            return Status::failure(ErrorCode::OtaStageWriteFailed, ex.what());
        }
    }

    Status rollbackFirmware(const std::string& topology_uid,
                            const std::string& previous_version) override {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                // P0.4: After entering EgoBoot (1b20:0300/0301), the normal-mode UID is gone.
                // Detect if the device is currently stranded in recovery mode and report clearly.
                bool recovery_present = false;
                if (context_) {
                    auto dev_list = context_->queryDeviceList();
                    const uint32_t count = dev_list ? dev_list->getCount() : 0;
                    for (uint32_t i = 0; i < count; ++i) {
                        const DeviceKind kind = classifyUsbIds(
                            static_cast<uint16_t>(dev_list->getVid(i)),
                            static_cast<uint16_t>(dev_list->getPid(i)));
                        if (isRecoveryKind(kind)) {
                            recovery_present = true;
                            break;
                        }
                    }
                }
                if (recovery_present) {
                    return Status::failure(
                        ErrorCode::OtaRollbackFailed,
                        "Device is in EgoBoot recovery mode (1b20:0300/0301, yellow LED) after original UID '" +
                            topology_uid + "' disconnected; OrbbecSDK v2.9.0 / single-slot firmware does not support "
                            "automatic rollback to '" + previous_version +
                            "' — recover by re-flashing a known-good .bin via 'ego-cli ota --image <good.bin>'");
                }
                return Status::failure(
                    ErrorCode::OtaRollbackFailed,
                    "Original device UID '" + topology_uid + "' not found for rollback to '" + previous_version +
                        "' and no EgoBoot recovery device detected; OrbbecSDK does not provide an automatic rollback API");
            }
            bool in_recovery = false;
            if (dev->isPropertySupported(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL, OB_PERMISSION_READ)) {
                in_recovery = dev->getBoolProperty(OB_PROP_DEVICE_IN_RECOVERY_MODE_BOOL);
            }
            if (in_recovery) {
                return Status::failure(
                    ErrorCode::OtaRollbackFailed,
                    "Device '" + topology_uid + "' is in EgoBoot recovery mode; OrbbecSDK/single-slot firmware "
                    "cannot automatically roll back to '" + previous_version +
                        "' via reboot — re-flash a known-good .bin via 'ego-cli ota --image <good.bin>'");
            }
            // OrbbecSDK v2.9.0 / RPE1-2 single-slot firmware has no native rollback API; do not report fake rollback.
            return Status::failure(
                ErrorCode::OtaRollbackFailed,
                "OrbbecSDK v2.9.0 / RPE1-2 single-slot firmware does not support automatic firmware rollback to '" +
                    previous_version + "'; verify active firmware with 'ego-cli version' or re-flash a known-good .bin");
        } catch (const std::exception& ex) {
            return Status::failure(ErrorCode::OtaRollbackFailed, ex.what());
        }
    }

private:
    std::shared_ptr<ob::Device> openDeviceByUidLocked(const std::string& topology_uid) {
        if (!context_) {
            return nullptr;
        }
        auto dev_list = context_->queryDeviceList();
        if (!dev_list || dev_list->getCount() == 0) {
            return nullptr;
        }
        return dev_list->getDeviceByUid(topology_uid.c_str());
    }

    Result<std::string> readRawPropertyString(const std::string& topology_uid, OBPropertyID prop_id) {
        std::lock_guard<std::mutex> lock(mutex_);
        try {
            auto dev = openDeviceByUidLocked(topology_uid);
            if (!dev) {
                return Result<std::string>::failure(ErrorCode::DeviceNotFound, "Device not found: " + topology_uid);
            }
            if (!dev->isPropertySupported(prop_id, OB_PERMISSION_READ)) {
                return Result<std::string>::failure(ErrorCode::ProtocolUnsupported,
                                                    "Raw calibration property unsupported by firmware");
            }
            std::string raw_out;
            dev->getRawData(prop_id, [&](OBDataTranState state, OBDataChunk* chunk) {
                if (state == DATA_TRAN_STAT_TRANSFERRING && chunk && chunk->data && chunk->size > 0) {
                    raw_out.append(reinterpret_cast<const char*>(chunk->data), chunk->size);
                }
            });
            return Result<std::string>::success(std::move(raw_out));
        } catch (const std::exception& ex) {
            return Result<std::string>::failure(classifyObError(ex), ex.what());
        }
    }

    mutable std::mutex mutex_;
    mutable std::mutex state_cache_mutex_;
    mutable std::condition_variable state_cache_cv_;
    std::unique_ptr<ob::Context> context_;
    std::unordered_map<std::string, std::shared_ptr<ob::Pipeline>> pipelines_;
    std::unordered_map<std::string, EgoStateReport> cached_ego_states_;
    std::unordered_map<std::string, StorageLocation> last_storage_dest_;
#ifdef ROBOPARTY_EGO_HAS_DATA_ACQUISITION_API
    std::unordered_map<std::string, std::shared_ptr<ob::DataAcquisitionDevice>> daq_state_holders_;
#else
    std::unordered_map<std::string, std::shared_ptr<ob::Device>> v290_state_holders_;
#endif
};

#else

// Offline / unit-test stub compiled when ROBOPARTY_EGO_WITH_ORBBEC_SDK=OFF.
// Strictly preserves RL-27: never bypasses OrbbecSDK with raw libusb/V4L2/UVC.
class OrbbecSdkStubBackend final : public IEgoSdkBackend {
public:
    std::string backendName() const override { return "orbbec_sdk_stub"; }

    std::string sdkRuntimeVersion() const override {
#ifdef ROBOPARTY_EGO_UPSTREAM_SDK_VERSION
        return ROBOPARTY_EGO_UPSTREAM_SDK_VERSION;
#else
        return "2.9.0";
#endif
    }

    Result<std::vector<DeviceDescriptor>> enumerateDevices() override {
        // Returns empty list cleanly so no-device CLI paths (e.g. `ego-cli version`) satisfy RL-23.
        return Result<std::vector<DeviceDescriptor>>::success({});
    }

    Result<EgoStateReport> queryState(const std::string& /*topology_uid*/) override {
        return Result<EgoStateReport>::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status subscribeState(const std::string& /*topology_uid*/, EgoStateCallback /*cb*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Result<TfCardStatus> queryTfCard(const std::string& /*topology_uid*/) override {
        return Result<TfCardStatus>::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Result<RecordingConfig> readRecordingConfig(const std::string& /*topology_uid*/) override {
        return Result<RecordingConfig>::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status writeRecordingConfig(const std::string& /*topology_uid*/, const RecordingConfig& /*cfg*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status startRecording(const std::string& /*topology_uid*/, StorageLocation /*dest*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status stopRecording(const std::string& /*topology_uid*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status startStreams(const std::string& /*topology_uid*/,
                        const RecordingConfig& /*cfg*/,
                        FrameCallback /*cb*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status stopStreams(const std::string& /*topology_uid*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Result<std::string> readCameraCalibrationYaml(const std::string& /*topology_uid*/) override {
        return Result<std::string>::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Result<std::string> readImuCalibrationYaml(const std::string& /*topology_uid*/) override {
        return Result<std::string>::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status flashFirmware(const std::string& /*topology_uid*/,
                         const std::string& /*image_path*/,
                         bool /*recovery_mode*/,
                         OtaProgressCallback /*progress_cb*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

    Status rollbackFirmware(const std::string& /*topology_uid*/,
                            const std::string& /*previous_version*/) override {
        return Status::failure(ErrorCode::BackendUnavailable, unavailableMsg());
    }

private:
    static std::string unavailableMsg() {
        return "OrbbecSDK runtime not linked (built with ROBOPARTY_EGO_WITH_ORBBEC_SDK=OFF; "
               "per RL-27 raw USB/V4L2 bypass is forbidden)";
    }
};

#endif

} // namespace

std::shared_ptr<IEgoSdkBackend> createOrbbecSdkBackend() {
#ifdef ROBOPARTY_EGO_WITH_ORBBEC_SDK
    return std::make_shared<OrbbecSdkBackend>();
#else
    return std::make_shared<OrbbecSdkStubBackend>();
#endif
}

} // namespace roboparty::ego
