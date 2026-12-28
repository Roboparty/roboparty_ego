// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

/**
 * @file ego_sdk.hpp
 * @brief High-level RoboParty EGO host SDK wrapper and mock backend controller.
 */

#pragma once

#include "roboparty/ego/sdk_backend.hpp"
#include "roboparty/ego/types.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace roboparty::ego {

/**
 * @brief Runtime per-stream health and timestamp monotonicity statistics.
 */
struct StreamStats {
    uint64_t frames_received = 0;          ///< Total frames delivered to the consumer callback.
    uint64_t frames_dropped = 0;           ///< Total frames detected as skipped via sequence gaps.
    uint64_t last_device_timestamp_us = 0; ///< Most recent device timestamp in microseconds.
    uint64_t non_monotonic_count = 0;      ///< Number of frames whose timestamp moved backwards.
    double observed_fps = 0.0;             ///< Observed average frame rate in FPS.
};

/**
 * @brief Policy thresholds for USB 2.0 bandwidth assessment and automatic degradation.
 */
struct DegradationPolicy {
    double usb2_budget_mbps = 320.0;   ///< Practical payload budget under USB 2.0 (480 Mbps wire rate).
    double fps_warning_ratio = 0.90;   ///< Ratio below target FPS that triggers a low-FPS warning.
    uint32_t fallback_width = 1280;    ///< Degraded fallback video width in pixels.
    uint32_t fallback_height = 800;    ///< Degraded fallback video height in pixels.
    uint32_t fallback_fps = 20;        ///< Degraded fallback video frame rate in FPS.
};

/**
 * @brief Policy thresholds for TF card compliance and low-space safe finalization.
 */
struct TfCardPolicy {
    double min_sustained_write_mbps = 50.0;                             ///< Minimum required sustained write speed (MB/s).
    uint64_t low_space_warn_bytes = 2ULL * 1024ULL * 1024ULL * 1024ULL; ///< Warning threshold (2 GiB).
    uint64_t safe_stop_bytes = 1ULL * 1024ULL * 1024ULL * 1024ULL;      ///< Safe recording stop threshold (1 GiB).
};

/**
 * @brief Unified host-side SDK wrapper shared by capture applications and `ego-cli`.
 * @note Thread-safe for stream statistics queries; delegates device I/O to the injected IEgoSdkBackend.
 */
class EgoSdk {
public:
    /**
     * @brief Construct an EgoSdk wrapper over the given hardware or mock backend.
     * @param backend Backend instance; defaults to production createOrbbecSdkBackend().
     * @note If @p backend is null, falls back to createOrbbecSdkBackend().
     */
    explicit EgoSdk(std::shared_ptr<IEgoSdkBackend> backend = createOrbbecSdkBackend());

    /**
     * @brief Destroy the EgoSdk instance and release any held exclusive device locks.
     */
    ~EgoSdk();

    /**
     * @brief Return the compiled Debian/CMake SDK package version string.
     * @return Package version string matching debian/changelog (e.g. "2.9.0-4").
     */
    std::string sdkPackageVersion() const;

    /**
     * @brief Return the underlying runtime OrbbecSDK version reported by the backend.
     * @return Upstream runtime version string (e.g. "2.9.0").
     */
    std::string sdkRuntimeVersion() const;

    /**
     * @brief Return the active backend name ("orbbec" or "mock").
     * @return Backend identifier string.
     */
    std::string backendName() const;

    /**
     * @brief Enumerate connected devices through the active backend.
     * @param filter_ego_only When true, returns only EGO target devices and EGO recovery devices.
     * @return Result containing discovered DeviceDescriptor entries, or backend error code.
     * @note Performs USB bus enumeration I/O via the backend.
     */
    Result<std::vector<DeviceDescriptor>> enumerateDevices(bool filter_ego_only = false);

    /**
     * @brief Resolve a single target EGO device by optional USB topology path or UID.
     * @param topology_selector Optional USB topology path/UID; empty selects the sole EGO device.
     * @param include_recovery When true, SigmaStar recovery devices are eligible targets.
     * @return Result with the selected DeviceDescriptor, or DeviceNotFound / InvalidArgument
     *         (when multiple EGO devices exist without a selector) / PermissionDenied.
     * @note Performs USB enumeration via enumerateDevices().
     */
    Result<DeviceDescriptor> resolveTargetDevice(const std::string& topology_selector = "",
                                                 bool include_recovery = false);

    /**
     * @brief Query current device work state, error bitmask, and inferred LED light-language.
     * @param topology_uid Target device USB topology path or UID.
     * @return Result containing EgoStateReport, or backend error code.
     * @note Performs device control I/O.
     */
    Result<EgoStateReport> queryState(const std::string& topology_uid);

    /**
     * @brief Subscribe to device state transitions including physical 2-in-1 button events.
     * @param topology_uid Target device USB topology path or UID.
     * @param cb Callback invoked on state updates.
     * @return Status::Ok on success, or backend error status.
     * @note Side effects: registers an active state callback on the backend.
     */
    Status subscribeState(const std::string& topology_uid, EgoStateCallback cb);

    /**
     * @brief Start recording coordinated with the physical 2-in-1 button state machine.
     * @param topology_uid Target device USB topology path or UID.
     * @param dest Destination storage medium (SdCard or Host).
     * @return Status::Ok on success, or error status if device state or storage rejects start.
     * @note Side effects: starts device-side recording and updates LED state.
     */
    Status startRecording(const std::string& topology_uid, StorageLocation dest);

    /**
     * @brief Stop an active recording session safely.
     * @param topology_uid Target device USB topology path or UID.
     * @return Status::Ok on success, or backend error status.
     * @note Side effects: stops recording and flushes active session data.
     */
    Status stopRecording(const std::string& topology_uid);

    /**
     * @brief Query raw TF card status from the target device.
     * @param topology_uid Target device USB topology path or UID.
     * @return Result containing TfCardStatus, or backend error code.
     * @note Performs device control I/O.
     */
    Result<TfCardStatus> queryTfCard(const std::string& topology_uid);

    /**
     * @brief Evaluate TF card compliance, low-space warning, and safe-stop thresholds.
     * @param status Current TF card status reported by queryTfCard().
     * @param policy Compliance and free-space thresholds (defaults to TfCardPolicy{}).
     * @return TfCardComplianceResult detailing compliance flags and diagnostic reasons.
     * @note Pure function with no I/O or state side effects.
     */
    TfCardComplianceResult evaluateTfCardCompliance(const TfCardStatus& status,
                                                    const TfCardPolicy& policy = TfCardPolicy{}) const;

    /**
     * @brief Assess USB link bandwidth against requested recording settings and plan degradation.
     * @param dev Target device descriptor containing detected USB link speed.
     * @param requested Desired RecordingConfig.
     * @param policy Bandwidth budget and fallback profile (defaults to DegradationPolicy{}).
     * @return BandwidthAssessment containing estimated Mbps, degradation flag, warnings, and effective config.
     * @note Pure function with no I/O or state side effects.
     */
    BandwidthAssessment assessUsb2Bandwidth(const DeviceDescriptor& dev,
                                            const RecordingConfig& requested,
                                            const DegradationPolicy& policy = DegradationPolicy{}) const;

    /**
     * @brief Apply a partial recording configuration patch with mandatory readback verification.
     * @param topology_uid Target device USB topology path or UID.
     * @param patch Partial field updates; unset optional fields retain the device's current values.
     * @return Result containing verified RecordingConfig, or ErrorCode::StorageSwitchForbidden
     *         (if storage location changes during recording) / ErrorCode::ConfigReadbackMismatch.
     * @note Side effects: writes configuration registers to the device and performs readback I/O.
     */
    Result<RecordingConfig> applyRecordingConfig(const std::string& topology_uid,
                                                 const RecordingConfigPatch& patch);

    /**
     * @brief Read current recording configuration from the target device.
     * @param topology_uid Target device USB topology path or UID.
     * @return Result containing RecordingConfig, or backend error code.
     * @note Performs read-only device control I/O.
     */
    Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid);

    /**
     * @brief Start zero-copy multi-stream capture with device timestamp passthrough and statistics tracking.
     * @param topology_uid Target device USB topology path or UID.
     * @param cfg Stream and recording configuration.
     * @param consumer_cb Consumer callback invoked per frame without copying payload buffers.
     * @return Status::Ok on success, or backend error status.
     * @note Side effects: resets internal per-stream counters and starts SDK streaming endpoints.
     */
    Status startStreams(const std::string& topology_uid,
                        const RecordingConfig& cfg,
                        FrameCallback consumer_cb);

    /**
     * @brief Stop active multi-stream capture on the target device.
     * @param topology_uid Target device USB topology path or UID.
     * @return Status::Ok on success, or backend error status.
     * @note Side effects: stops SDK streaming endpoints.
     */
    Status stopStreams(const std::string& topology_uid);

    /**
     * @brief Retrieve accumulated drop and timestamp-monotonicity statistics for a stream.
     * @param type Stream type to query.
     * @return Copy of StreamStats (zero-initialized if no frames have been observed yet).
     * @note Thread-safe; acquires internal statistics mutex.
     */
    StreamStats getStreamStats(StreamType type) const;

    /**
     * @brief Determine whether observed FPS has fallen below the acceptable warning ratio.
     * @param type Stream type to check.
     * @param target_fps Configured target frame rate in FPS.
     * @param warn_ratio Minimum acceptable ratio of observed to target FPS (default 0.90).
     * @return True if frames have been observed and FPS is below @p target_fps * @p warn_ratio.
     * @note Thread-safe; reads internal stream statistics.
     */
    bool isFpsInsufficient(StreamType type, uint32_t target_fps, double warn_ratio = 0.90) const;

    /**
     * @brief Read raw camera alignment calibration YAML from device flash.
     * @param topology_uid Target device USB topology path or UID.
     * @return Result containing YAML text, or backend error code.
     * @note Performs read-only device flash I/O.
     */
    Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid);

    /**
     * @brief Read raw IMU calibration YAML from device flash.
     * @param topology_uid Target device USB topology path or UID.
     * @return Result containing YAML text, or backend error code.
     * @note Performs read-only device flash I/O.
     */
    Result<std::string> readImuCalibrationYaml(const std::string& topology_uid);

    /**
     * @brief Access the underlying backend instance.
     * @return Shared pointer to the active IEgoSdkBackend.
     */
    std::shared_ptr<IEgoSdkBackend> backend() const { return backend_; }

private:
    struct ActiveLockTable;
    Status acquireUsageLock(const std::string& topology_uid, bool for_stream, const char* owner_tag);
    void releaseUsageLock(const std::string& topology_uid, bool for_stream);

    std::shared_ptr<IEgoSdkBackend> backend_;
    mutable std::mutex stats_mutex_;
    std::unordered_map<int, StreamStats> stream_stats_;
    std::unique_ptr<ActiveLockTable> lock_table_;
};

/**
 * @brief Simulated device entry managed by MockSdkBackend for offline/amd64 execution.
 */
struct MockDeviceEntry {
    DeviceDescriptor desc;   ///< Simulated USB descriptor and identity fields.
    EgoStateReport state;    ///< Simulated work state and LED status.
    TfCardStatus tf_card;    ///< Simulated TF card status.
    RecordingConfig config;  ///< Simulated recording configuration.
    std::string camera_calib_yaml = "camera_model: pinhole\nwidth: 1600\nheight: 1300\n"; ///< Mock camera YAML.
    std::string imu_calib_yaml = "imu_rate_hz: 200\naxes: 9\n"; ///< Mock IMU YAML.
    bool protocol_unsupported = false; ///< When true, simulates ErrorCode::ProtocolUnsupported.
    bool readback_mismatch = false;    ///< When true, simulates configuration readback mismatch.
    int fail_ota_stage = -1;           ///< -1 = succeed; 0..4 = fail at corresponding OtaStage.
    bool rollback_succeeds = true;     ///< Controls whether simulated rollback succeeds.
};

/**
 * @brief Hardware-free in-memory IEgoSdkBackend implementation used on amd64 hosts.
 * @note All public methods are thread-safe via an internal mutex.
 */
class MockSdkBackend : public IEgoSdkBackend {
public:
    MockSdkBackend() = default;

    /**
     * @brief Replace the full list of simulated devices.
     * @param devices Vector of MockDeviceEntry descriptors.
     * @note Automatically classifies DeviceKind from VID/PID when left Unknown.
     */
    void setDevices(std::vector<MockDeviceEntry> devices);

    /**
     * @brief Append a single simulated device entry.
     * @param device Simulated device entry to add.
     */
    void addDevice(MockDeviceEntry device);

    /**
     * @brief Remove all simulated devices from the backend.
     */
    void clearDevices();

    /**
     * @brief Override the reported simulated runtime SDK version string.
     * @param version Version string returned by sdkRuntimeVersion().
     */
    void setRuntimeVersion(std::string version);

    /**
     * @brief Inject a zero-copy frame directly into the active stream callback.
     * @param frame FrameView forwarded to the registered FrameCallback.
     * @note No-op if no stream callback is currently registered.
     */
    void emitFrame(const FrameView& frame);

    /**
     * @brief Simulate pressing the physical 2-in-1 button to toggle recording state.
     * @param topology_uid Target simulated device topology UID.
     * @return Status::Ok if toggled, or ErrorCode::DeviceNotFound.
     * @note Side effects: updates simulated state and invokes any subscribed EgoStateCallback.
     */
    Status simulatePhysicalButtonToggle(const std::string& topology_uid);

    /**
     * @brief Return the total number of flashFirmware() invocations.
     * @return Atomic call count.
     */
    int flashCallCount() const { return flash_calls_.load(); }

    /**
     * @brief Return the total number of rollbackFirmware() invocations.
     * @return Atomic call count.
     */
    int rollbackCallCount() const { return rollback_calls_.load(); }

    std::string backendName() const override { return "mock"; }
    std::string sdkRuntimeVersion() const override { return runtime_version_; }

    Result<std::vector<DeviceDescriptor>> enumerateDevices() override;
    Result<EgoStateReport> queryState(const std::string& topology_uid) override;
    Status subscribeState(const std::string& topology_uid, EgoStateCallback cb) override;
    Result<TfCardStatus> queryTfCard(const std::string& topology_uid) override;
    Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid) override;
    Status writeRecordingConfig(const std::string& topology_uid, const RecordingConfig& cfg) override;
    Status startRecording(const std::string& topology_uid, StorageLocation dest) override;
    Status stopRecording(const std::string& topology_uid) override;
    Status startStreams(const std::string& topology_uid,
                        const RecordingConfig& cfg,
                        FrameCallback cb) override;
    Status stopStreams(const std::string& topology_uid) override;
    Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid) override;
    Result<std::string> readImuCalibrationYaml(const std::string& topology_uid) override;
    Status flashFirmware(const std::string& topology_uid,
                         const std::string& image_path,
                         bool recovery_mode,
                         OtaProgressCallback progress_cb) override;
    Status rollbackFirmware(const std::string& topology_uid,
                            const std::string& previous_version) override;

private:
    MockDeviceEntry* findDeviceLocked(const std::string& topology_uid);

#ifndef ROBOPARTY_EGO_UPSTREAM_SDK_VERSION
#define ROBOPARTY_EGO_UPSTREAM_SDK_VERSION "2.9.0"
#endif

    mutable std::mutex mutex_;
    std::vector<MockDeviceEntry> devices_;
    std::string runtime_version_ = ROBOPARTY_EGO_UPSTREAM_SDK_VERSION;
    FrameCallback active_frame_cb_;
    std::unordered_map<std::string, EgoStateCallback> state_cbs_;
    std::atomic<int> flash_calls_{0};
    std::atomic<int> rollback_calls_{0};
};

} // namespace roboparty::ego
