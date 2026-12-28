// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file sdk_backend.hpp
 * @brief Abstract hardware backend interface and production OrbbecSDK backend factory.
 */

#pragma once

#include "roboparty/ego/types.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace roboparty::ego {

/**
 * @brief Sequential execution stages of a firmware OTA upgrade.
 */
enum class OtaStage {
    Prepare = 0,   ///< Image inspection, lock acquisition, and device preparation.
    Transfer = 1,  ///< Firmware payload transfer to device.
    Verify = 2,    ///< Checksum and integrity verification.
    Write = 3,     ///< Non-volatile flash write.
    Reboot = 4,    ///< Device reboot and post-upgrade verification.
};

/**
 * @brief Convert an OtaStage enum value to its canonical lowercase string.
 * @param stage OTA stage enum value.
 * @return String name ("prepare", "transfer", "verify", "write", "reboot", or "unknown").
 * @note Pure function with no side effects.
 */
std::string toString(OtaStage stage);

/** @brief Zero-copy callback invoked for each incoming stream frame. */
using FrameCallback = std::function<void(const FrameView&)>;
/** @brief Callback invoked on device work state / physical button transitions. */
using EgoStateCallback = std::function<void(const EgoStateReport&)>;
/** @brief Callback invoked to report OTA stage progress (percent in [0, 100]). */
using OtaProgressCallback = std::function<void(OtaStage stage, int percent, const std::string& detail)>;

/**
 * @brief Abstract device backend interface decoupling EgoSdk from hardware transport.
 * @note Production builds use OrbbecSdkBackend (sole hardware access channel);
 *       developer/amd64 hosts may inject MockSdkBackend for offline workflows.
 */
class IEgoSdkBackend {
public:
    virtual ~IEgoSdkBackend() = default;

    /**
     * @brief Return the human-readable backend implementation name.
     * @return Backend identifier (e.g. "orbbec" or "mock").
     */
    virtual std::string backendName() const = 0;

    /**
     * @brief Return the underlying runtime SDK version string.
     * @return Semantic version string (e.g. "2.9.0").
     */
    virtual std::string sdkRuntimeVersion() const = 0;

    /**
     * @brief Enumerate all connected Orbbec/EGO/recovery devices including USB topology metadata.
     * @return Result containing discovered DeviceDescriptor entries, or an error code on backend failure.
     * @note May perform USB bus enumeration I/O.
     */
    virtual Result<std::vector<DeviceDescriptor>> enumerateDevices() = 0;

    /**
     * @brief Query current device work state, error bitmask, and LED status.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Result containing EgoStateReport, or DeviceNotFound / PermissionDenied / ProtocolUnsupported.
     * @note Performs device HID/vendor control I/O.
     */
    virtual Result<EgoStateReport> queryState(const std::string& topology_uid) = 0;

    /**
     * @brief Subscribe to asynchronous device state updates including physical button events.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param cb Callback invoked on state changes.
     * @return Status::Ok on success, or an error status if device/subscription is unavailable.
     * @note Side effects: registers an active state callback on the backend.
     */
    virtual Status subscribeState(const std::string& topology_uid, EgoStateCallback cb) = 0;

    /**
     * @brief Query TF card presence, capacity, filesystem, and write-speed compliance fields.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Result containing TfCardStatus, or an error code on communication failure.
     * @note Performs device control I/O.
     */
    virtual Result<TfCardStatus> queryTfCard(const std::string& topology_uid) = 0;

    /**
     * @brief Read active recording configuration from the target device.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Result containing RecordingConfig, or an error code on failure.
     * @note Performs device control I/O.
     */
    virtual Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid) = 0;

    /**
     * @brief Write recording configuration parameters to the target device.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param cfg Full RecordingConfig payload to apply.
     * @return Status::Ok on success, or an error code if rejected by device/backend.
     * @note Side effects: mutates device-side recording configuration registers.
     */
    virtual Status writeRecordingConfig(const std::string& topology_uid, const RecordingConfig& cfg) = 0;

    /**
     * @brief Trigger software-initiated recording start coordinated with device state.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param dest Destination storage medium (SdCard or Host).
     * @return Status::Ok on success, or an error code on invalid state/storage fault.
     * @note Side effects: starts recording on the target device and updates LED state.
     */
    virtual Status startRecording(const std::string& topology_uid, StorageLocation dest) = 0;

    /**
     * @brief Trigger software-initiated recording stop and safe file finalization.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Status::Ok on success, or an error code on communication failure.
     * @note Side effects: stops active recording on the target device.
     */
    virtual Status stopRecording(const std::string& topology_uid) = 0;

    /**
     * @brief Start multi-stream zero-copy frame delivery (Video, IMU, Audio, Event).
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param cfg Stream and recording configuration.
     * @param cb Zero-copy callback invoked for each received frame.
     * @return Status::Ok on success, or an error code if streaming cannot start.
     * @note Side effects: opens USB streaming endpoints and invokes @p cb from SDK worker threads.
     */
    virtual Status startStreams(const std::string& topology_uid,
                                const RecordingConfig& cfg,
                                FrameCallback cb) = 0;

    /**
     * @brief Stop active multi-stream delivery for the specified device.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Status::Ok on success, or an error code on failure.
     * @note Side effects: stops SDK streaming threads and releases streaming endpoints.
     */
    virtual Status stopStreams(const std::string& topology_uid) = 0;

    /**
     * @brief Read raw camera alignment calibration YAML directly from device flash.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Result containing raw YAML text, or an error code on failure.
     * @note Performs read-only device flash I/O.
     */
    virtual Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid) = 0;

    /**
     * @brief Read raw IMU calibration YAML directly from device flash.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @return Result containing raw YAML text, or an error code on failure.
     * @note Performs read-only device flash I/O.
     */
    virtual Result<std::string> readImuCalibrationYaml(const std::string& topology_uid) = 0;

    /**
     * @brief Flash a validated firmware image onto the target device through OrbbecSDK.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param image_path Path to the validated firmware image file.
     * @param recovery_mode True when flashing a device already in SigmaStar recovery mode.
     * @param progress_cb Optional progress callback invoked across OTA stages.
     * @return Status::Ok on successful flash and reboot, or an OtaStage*Failed error code.
     * @note Side effects: writes non-volatile device flash and reboots the target device.
     */
    virtual Status flashFirmware(const std::string& topology_uid,
                                 const std::string& image_path,
                                 bool recovery_mode,
                                 OtaProgressCallback progress_cb) = 0;

    /**
     * @brief Attempt firmware rollback to a previously known working version after a failed upgrade.
     * @param topology_uid Target device USB topology path or SDK UID.
     * @param previous_version Firmware version string recorded prior to the failed OTA attempt.
     * @return Status::Ok if rollback succeeds, or ErrorCode::OtaRollbackFailed / ProtocolUnsupported.
     * @note Side effects: may trigger device recovery/reboot operations.
     */
    virtual Status rollbackFirmware(const std::string& topology_uid,
                                    const std::string& previous_version) = 0;
};

/**
 * @brief Create the production OrbbecSDK backend instance.
 * @return Shared pointer to an OrbbecSdkBackend (or unavailable stub when compiled without OrbbecSDK).
 * @note Loads /etc/ego/ego.xml (or ROBOPARTY_EGO_ORBBEC_CONFIG) and sets SDK extensions directory.
 */
std::shared_ptr<IEgoSdkBackend> createOrbbecSdkBackend();

} // namespace roboparty::ego
