#pragma once

#include "roboparty/ego/types.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace roboparty::ego {

enum class OtaStage {
    Prepare = 0,
    Transfer = 1,
    Verify = 2,
    Write = 3,
    Reboot = 4,
};

std::string toString(OtaStage stage);

using FrameCallback = std::function<void(const FrameView&)>;
using EgoStateCallback = std::function<void(const EgoStateReport&)>;
using OtaProgressCallback = std::function<void(OtaStage stage, int percent, const std::string& detail)>;

// Abstract backend interface.
// Production uses OrbbecSdkBackend (ONLY device channel per RL-27);
// Unit tests use MockSdkBackend for deterministic hardware-free validation.
class IEgoSdkBackend {
public:
    virtual ~IEgoSdkBackend() = default;

    virtual std::string backendName() const = 0;
    virtual std::string sdkRuntimeVersion() const = 0;

    // Enumerate all connected Orbbec/EGO/recovery devices (including USB topology).
    virtual Result<std::vector<DeviceDescriptor>> enumerateDevices() = 0;

    // Query device work state, error flags, and LED status (HID state report / recovery flag).
    virtual Result<EgoStateReport> queryState(const std::string& topology_uid) = 0;

    // Subscribe to device state updates (physical button start/stop synchronization, RL-07).
    virtual Status subscribeState(const std::string& topology_uid, EgoStateCallback cb) = 0;

    // Query TF card status and capacity (OB_STRUCT_GET_TF_CARD_CAPACITY + compliance metadata).
    virtual Result<TfCardStatus> queryTfCard(const std::string& topology_uid) = 0;

    // Read/write recording configuration (Section 4.8 / RL-22).
    virtual Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid) = 0;
    virtual Status writeRecordingConfig(const std::string& topology_uid, const RecordingConfig& cfg) = 0;

    // Software-triggered recording start/stop coordinated with device state (RL-07).
    virtual Status startRecording(const std::string& topology_uid, StorageLocation dest) = 0;
    virtual Status stopRecording(const std::string& topology_uid) = 0;

    // Multi-stream zero-copy subscription (Video, IMU, Audio, Event; RL-10 / RL-20).
    virtual Status startStreams(const std::string& topology_uid,
                                const RecordingConfig& cfg,
                                FrameCallback cb) = 0;
    virtual Status stopStreams(const std::string& topology_uid) = 0;

    // Calibration raw YAML passthrough from device flash (OB_RAW_DATA_ALIGN_CALIB_YAML / IMU).
    virtual Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid) = 0;
    virtual Result<std::string> readImuCalibrationYaml(const std::string& topology_uid) = 0;

    // Firmware flash & rollback through OrbbecSDK (Device::updateFirmware / reboot).
    virtual Status flashFirmware(const std::string& topology_uid,
                                 const std::string& image_path,
                                 bool recovery_mode,
                                 OtaProgressCallback progress_cb) = 0;

    virtual Status rollbackFirmware(const std::string& topology_uid,
                                    const std::string& previous_version) = 0;
};

// Factory for production OrbbecSDK backend (ONLY real hardware channel, RL-27)
std::shared_ptr<IEgoSdkBackend> createOrbbecSdkBackend();

} // namespace roboparty::ego
