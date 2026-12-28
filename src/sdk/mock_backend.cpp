// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/ota_manager.hpp"

#include <utility>

namespace roboparty::ego {

void MockSdkBackend::setDevices(std::vector<MockDeviceEntry> devices) {
    std::lock_guard<std::mutex> lock(mutex_);
    devices_ = std::move(devices);
    for (auto& entry : devices_) {
        if (entry.desc.kind == DeviceKind::Unknown && entry.desc.vid != 0) {
            entry.desc.kind = classifyUsbIds(entry.desc.vid, entry.desc.pid);
        }
        if (isRecoveryKind(entry.desc.kind)) {
            entry.desc.in_recovery_mode = true;
            entry.state.in_recovery_mode = true;
            entry.state.work_state = EgoWorkState::RecoveryMode;
        }
        if (entry.desc.usb_topology_path.empty()) {
            entry.desc.usb_topology_path = entry.desc.uid;
        }
    }
}

void MockSdkBackend::addDevice(MockDeviceEntry device) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (device.desc.kind == DeviceKind::Unknown && device.desc.vid != 0) {
        device.desc.kind = classifyUsbIds(device.desc.vid, device.desc.pid);
    }
    if (isRecoveryKind(device.desc.kind)) {
        device.desc.in_recovery_mode = true;
        device.state.in_recovery_mode = true;
        device.state.work_state = EgoWorkState::RecoveryMode;
    }
    if (device.desc.usb_topology_path.empty()) {
        device.desc.usb_topology_path = device.desc.uid;
    }
    devices_.push_back(std::move(device));
}

void MockSdkBackend::clearDevices() {
    std::lock_guard<std::mutex> lock(mutex_);
    devices_.clear();
    state_cbs_.clear();
    active_frame_cb_ = nullptr;
}

void MockSdkBackend::setRuntimeVersion(std::string version) {
    std::lock_guard<std::mutex> lock(mutex_);
    runtime_version_ = std::move(version);
}

void MockSdkBackend::emitFrame(const FrameView& frame) {
    FrameCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = active_frame_cb_;
    }
    if (cb) {
        cb(frame);
    }
}

Status MockSdkBackend::simulatePhysicalButtonToggle(const std::string& topology_uid) {
    EgoStateCallback cb;
    EgoStateReport report;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        MockDeviceEntry* dev = findDeviceLocked(topology_uid);
        if (!dev) {
            return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
        }
        if (!dev->desc.accessible) {
            return Status::failure(
                dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
                "Permission denied accessing device: " + topology_uid);
        }
        if (dev->protocol_unsupported) {
            return Status::failure(ErrorCode::ProtocolUnsupported, "Mock device protocol unsupported");
        }
        if (dev->desc.in_recovery_mode || dev->state.in_recovery_mode ||
            dev->state.work_state == EgoWorkState::FwUpgrading ||
            dev->state.work_state == EgoWorkState::Fault) {
            return Status::failure(ErrorCode::DeviceBusy,
                                   "Physical button toggle rejected in state: " + toString(dev->state.work_state));
        }

        if (dev->state.isRecordingActive()) {
            dev->state.work_state = EgoWorkState::RecordSaved;
            dev->state.recording_duration_valid = true;
            if (dev->state.recording_duration_ms == 0) {
                dev->state.recording_duration_ms = 5000;
            }
        } else {
            dev->state.work_state = EgoWorkState::Recording;
            dev->state.recording_duration_valid = false;
        }
        dev->state.triggered_by_physical_button = true;
        ++dev->state.sequence;
        report = dev->state;

        auto it = state_cbs_.find(dev->desc.uid);
        if (it == state_cbs_.end()) {
            it = state_cbs_.find(dev->desc.usb_topology_path);
        }
        if (it != state_cbs_.end()) {
            cb = it->second;
        }
    }
    if (cb) {
        cb(report);
    }
    return Status::success();
}

Result<std::vector<DeviceDescriptor>> MockSdkBackend::enumerateDevices() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<DeviceDescriptor> out;
    out.reserve(devices_.size());
    for (const auto& entry : devices_) {
        out.push_back(entry.desc);
    }
    return Result<std::vector<DeviceDescriptor>>::success(std::move(out));
}

Result<EgoStateReport> MockSdkBackend::queryState(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Result<EgoStateReport>::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Result<EgoStateReport>::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Result<EgoStateReport>::failure(ErrorCode::ProtocolUnsupported,
                                               "Device firmware does not support EGO state report protocol");
    }
    EgoStateReport state = dev->state;
    if (dev->desc.in_recovery_mode || isRecoveryKind(dev->desc.kind)) {
        state.in_recovery_mode = true;
        state.work_state = EgoWorkState::RecoveryMode;
    }
    return Result<EgoStateReport>::success(state);
}

Status MockSdkBackend::subscribeState(const std::string& topology_uid, EgoStateCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Status::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Status::failure(ErrorCode::ProtocolUnsupported,
                               "Device firmware does not support state subscription");
    }
    if (cb) {
        state_cbs_[dev->desc.uid] = std::move(cb);
    } else {
        state_cbs_.erase(dev->desc.uid);
        state_cbs_.erase(dev->desc.usb_topology_path);
    }
    return Status::success();
}

Result<TfCardStatus> MockSdkBackend::queryTfCard(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Result<TfCardStatus>::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Result<TfCardStatus>::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Result<TfCardStatus>::failure(ErrorCode::ProtocolUnsupported,
                                             "Device does not support TF card query");
    }
    return Result<TfCardStatus>::success(dev->tf_card);
}

Result<RecordingConfig> MockSdkBackend::readRecordingConfig(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Result<RecordingConfig>::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Result<RecordingConfig>::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Result<RecordingConfig>::failure(ErrorCode::ProtocolUnsupported,
                                                "Device does not support recording config read");
    }
    return Result<RecordingConfig>::success(dev->config);
}

Status MockSdkBackend::writeRecordingConfig(const std::string& topology_uid, const RecordingConfig& cfg) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Status::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Status::failure(ErrorCode::ProtocolUnsupported,
                               "Device does not support recording config write");
    }
    if (dev->state.isRecordingActive() && cfg.storage_location != dev->config.storage_location) {
        return Status::failure(ErrorCode::StorageSwitchForbidden,
                               "Storage location cannot be switched while recording is active");
    }
    dev->config = cfg;
    if (dev->readback_mismatch) {
        // Simulate a firmware write that silently drifted to test RL-22 readback verification.
        dev->config.split_duration_min = cfg.split_duration_min + 1;
    }
    return Status::success();
}

Status MockSdkBackend::startRecording(const std::string& topology_uid, StorageLocation dest) {
    EgoStateCallback cb;
    EgoStateReport report;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        MockDeviceEntry* dev = findDeviceLocked(topology_uid);
        if (!dev) {
            return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
        }
        if (!dev->desc.accessible) {
            return Status::failure(
                dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
                "Permission denied accessing device: " + topology_uid);
        }
        if (dev->protocol_unsupported) {
            return Status::failure(ErrorCode::ProtocolUnsupported,
                                   "Device does not support recording control");
        }
        if (dev->desc.in_recovery_mode || dev->state.in_recovery_mode) {
            return Status::failure(ErrorCode::DeviceBusy, "Device is in recovery mode");
        }
        if (dev->state.isRecordingActive()) {
            if (dest != dev->config.storage_location) {
                return Status::failure(ErrorCode::StorageSwitchForbidden,
                                       "Recording already active; cannot switch storage location");
            }
            // RL-07: idempotent coordination if recording was already started via physical button.
            return Status::success("Recording already active (synchronized with device state)");
        }
        dev->config.storage_location = dest;
        dev->state.work_state = EgoWorkState::Recording;
        dev->state.triggered_by_physical_button = false;
        dev->state.recording_duration_valid = false;
        ++dev->state.sequence;
        report = dev->state;

        auto it = state_cbs_.find(dev->desc.uid);
        if (it == state_cbs_.end()) {
            it = state_cbs_.find(dev->desc.usb_topology_path);
        }
        if (it != state_cbs_.end()) {
            cb = it->second;
            notify = true;
        }
    }
    if (notify && cb) {
        cb(report);
    }
    return Status::success();
}

Status MockSdkBackend::stopRecording(const std::string& topology_uid) {
    EgoStateCallback cb;
    EgoStateReport report;
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        MockDeviceEntry* dev = findDeviceLocked(topology_uid);
        if (!dev) {
            return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
        }
        if (!dev->desc.accessible) {
            return Status::failure(
                dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
                "Permission denied accessing device: " + topology_uid);
        }
        if (dev->protocol_unsupported) {
            return Status::failure(ErrorCode::ProtocolUnsupported,
                                   "Device does not support recording control");
        }
        if (!dev->state.isRecordingActive()) {
            // RL-07: idempotent if already stopped via physical button.
            return Status::success("Recording already stopped (synchronized with device state)");
        }
        dev->state.work_state = EgoWorkState::RecordSaved;
        dev->state.triggered_by_physical_button = false;
        dev->state.recording_duration_valid = true;
        if (dev->state.recording_duration_ms == 0) {
            dev->state.recording_duration_ms = 1000;
        }
        ++dev->state.sequence;
        report = dev->state;

        auto it = state_cbs_.find(dev->desc.uid);
        if (it == state_cbs_.end()) {
            it = state_cbs_.find(dev->desc.usb_topology_path);
        }
        if (it != state_cbs_.end()) {
            cb = it->second;
            notify = true;
        }
    }
    if (notify && cb) {
        cb(report);
    }
    return Status::success();
}

Status MockSdkBackend::startStreams(const std::string& topology_uid,
                                    const RecordingConfig& /*cfg*/,
                                    FrameCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Status::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Status::failure(ErrorCode::ProtocolUnsupported, "Device does not support streaming");
    }
    active_frame_cb_ = std::move(cb);
    return Status::success();
}

Status MockSdkBackend::stopStreams(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    active_frame_cb_ = nullptr;
    return Status::success();
}

Result<std::string> MockSdkBackend::readCameraCalibrationYaml(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Result<std::string>::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Result<std::string>::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Result<std::string>::failure(ErrorCode::ProtocolUnsupported,
                                            "Camera calibration YAML not supported");
    }
    return Result<std::string>::success(dev->camera_calib_yaml);
}

Result<std::string> MockSdkBackend::readImuCalibrationYaml(const std::string& topology_uid) {
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Result<std::string>::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Result<std::string>::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (dev->protocol_unsupported) {
        return Result<std::string>::failure(ErrorCode::ProtocolUnsupported,
                                            "IMU calibration YAML not supported");
    }
    return Result<std::string>::success(dev->imu_calib_yaml);
}

Status MockSdkBackend::flashFirmware(const std::string& topology_uid,
                                     const std::string& image_path,
                                     bool recovery_mode,
                                     OtaProgressCallback progress_cb) {
    ++flash_calls_;

    int fail_stage = -1;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        MockDeviceEntry* dev = findDeviceLocked(topology_uid);
        if (!dev) {
            return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
        }
        if (!dev->desc.accessible) {
            return Status::failure(
                dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
                "Permission denied accessing device: " + topology_uid);
        }
        if (dev->protocol_unsupported) {
            return Status::failure(ErrorCode::ProtocolUnsupported, "Device does not support OTA");
        }
        fail_stage = dev->fail_ota_stage;
        dev->state.work_state = EgoWorkState::FwUpgrading;
    }

    const OtaStage stages[] = {
        OtaStage::Prepare,
        OtaStage::Transfer,
        OtaStage::Verify,
        OtaStage::Write,
        OtaStage::Reboot,
    };

    auto stageErrorCode = [](OtaStage s) -> ErrorCode {
        switch (s) {
            case OtaStage::Prepare: return ErrorCode::OtaStagePrepareFailed;
            case OtaStage::Transfer: return ErrorCode::OtaStageTransferFailed;
            case OtaStage::Verify: return ErrorCode::OtaStageVerifyFailed;
            case OtaStage::Write: return ErrorCode::OtaStageWriteFailed;
            case OtaStage::Reboot: return ErrorCode::OtaStageRebootFailed;
        }
        return ErrorCode::UnknownError;
    };

    for (OtaStage st : stages) {
        if (progress_cb) {
            progress_cb(st, 0, "Starting OTA stage " + toString(st));
        }
        if (fail_stage == static_cast<int>(st)) {
            const std::string msg = "Mock injected OTA failure at stage " + toString(st);
            if (progress_cb) {
                progress_cb(st, 50, msg);
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (MockDeviceEntry* dev = findDeviceLocked(topology_uid)) {
                dev->state.work_state = EgoWorkState::Fault;
                dev->state.error_flags |= kEgoErrFwUpgrade;
            }
            return Status::failure(stageErrorCode(st), msg);
        }
        if (progress_cb) {
            progress_cb(st, 100, "Completed OTA stage " + toString(st));
        }
    }

    // Parse version from image so mock device reflects the newly flashed firmware.
    std::string new_version;
    auto img_info = inspectFirmwareImage(image_path);
    if (img_info.ok() && !img_info.value.version.empty()) {
        new_version = img_info.value.version;
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        MockDeviceEntry* dev = findDeviceLocked(topology_uid);
        if (dev) {
            if (!new_version.empty()) {
                dev->desc.firmware_version = new_version;
            }
            if (recovery_mode || dev->desc.in_recovery_mode || isRecoveryKind(dev->desc.kind)) {
                dev->desc.in_recovery_mode = false;
                dev->desc.vid = 0x2bc5;
                dev->desc.pid = 0x1201;
                dev->desc.kind = DeviceKind::Ego;
                if (dev->desc.model.empty() || dev->desc.model == "Recovery" ||
                    dev->desc.model == "SigmaStarRecovery") {
                    dev->desc.model = "RPE1-2";
                }
            }
            dev->state.in_recovery_mode = false;
            dev->state.work_state = EgoWorkState::Ready;
            dev->state.error_flags &= ~kEgoErrFwUpgrade;
            ++dev->state.sequence;
        }
    }
    return Status::success("Firmware flashed successfully");
}

Status MockSdkBackend::rollbackFirmware(const std::string& topology_uid,
                                        const std::string& previous_version) {
    ++rollback_calls_;
    std::lock_guard<std::mutex> lock(mutex_);
    MockDeviceEntry* dev = findDeviceLocked(topology_uid);
    if (!dev) {
        return Status::failure(ErrorCode::DeviceNotFound, "Mock device not found: " + topology_uid);
    }
    if (!dev->desc.accessible) {
        return Status::failure(
            dev->desc.access_error != ErrorCode::Ok ? dev->desc.access_error : ErrorCode::PermissionDenied,
            "Permission denied accessing device: " + topology_uid);
    }
    if (!dev->rollback_succeeds) {
        return Status::failure(ErrorCode::OtaRollbackFailed, "Mock device rejected firmware rollback");
    }
    if (!previous_version.empty()) {
        dev->desc.firmware_version = previous_version;
    }
    dev->desc.in_recovery_mode = false;
    dev->state.in_recovery_mode = false;
    dev->state.work_state = EgoWorkState::Ready;
    dev->state.error_flags &= ~kEgoErrFwUpgrade;
    ++dev->state.sequence;
    return Status::success("Rolled back to firmware " + previous_version);
}

MockDeviceEntry* MockSdkBackend::findDeviceLocked(const std::string& topology_uid) {
    for (auto& entry : devices_) {
        if (entry.desc.uid == topology_uid || entry.desc.usb_topology_path == topology_uid) {
            return &entry;
        }
    }
    return nullptr;
}

} // namespace roboparty::ego
