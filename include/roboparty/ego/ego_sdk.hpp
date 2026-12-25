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

struct StreamStats {
    uint64_t frames_received = 0;
    uint64_t frames_dropped = 0;
    uint64_t last_device_timestamp_us = 0;
    uint64_t non_monotonic_count = 0;
    double observed_fps = 0.0;
};

struct DegradationPolicy {
    double usb2_budget_mbps = 320.0;        // Configurable pending EGO-SW-07
    double fps_warning_ratio = 0.90;        // Warn if observed FPS < 90% of target
    uint32_t fallback_width = 1280;
    uint32_t fallback_height = 800;
    uint32_t fallback_fps = 20;
};

struct TfCardPolicy {
    double min_sustained_write_mbps = 50.0; // Section 3: >= 50 MB/s
    uint64_t low_space_warn_bytes = 2ULL * 1024ULL * 1024ULL * 1024ULL; // 2 GiB warning
    uint64_t safe_stop_bytes = 1ULL * 1024ULL * 1024ULL * 1024ULL;      // 1 GiB safe finalization
};

// Unified host-side SDK wrapper shared by capture programs and ego-cli (RL-27).
class EgoSdk {
public:
    explicit EgoSdk(std::shared_ptr<IEgoSdkBackend> backend = createOrbbecSdkBackend());

    std::string sdkPackageVersion() const;
    std::string sdkRuntimeVersion() const;
    std::string backendName() const;

    // Shared device enumeration interface (REQ-EGO-SW-ENUM-04 / RL-05 / RL-27).
    // Returns all discovered devices; filter_ego_only=true returns only EGO & EGO recovery devices.
    Result<std::vector<DeviceDescriptor>> enumerateDevices(bool filter_ego_only = false);

    // Select a single target EGO device by optional USB topology path/UID.
    // Fails cleanly when multiple EGOs exist and no topology selector was given.
    Result<DeviceDescriptor> resolveTargetDevice(const std::string& topology_selector = "",
                                                 bool include_recovery = false);

    // Query device state & LED light-language (RL-07).
    Result<EgoStateReport> queryState(const std::string& topology_uid);
    Status subscribeState(const std::string& topology_uid, EgoStateCallback cb);

    // Coordinate software start/stop with physical 2-in-1 button (RL-07).
    Status startRecording(const std::string& topology_uid, StorageLocation dest);
    Status stopRecording(const std::string& topology_uid);

    // Evaluate TF card compliance and low-space safe finalization (RL-06).
    Result<TfCardStatus> queryTfCard(const std::string& topology_uid);
    TfCardComplianceResult evaluateTfCardCompliance(const TfCardStatus& status,
                                                    const TfCardPolicy& policy = TfCardPolicy{}) const;

    // USB 2.0 bandwidth assessment & degradation planning (RL-04).
    BandwidthAssessment assessUsb2Bandwidth(const DeviceDescriptor& dev,
                                            const RecordingConfig& requested,
                                            const DegradationPolicy& policy = DegradationPolicy{}) const;

    // Apply capture configuration with:
    //  - Patch semantics (unmodified fields keep device's previous values)
    //  - Immediate rejection if storage location change is attempted during recording (RL-22)
    //  - Mandatory readback verification (RL-22)
    Result<RecordingConfig> applyRecordingConfig(const std::string& topology_uid,
                                                 const RecordingConfigPatch& patch);
    Result<RecordingConfig> readRecordingConfig(const std::string& topology_uid);

    // Zero-copy multi-stream start/stop with device timestamp passthrough (RL-10 / RL-20).
    Status startStreams(const std::string& topology_uid,
                        const RecordingConfig& cfg,
                        FrameCallback consumer_cb);
    Status stopStreams(const std::string& topology_uid);

    // Per-stream drop & monotonicity diagnostics.
    StreamStats getStreamStats(StreamType type) const;
    bool isFpsInsufficient(StreamType type, uint32_t target_fps, double warn_ratio = 0.90) const;

    // Calibration passthrough (camera / IMU YAML).
    Result<std::string> readCameraCalibrationYaml(const std::string& topology_uid);
    Result<std::string> readImuCalibrationYaml(const std::string& topology_uid);

    std::shared_ptr<IEgoSdkBackend> backend() const { return backend_; }

private:
    std::shared_ptr<IEgoSdkBackend> backend_;
    mutable std::mutex stats_mutex_;
    std::unordered_map<int, StreamStats> stream_stats_;
};

// Mock backend factory & state controller for hardware-free unit testing.
struct MockDeviceEntry {
    DeviceDescriptor desc;
    EgoStateReport state;
    TfCardStatus tf_card;
    RecordingConfig config;
    std::string camera_calib_yaml = "camera_model: pinhole\nwidth: 1600\nheight: 1300\n";
    std::string imu_calib_yaml = "imu_rate_hz: 200\naxes: 9\n";
    bool protocol_unsupported = false;
    bool readback_mismatch = false;
    int fail_ota_stage = -1; // -1 = succeed; 0..4 = fail at corresponding OtaStage
    bool rollback_succeeds = true;
};

class MockSdkBackend : public IEgoSdkBackend {
public:
    MockSdkBackend() = default;

    void setDevices(std::vector<MockDeviceEntry> devices);
    void addDevice(MockDeviceEntry device);
    void clearDevices();
    void setRuntimeVersion(std::string version);

    // Inject a zero-copy frame directly to the active stream callback for testing RL-10 / RL-20.
    void emitFrame(const FrameView& frame);

    // Simulate physical 2-in-1 button toggling recording state (RL-07).
    Status simulatePhysicalButtonToggle(const std::string& topology_uid);

    int flashCallCount() const { return flash_calls_.load(); }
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
