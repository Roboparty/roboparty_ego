#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/mcap_meta.hpp"
#include "roboparty/ego/ota_manager.hpp"
#include "roboparty/ego/types.hpp"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace roboparty::ego;

int g_failures = 0;

void check(bool cond, const std::string& expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
        ++g_failures;
    }
}

#define EXPECT_TRUE(x) check(static_cast<bool>(x), #x, __LINE__)
#define EXPECT_EQ(a, b) check((a) == (b), std::string(#a) + " == " + #b, __LINE__)

struct TempDirGuard {
    std::filesystem::path path;
    explicit TempDirGuard(const std::string& tag) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("roboparty_ego_test_" + tag + "_" + std::to_string(stamp));
        std::filesystem::create_directories(path);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void writeBinaryFile(const std::filesystem::path& p, const std::vector<uint8_t>& data) {
    std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        throw std::runtime_error("Failed to open test file for write: " + p.string());
    }
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
}

std::string readTextFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    std::ostringstream ss;
    ss << ifs.rdbuf();
    return ss.str();
}

MockDeviceEntry makeEgoDevice(const std::string& topo, const std::string& sn, const std::string& fw = "1.2.0") {
    MockDeviceEntry entry;
    entry.desc.uid = topo;
    entry.desc.usb_topology_path = topo;
    entry.desc.serial_number = sn;
    entry.desc.model = "RPE1-2";
    entry.desc.firmware_version = fw;
    entry.desc.vid = 0x2bc5;
    entry.desc.pid = 0x1201;
    entry.desc.kind = DeviceKind::Ego;
    entry.desc.usb_speed = UsbSpeed::High_480Mbps;
    entry.desc.accessible = true;

    entry.state.work_state = EgoWorkState::Ready;
    entry.tf_card.inserted = true;
    entry.tf_card.is_micro_sdxc = true;
    entry.tf_card.filesystem = "exfat";
    entry.tf_card.sustained_write_mbps = 65.0;
    entry.tf_card.total_bytes = 64ULL * 1024ULL * 1024ULL * 1024ULL;
    entry.tf_card.free_bytes = 32ULL * 1024ULL * 1024ULL * 1024ULL;
    return entry;
}

struct CliRunResult {
    int exit_code = -1;
    std::string output;
};

#ifdef ROBOPARTY_EGO_CLI_BIN
CliRunResult runCli(const std::string& args, const std::string& mock_scenario) {
    CliRunResult res;
#ifdef _WIN32
    if (!mock_scenario.empty()) {
        _putenv_s("ROBOPARTY_EGO_MOCK_SCENARIO", mock_scenario.c_str());
    } else {
        _putenv_s("ROBOPARTY_EGO_MOCK_SCENARIO", "");
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        return res;
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi{};
    std::string cmdline = std::string("\"") + ROBOPARTY_EGO_CLI_BIN + "\" " + args;
    std::vector<char> cmd_buf(cmdline.begin(), cmdline.end());
    cmd_buf.push_back('\0');

    const BOOL ok = CreateProcessA(nullptr, cmd_buf.data(), nullptr, nullptr, TRUE,
                                   0, nullptr, nullptr, &si, &pi);
    CloseHandle(write_pipe);
    if (!ok) {
        CloseHandle(read_pipe);
        return res;
    }

    char buffer[512];
    DWORD bytes_read = 0;
    while (ReadFile(read_pipe, buffer, sizeof(buffer), &bytes_read, nullptr) && bytes_read > 0) {
        res.output.append(buffer, bytes_read);
    }
    CloseHandle(read_pipe);

    WaitForSingleObject(pi.hProcess, 15000);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    res.exit_code = static_cast<int>(exit_code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
#else
    if (!mock_scenario.empty()) {
        setenv("ROBOPARTY_EGO_MOCK_SCENARIO", mock_scenario.c_str(), 1);
    } else {
        unsetenv("ROBOPARTY_EGO_MOCK_SCENARIO");
    }
    const std::string cmd = std::string("\"") + ROBOPARTY_EGO_CLI_BIN + "\" " + args + " 2>&1";
    FILE* pipe = ::popen(cmd.c_str(), "r");
    if (!pipe) {
        return res;
    }
    char buffer[512];
    while (std::fgets(buffer, sizeof(buffer), pipe) != nullptr) {
        res.output += buffer;
    }
    const int status = ::pclose(pipe);
    if (WIFEXITED(status)) {
        res.exit_code = WEXITSTATUS(status);
    }
#endif
    return res;
}
#endif

void testTypesAndExitCodes() {
    EXPECT_EQ(classifyUsbIds(0x2bc5, 0x1201), DeviceKind::Ego);
    EXPECT_EQ(classifyUsbIds(0x2bc5, 0x1202), DeviceKind::Umi);
    EXPECT_EQ(classifyUsbIds(0x2bc5, 0x1203), DeviceKind::WristCam);
    EXPECT_EQ(classifyUsbIds(0x2bc5, 0x1204), DeviceKind::EgoPro);
    EXPECT_EQ(classifyUsbIds(0x2bc5, 0x1211), DeviceKind::EgoPro);
    EXPECT_EQ(classifyUsbIds(0x1b20, 0x0300), DeviceKind::RecoveryRom);
    EXPECT_EQ(classifyUsbIds(0x1b20, 0x0301), DeviceKind::RecoveryUboot);

    EXPECT_TRUE(isEgoTargetKind(DeviceKind::Ego));
    EXPECT_TRUE(isEgoTargetKind(DeviceKind::RecoveryRom));
    EXPECT_TRUE(!isEgoTargetKind(DeviceKind::WristCam));
    EXPECT_TRUE(!isEgoTargetKind(DeviceKind::Umi));

    EXPECT_EQ(inferLedState(EgoWorkState::Ready, false), EgoLedState::Ready);
    EXPECT_EQ(inferLedState(EgoWorkState::Recording, false), EgoLedState::Recording);
    EXPECT_EQ(inferLedState(EgoWorkState::RecordSaved, false), EgoLedState::StoppedOrSaved);
    EXPECT_EQ(inferLedState(EgoWorkState::Ready, true), EgoLedState::RecoveryYellow);
    EXPECT_EQ(inferLedState(EgoWorkState::Fault, false), EgoLedState::Fault);

    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::Ok)), 0);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::DeviceBusy)), 1);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::ChecksumMismatch)), 1);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::InvalidArgument)), 2);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::DeviceNotFound)), 3);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::PermissionDenied)), 4);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::ModelMismatch)), 5);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::CrossFlashRejected)), 5);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::DowngradeNotAllowed)), 5);
    EXPECT_EQ(static_cast<int>(toExitCode(ErrorCode::SdkVersionMismatch)), 5);

    const SemVer v1 = SemVer::parse("v1.2.0");
    const SemVer v2 = SemVer::parse("1.3.0-1");
    EXPECT_TRUE(v1.valid && v2.valid);
    EXPECT_TRUE(v1 < v2);
    EXPECT_TRUE(v2 > v1);
    EXPECT_TRUE(SemVer::parse("2.9.0-1") == SemVer::parse("2.9.0"));

    // 4-part Orbbec firmware version comparison (e.g. Ego_v1.2.11.04_update.bin vs 1.2.11.02 / 1.2.4 / 1.1.12).
    const SemVer v1112 = SemVer::parse("1.1.12");
    const SemVer v122 = SemVer::parse("1.2.2");
    const SemVer v124 = SemVer::parse("1.2.4");
    const SemVer v121102 = SemVer::parse("1.2.11.02");
    const SemVer v121104 = SemVer::parse("1.2.11.04");
    EXPECT_TRUE(v1112.valid && v122.valid && v124.valid && v121102.valid && v121104.valid);
    EXPECT_TRUE(v1112 < v122);
    EXPECT_TRUE(v122 < v124);
    EXPECT_TRUE(v124 < v121102);
    EXPECT_TRUE(v121102 < v121104);
    EXPECT_EQ(v121104.build, 4);
}

void testMultiDeviceTopologyAndPermissions() {
    auto mock = std::make_shared<MockSdkBackend>();
    mock->addDevice(makeEgoDevice("usb-1-2.1", "EGO-SN-001", "1.2.0"));
    mock->addDevice(makeEgoDevice("usb-1-2.2", "EGO-SN-002", "1.2.1"));

    MockDeviceEntry wrist;
    wrist.desc.uid = "usb-1-2.3";
    wrist.desc.usb_topology_path = "usb-1-2.3";
    wrist.desc.serial_number = "WRIST-001";
    wrist.desc.model = "WristCam";
    wrist.desc.vid = 0x2bc5;
    wrist.desc.pid = 0x1203;
    mock->addDevice(wrist);

    EgoSdk sdk(mock);

    auto all = sdk.enumerateDevices(false);
    EXPECT_TRUE(all.ok());
    EXPECT_EQ(all.value.size(), static_cast<size_t>(3));

    auto ego_only = sdk.enumerateDevices(true);
    EXPECT_TRUE(ego_only.ok());
    EXPECT_EQ(ego_only.value.size(), static_cast<size_t>(2));

    // RL-05: ambiguous without topology selector must fail cleanly.
    auto ambig = sdk.resolveTargetDevice("");
    EXPECT_TRUE(!ambig.ok());
    EXPECT_EQ(ambig.code, ErrorCode::InvalidArgument);

    auto d1 = sdk.resolveTargetDevice("usb-1-2.1");
    auto d2 = sdk.resolveTargetDevice("usb-1-2.2");
    EXPECT_TRUE(d1.ok() && d2.ok());
    EXPECT_EQ(d1.value.serial_number, std::string("EGO-SN-001"));
    EXPECT_EQ(d2.value.serial_number, std::string("EGO-SN-002"));

    // Selecting WristCam topology must be rejected as ModelMismatch.
    auto wrong_dev = sdk.resolveTargetDevice("usb-1-2.3");
    EXPECT_TRUE(!wrong_dev.ok());
    EXPECT_EQ(wrong_dev.code, ErrorCode::ModelMismatch);

    // Permission denied device must map to PermissionDenied (exit code 4).
    mock->clearDevices();
    auto no_perm = makeEgoDevice("usb-1-2.1", "EGO-SN-PERM", "1.2.0");
    no_perm.desc.accessible = false;
    no_perm.desc.access_error = ErrorCode::PermissionDenied;
    mock->addDevice(no_perm);

    auto perm_res = sdk.resolveTargetDevice("");
    EXPECT_TRUE(!perm_res.ok());
    EXPECT_EQ(perm_res.code, ErrorCode::PermissionDenied);
}

void testPhysicalButtonAndSoftwareCoordination() {
    auto mock = std::make_shared<MockSdkBackend>();
    mock->addDevice(makeEgoDevice("usb-1-2.1", "EGO-BTN-001"));
    EgoSdk sdk(mock);

    std::vector<EgoWorkState> observed_states;
    EXPECT_TRUE(sdk.subscribeState("usb-1-2.1", [&](const EgoStateReport& rep) {
        observed_states.push_back(rep.work_state);
    }).ok());

    // Physical button starts recording (RL-07).
    EXPECT_TRUE(mock->simulatePhysicalButtonToggle("usb-1-2.1").ok());
    auto st = sdk.queryState("usb-1-2.1");
    EXPECT_TRUE(st.ok());
    EXPECT_EQ(st.value.work_state, EgoWorkState::Recording);
    EXPECT_EQ(st.value.ledState(), EgoLedState::Recording);
    EXPECT_TRUE(st.value.triggered_by_physical_button);

    // Software startRecording on same storage destination does not conflict.
    EXPECT_TRUE(sdk.startRecording("usb-1-2.1", StorageLocation::SdCard).ok());

    // Software stopRecording cleanly stops and saves.
    EXPECT_TRUE(sdk.stopRecording("usb-1-2.1").ok());
    st = sdk.queryState("usb-1-2.1");
    EXPECT_TRUE(st.ok());
    EXPECT_EQ(st.value.work_state, EgoWorkState::RecordSaved);
    EXPECT_EQ(st.value.ledState(), EgoLedState::StoppedOrSaved);

    // Second software stopRecording is idempotent.
    EXPECT_TRUE(sdk.stopRecording("usb-1-2.1").ok());
    EXPECT_EQ(observed_states.size(), static_cast<size_t>(2));
}

void testZeroCopyStreamsAndDeviceTimestamps() {
    auto mock = std::make_shared<MockSdkBackend>();
    mock->addDevice(makeEgoDevice("usb-1-2.1", "EGO-STR-001"));
    EgoSdk sdk(mock);

    auto raw_buf = std::make_shared<std::vector<uint8_t>>(static_cast<size_t>(1024), static_cast<uint8_t>(0xAB));
    const uint8_t* received_ptr = nullptr;
    uint64_t received_ts = 0;

    RecordingConfig cfg;
    EXPECT_TRUE(sdk.startStreams("usb-1-2.1", cfg, [&](const FrameView& fv) {
        received_ptr = fv.data;
        received_ts = fv.device_timestamp_us;
    }).ok());

    // Emit 4 video frames at ~20 fps (50,000 us spacing) with sequence gap (1, 2, 4, 5 -> 1 dropped).
    const uint64_t seqs[4] = {1, 2, 4, 5};
    const uint64_t tss[4] = {1000000ULL, 1050000ULL, 1100000ULL, 1150000ULL};
    for (int i = 0; i < 4; ++i) {
        FrameView fv;
        fv.stream_type = StreamType::VideoLeft;
        fv.sequence = seqs[i];
        fv.device_timestamp_us = tss[i];
        fv.width = 1600;
        fv.height = 1300;
        fv.data = raw_buf->data();
        fv.size_bytes = raw_buf->size();
        fv.owner = raw_buf;
        mock->emitFrame(fv);

        // RL-10 zero-copy exact pointer identity & RL-20 exact device timestamp passthrough.
        EXPECT_EQ(received_ptr, raw_buf->data());
        EXPECT_EQ(received_ts, tss[i]);
    }

    // Emit paired IMU frames (ACCEL + GYRO sharing timestamp) followed by a non-monotonic regression.
    FrameView imu1;
    imu1.stream_type = StreamType::Imu;
    imu1.sequence = 10;
    imu1.device_timestamp_us = 2000000ULL;
    imu1.data = raw_buf->data();
    imu1.size_bytes = 64;
    mock->emitFrame(imu1);

    FrameView imu1_pair = imu1;
    imu1_pair.sequence = 10;
    imu1_pair.device_timestamp_us = 2000000ULL; // Equal timestamp for paired ACCEL/GYRO is valid.
    mock->emitFrame(imu1_pair);

    FrameView imu2 = imu1;
    imu2.sequence = 11;
    imu2.device_timestamp_us = 1999000ULL; // Regression!
    mock->emitFrame(imu2);

    const StreamStats vstats = sdk.getStreamStats(StreamType::VideoLeft);
    EXPECT_EQ(vstats.frames_received, static_cast<uint64_t>(4));
    EXPECT_EQ(vstats.frames_dropped, static_cast<uint64_t>(1));
    EXPECT_EQ(vstats.non_monotonic_count, static_cast<uint64_t>(0));
    EXPECT_TRUE(vstats.observed_fps > 19.0 && vstats.observed_fps < 21.0);
    // Target 30fps with 90% threshold (27fps) -> 20fps MUST flag insufficient FPS (RL-04).
    EXPECT_TRUE(sdk.isFpsInsufficient(StreamType::VideoLeft, 30, 0.90));
    EXPECT_TRUE(!sdk.isFpsInsufficient(StreamType::VideoLeft, 20, 0.90));

    const StreamStats istats = sdk.getStreamStats(StreamType::Imu);
    EXPECT_EQ(istats.non_monotonic_count, static_cast<uint64_t>(1));

    EXPECT_TRUE(sdk.stopStreams("usb-1-2.1").ok());
}

void testBandwidthDegradationAndTfCompliance() {
    auto mock = std::make_shared<MockSdkBackend>();
    EgoSdk sdk(mock);

    DeviceDescriptor dev;
    dev.usb_speed = UsbSpeed::High_480Mbps;

    // Default 1600x1300@30fps fits USB 2.0 320 Mbps budget.
    RecordingConfig normal_cfg;
    const BandwidthAssessment ok_bw = sdk.assessUsb2Bandwidth(dev, normal_cfg);
    EXPECT_TRUE(!ok_bw.degraded);
    EXPECT_TRUE(!ok_bw.fps_warning);
    EXPECT_EQ(ok_bw.effective_config.video_width, static_cast<uint32_t>(1600));
    EXPECT_EQ(ok_bw.effective_config.video_fps, static_cast<uint32_t>(30));

    // 1600x1300@60fps exceeds USB 2.0 baseline & budget -> degrades to fallback 1280x800@20fps (RL-04).
    RecordingConfig over_cfg;
    over_cfg.video_fps = 60;
    const BandwidthAssessment deg_bw = sdk.assessUsb2Bandwidth(dev, over_cfg);
    EXPECT_TRUE(deg_bw.degraded);
    EXPECT_TRUE(deg_bw.fps_warning);
    EXPECT_EQ(deg_bw.effective_config.video_width, static_cast<uint32_t>(1280));
    EXPECT_EQ(deg_bw.effective_config.video_height, static_cast<uint32_t>(800));
    EXPECT_EQ(deg_bw.effective_config.video_fps, static_cast<uint32_t>(20));
    EXPECT_TRUE(!deg_bw.warnings.empty());

    // TF card compliance checks (RL-06).
    TfCardStatus good_tf;
    good_tf.inserted = true;
    good_tf.is_micro_sdxc = true;
    good_tf.filesystem = "exFAT";
    good_tf.sustained_write_mbps = 60.0;
    good_tf.free_bytes = 10ULL * 1024ULL * 1024ULL * 1024ULL;
    const auto r_good = sdk.evaluateTfCardCompliance(good_tf);
    EXPECT_TRUE(r_good.compliant);
    EXPECT_TRUE(!r_good.low_space_warning);
    EXPECT_TRUE(!r_good.requires_safe_stop);

    TfCardStatus bad_tf = good_tf;
    bad_tf.filesystem = "fat32";
    bad_tf.sustained_write_mbps = 25.0;
    bad_tf.free_bytes = 512ULL * 1024ULL * 1024ULL;
    const auto r_bad = sdk.evaluateTfCardCompliance(bad_tf);
    EXPECT_TRUE(!r_bad.compliant);
    EXPECT_TRUE(r_bad.low_space_warning);
    EXPECT_TRUE(r_bad.requires_safe_stop);
    EXPECT_TRUE(r_bad.reasons.size() >= 3);

    // Real OrbbecSDK OBTFCardCapacity does not report sustained write speed;
    // unmeasured write speed must not falsely fail an otherwise compliant exFAT microSDXC card.
    TfCardStatus unmeasured_tf = good_tf;
    unmeasured_tf.sustained_write_mbps = 0.0;
    unmeasured_tf.write_speed_measured = false;
    const auto r_unmeasured = sdk.evaluateTfCardCompliance(unmeasured_tf);
    EXPECT_TRUE(r_unmeasured.compliant);
    EXPECT_TRUE(!r_unmeasured.low_space_warning);

    // Measured 0 MB/s write speed still fails compliance.
    TfCardStatus zero_speed_tf = good_tf;
    zero_speed_tf.sustained_write_mbps = 0.0;
    zero_speed_tf.write_speed_measured = true;
    EXPECT_TRUE(!sdk.evaluateTfCardCompliance(zero_speed_tf).compliant);
}

void testRecordingConfigPatchAndStorageSwitchLock() {
    auto mock = std::make_shared<MockSdkBackend>();
    auto dev = makeEgoDevice("usb-1-2.1", "EGO-CFG-001");
    dev.config.split_duration_min = 7;
    dev.config.storage_location = StorageLocation::SdCard;
    mock->addDevice(dev);

    EgoSdk sdk(mock);

    // Patch semantics: modifying only container_format preserves split_duration_min == 7.
    RecordingConfigPatch patch;
    patch.container_format = ContainerFormat::Mp4;
    auto applied = sdk.applyRecordingConfig("usb-1-2.1", patch);
    EXPECT_TRUE(applied.ok());
    EXPECT_EQ(applied.value.container_format, ContainerFormat::Mp4);
    EXPECT_EQ(applied.value.split_duration_min, static_cast<uint32_t>(7));

    // Start recording, then attempt switching storage location -> MUST reject (RL-22).
    EXPECT_TRUE(sdk.startRecording("usb-1-2.1", StorageLocation::SdCard).ok());
    RecordingConfigPatch switch_patch;
    switch_patch.storage_location = StorageLocation::Host;
    auto forbidden = sdk.applyRecordingConfig("usb-1-2.1", switch_patch);
    EXPECT_TRUE(!forbidden.ok());
    EXPECT_EQ(forbidden.code, ErrorCode::StorageSwitchForbidden);

    // Verify storage_location stayed SdCard.
    auto after = sdk.readRecordingConfig("usb-1-2.1");
    EXPECT_TRUE(after.ok());
    EXPECT_EQ(after.value.storage_location, StorageLocation::SdCard);

    // Readback mismatch simulation (RL-22).
    EXPECT_TRUE(sdk.stopRecording("usb-1-2.1").ok());
    mock->clearDevices();
    auto mismatch_dev = makeEgoDevice("usb-1-2.1", "EGO-CFG-002");
    mismatch_dev.readback_mismatch = true;
    mock->addDevice(mismatch_dev);
    auto mm_res = sdk.applyRecordingConfig("usb-1-2.1", patch);
    EXPECT_TRUE(!mm_res.ok());
    EXPECT_EQ(mm_res.code, ErrorCode::ConfigReadbackMismatch);
}

void testOtaManagerFullContract() {
    // 1. Verify RFC 1321 MD5 test vectors.
    EXPECT_EQ(computeMd5Hex(nullptr, 0), std::string("d41d8cd98f00b204e9800998ecf8427e"));
    const std::string abc = "abc";
    EXPECT_EQ(computeMd5Hex(reinterpret_cast<const uint8_t*>(abc.data()), abc.size()),
              std::string("900150983cd24fb0d6963f7d28e17f72"));
    const std::string md = "message digest";
    EXPECT_EQ(computeMd5Hex(reinterpret_cast<const uint8_t*>(md.data()), md.size()),
              std::string("f96b697d7cb7938d525a2f31aaf161d0"));

    TempDirGuard tmp("ota");
    const std::string state_dir = (tmp.path / "state").string();

    const auto ego_130_path = tmp.path / "ego_rpe1-2_1.3.0.bin";
    const auto ego_110_path = tmp.path / "ego_rpe1-2_1.1.0.bin";
    const auto corrupt_path = tmp.path / "ego_corrupt_1.3.0.bin";
    const auto wrist_path = tmp.path / "wristcam_1.3.0.bin";
    const auto umi_img_path = tmp.path / "umi_1.3.0.img";

    const auto valid_130 = buildTestEgoBinImage("RPE1-2", "1.3.0");
    writeBinaryFile(ego_130_path, valid_130);
    writeBinaryFile(ego_110_path, buildTestEgoBinImage("RPE1-2", "1.1.0"));
    writeBinaryFile(wrist_path, buildTestEgoBinImage("WristCam", "1.3.0"));
    writeBinaryFile(umi_img_path, std::vector<uint8_t>{'U', 'M', 'I', '_', 'I', 'M', 'G', 0x01});

    auto tampered = valid_130;
    tampered[0] ^= 0xFF;
    writeBinaryFile(corrupt_path, tampered);

    auto mock = std::make_shared<MockSdkBackend>();
    mock->addDevice(makeEgoDevice("usb-1-2.1", "EGO-OTA-001", "1.2.0"));
    EgoSdk sdk(mock);
    OtaManager ota(sdk);

    // 2. Corrupt MD5 rejected without flashing (RL-16).
    {
        OtaRequest r;
        r.image_path = corrupt_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::ChecksumMismatch);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }

    // 3. Cross-flash WristCam .bin and UMI .img rejected with ExitCode 5 (RL-16 / OTA-07).
    {
        OtaRequest r;
        r.image_path = wrist_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::CrossFlashRejected);
        EXPECT_EQ(static_cast<int>(toExitCode(res.code)), 5);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }
    {
        OtaRequest r;
        r.image_path = umi_img_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::CrossFlashRejected);
        EXPECT_EQ(static_cast<int>(toExitCode(res.code)), 5);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }

    // 3b. Renamed Rockchip RKFW/RKAF image with .bin extension must still be rejected as CrossFlashRejected (RL-16).
    {
        const auto fake_rkfw_bin = tmp.path / "Ego_v1.3.0_fake_rkfw.bin";
        std::vector<uint8_t> rkfw(64, 0x00);
        rkfw[0] = 'R'; rkfw[1] = 'K'; rkfw[2] = 'F'; rkfw[3] = 'W';
        writeBinaryFile(fake_rkfw_bin, rkfw);
        OtaRequest r;
        r.image_path = fake_rkfw_bin.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::CrossFlashRejected);
        EXPECT_EQ(static_cast<int>(toExitCode(res.code)), 5);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }

    // 4. Downgrade rejected by default (RL-17 / OTA-04).
    {
        OtaRequest r;
        r.image_path = ego_110_path.string();
        r.state_dir = state_dir;
        r.allow_downgrade = false;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::DowngradeNotAllowed);
        EXPECT_EQ(static_cast<int>(toExitCode(res.code)), 5);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }

    // 5. Exclusive device lock blocks concurrent OTA (RL-17 / OTA-05).
    {
        ExclusiveDeviceLock held_by_capture;
        EXPECT_TRUE(held_by_capture.acquire(state_dir, "usb-1-2.1", "capture_recorder").ok());
        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::DeviceBusy);
        EXPECT_EQ(mock->flashCallCount(), 0);
    }

    // 6. Active recording on device blocks OTA (RL-17 / T07).
    {
        EXPECT_TRUE(sdk.startRecording("usb-1-2.1", StorageLocation::SdCard).ok());
        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::DeviceBusy);
        EXPECT_EQ(mock->flashCallCount(), 0);
        EXPECT_TRUE(sdk.stopRecording("usb-1-2.1").ok());
    }

    // 7. Dry-run passes all checks without calling flashFirmware (RL-30),
    //    including real OrbbecSDK model strings ("Orbbec Ego").
    {
        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        r.dry_run = true;
        const auto res = ota.execute(r);
        EXPECT_TRUE(res.ok());
        EXPECT_TRUE(res.dry_run);
        EXPECT_EQ(res.post_firmware, std::string("1.2.0"));
        EXPECT_EQ(mock->flashCallCount(), 0);
    }
    {
        auto real_name_mock = std::make_shared<MockSdkBackend>();
        auto real_dev = makeEgoDevice("1-1.4-3", "AKFTA610023", "1.2.2");
        real_dev.desc.model = "Orbbec Ego";
        real_name_mock->addDevice(real_dev);
        EgoSdk real_sdk(real_name_mock);
        OtaManager real_ota(real_sdk);

        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        r.dry_run = true;
        const auto res = real_ota.execute(r);
        EXPECT_TRUE(res.ok());
        EXPECT_TRUE(res.dry_run);
        EXPECT_EQ(res.device_model, std::string("Orbbec Ego"));
        EXPECT_EQ(real_name_mock->flashCallCount(), 0);
    }

    // 8. Normal OTA succeeds and updates device firmware 1.2.0 -> 1.3.0.
    {
        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(res.ok());
        EXPECT_EQ(res.pre_firmware, std::string("1.2.0"));
        EXPECT_EQ(res.post_firmware, std::string("1.3.0"));
        EXPECT_EQ(mock->flashCallCount(), 1);
    }

    // 9. Authorized downgrade 1.3.0 -> 1.1.0 with --allow-downgrade succeeds.
    {
        OtaRequest r;
        r.image_path = ego_110_path.string();
        r.state_dir = state_dir;
        r.allow_downgrade = true;
        const auto res = ota.execute(r);
        EXPECT_TRUE(res.ok());
        EXPECT_EQ(res.post_firmware, std::string("1.1.0"));
    }

    // 10. Failure during Write stage triggers automatic rollback (RL-18 / T06).
    {
        mock->clearDevices();
        auto fail_dev = makeEgoDevice("usb-1-2.1", "EGO-OTA-RB", "1.2.0");
        fail_dev.fail_ota_stage = static_cast<int>(OtaStage::Write);
        mock->addDevice(fail_dev);

        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(!res.ok());
        EXPECT_EQ(res.code, ErrorCode::OtaStageWriteFailed);
        EXPECT_TRUE(res.rolled_back);
        EXPECT_EQ(res.post_firmware, std::string("1.2.0"));
        EXPECT_EQ(mock->rollbackCallCount(), 1);
    }

    // 11. Recovery mode (1b20:0300 yellow LED) re-flash brings device back to Ready (RL-18 / T06).
    {
        mock->clearDevices();
        MockDeviceEntry rec;
        rec.desc.uid = "usb-1-2.1";
        rec.desc.usb_topology_path = "usb-1-2.1";
        rec.desc.serial_number = "EGO-OTA-REC";
        rec.desc.model = "RPE1-2";
        rec.desc.firmware_version = "recovery";
        rec.desc.vid = 0x1b20;
        rec.desc.pid = 0x0300;
        rec.desc.kind = DeviceKind::RecoveryRom;
        rec.desc.in_recovery_mode = true;
        rec.state.in_recovery_mode = true;
        rec.state.work_state = EgoWorkState::RecoveryMode;
        mock->addDevice(rec);

        OtaRequest r;
        r.image_path = ego_130_path.string();
        r.state_dir = state_dir;
        const auto res = ota.execute(r);
        EXPECT_TRUE(res.ok());
        EXPECT_TRUE(res.recovery_mode_used);
        EXPECT_EQ(res.post_firmware, std::string("1.3.0"));

        auto post_st = sdk.queryState("usb-1-2.1");
        EXPECT_TRUE(post_st.ok());
        EXPECT_EQ(post_st.value.work_state, EgoWorkState::Ready);
        EXPECT_EQ(post_st.value.ledState(), EgoLedState::Ready);
    }

    // 12. ota.log rotation keeps at most 10 entries (RL-18 / OTA-06).
    {
        const std::string rot_dir = (tmp.path / "rotate_state").string();
        for (int i = 1; i <= 15; ++i) {
            OtaResult dummy;
            dummy.code = ErrorCode::Ok;
            dummy.device_sn = "SN-" + std::to_string(i);
            dummy.pre_firmware = "1.0.0";
            dummy.post_firmware = "1.0." + std::to_string(i);
            EXPECT_TRUE(OtaManager::appendAndRotateOtaLog(rot_dir, dummy, "fw.bin", "deadbeef").ok());
        }
        const auto entries = OtaManager::readOtaLogEntries(rot_dir);
        EXPECT_EQ(entries.size(), OtaManager::kMaxLogEntries);
        EXPECT_TRUE(entries.front().find("\"SN-6\"") != std::string::npos);
        EXPECT_TRUE(entries.back().find("\"SN-15\"") != std::string::npos);
    }
}

void testMcapPowerLossAndDeterministicMeta() {
    TempDirGuard tmp("mcap");

    // 1. Power-loss scenario (no finalizeSession + truncated trailing bytes -> RL-21 / T08).
    const std::string powerloss_dir = (tmp.path / "session_powerloss").string();
    RecordingMetadata meta;
    meta.session_id = "sess-001";
    meta.device_sn = "EGO-SN-001";
    meta.device_model = "RPE1-2";
    meta.firmware_version = "1.2.0";
    meta.sdk_version = "2.9.0-1";
    meta.calibration.camera_calib_file = "calib/camera_align.yaml";
    meta.calibration.imu_calib_file = "calib/imu.yaml";
    StreamMetaDescriptor vleft;
    vleft.stream_name = "video_left";
    vleft.codec_or_format = "mjpeg";
    vleft.width = 1600;
    vleft.height = 1300;
    vleft.rate_hz_or_fps = 30;
    vleft.frames_written = 100;
    meta.streams.push_back(vleft);

    EXPECT_TRUE(McapMetaManager::beginSession(powerloss_dir, meta).ok());
    EXPECT_TRUE(meta.unclean_shutdown); // Power-loss safe default before finalize!

    const std::string mcap_path = (std::filesystem::path(powerloss_dir) / meta.mcap_file).string();
    const uint8_t payload[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    EXPECT_TRUE(McapMetaManager::appendRecord(mcap_path, 0x05, payload, sizeof(payload)).ok());
    EXPECT_TRUE(McapMetaManager::appendRecord(mcap_path, 0x05, payload, sizeof(payload)).ok());

    // Simulate power cut mid-record: append 4 garbage bytes.
    {
        std::ofstream ofs(mcap_path, std::ios::binary | std::ios::app);
        const uint8_t partial[4] = {0x05, 0x40, 0x00, 0x00};
        ofs.write(reinterpret_cast<const char*>(partial), sizeof(partial));
    }

    const auto insp = McapMetaManager::inspectAndMarkPowerLoss(powerloss_dir, meta.mcap_file);
    EXPECT_TRUE(insp.readable);
    EXPECT_TRUE(insp.has_valid_header);
    EXPECT_TRUE(!insp.has_valid_footer);
    EXPECT_TRUE(insp.marked_unclean_shutdown);
    EXPECT_EQ(insp.readable_records, static_cast<size_t>(3)); // Header record + 2 appended records

    const std::string updated_meta = readTextFile(insp.meta_path);
    EXPECT_TRUE(updated_meta.find("\"session_state\":\"unclean_shutdown\"") != std::string::npos);
    EXPECT_TRUE(updated_meta.find("\"unclean_shutdown\":true") != std::string::npos);

    // 2. Clean finalize scenario.
    const std::string clean_dir = (tmp.path / "session_clean").string();
    RecordingMetadata clean_meta = meta;
    EXPECT_TRUE(McapMetaManager::beginSession(clean_dir, clean_meta).ok());
    EXPECT_TRUE(McapMetaManager::appendRecord((std::filesystem::path(clean_dir) / clean_meta.mcap_file).string(),
                                              0x05, payload, sizeof(payload)).ok());
    EXPECT_TRUE(McapMetaManager::finalizeSession(clean_dir, clean_meta, "clean_closed", "user_stop").ok());
    EXPECT_TRUE(!clean_meta.unclean_shutdown);

    const auto clean_insp = McapMetaManager::inspectAndMarkPowerLoss(clean_dir, clean_meta.mcap_file);
    EXPECT_TRUE(clean_insp.readable);
    EXPECT_TRUE(clean_insp.has_valid_header);
    EXPECT_TRUE(clean_insp.has_valid_footer);
    EXPECT_TRUE(!clean_insp.marked_unclean_shutdown);

    // 3. Deterministic serialization check (RL-21) & official meta_*.json aligned blocks (SUP-14).
    const std::string j1 = McapMetaManager::serializeMetadataJson(clean_meta);
    const std::string j2 = McapMetaManager::serializeMetadataJson(clean_meta);
    EXPECT_EQ(j1, j2);
    EXPECT_TRUE(j1.find("\"camera_calib_file\":\"calib/camera_align.yaml\"") != std::string::npos);
    EXPECT_TRUE(j1.find("\"calibration_camera\":\"calib/camera_align.yaml\"") != std::string::npos);
    EXPECT_TRUE(j1.find("\"clock_source\":\"device\"") != std::string::npos);
    EXPECT_TRUE(j1.find("\"status\":\"completed\"") != std::string::npos);
}

#ifdef ROBOPARTY_EGO_CLI_BIN
void testCliContractEndToEnd() {
    TempDirGuard tmp("cli");
    const std::string state_dir = (tmp.path / "state").string();

    // 1. No device: `ego-cli version --json` MUST exit 0 with firmware="unavailable" and fixed schema (RL-23).
    {
        const auto r = runCli("version --json", "empty");
        EXPECT_EQ(r.exit_code, 0);
        EXPECT_TRUE(r.output.find("\"sdk\":") != std::string::npos);
        EXPECT_TRUE(r.output.find("\"cli\":") != std::string::npos);
        EXPECT_TRUE(r.output.find("\"firmware\":\"unavailable\"") != std::string::npos);
        EXPECT_TRUE(r.output.find("\"model\":\"unavailable\"") != std::string::npos);
    }

    // 2. Single EGO: `ego-cli sn --json` succeeds and writes last_sn.json (REQ-EGO-SW-SN-01/04).
    {
        const auto r = runCli("sn --json --state-dir \"" + state_dir + "\"", "single_ego");
        EXPECT_EQ(r.exit_code, 0);
        EXPECT_TRUE(r.output.find("\"sn\":\"EGO-RPE12-0001\"") != std::string::npos);
        const std::string persisted = readTextFile(std::filesystem::path(state_dir) / "last_sn.json");
        EXPECT_TRUE(persisted.find("\"sn\":\"EGO-RPE12-0001\"") != std::string::npos);
    }

    // 3. SN failure exit codes: DeviceNotFound(3), PermissionDenied(4), ProtocolUnsupported(1).
    EXPECT_EQ(runCli("sn --json", "empty").exit_code, 3);
    EXPECT_EQ(runCli("sn --json", "permission_denied").exit_code, 4);
    {
        const auto r = runCli("sn --json", "protocol_unsupported");
        EXPECT_EQ(r.exit_code, 1);
        EXPECT_TRUE(r.output.find("PROTOCOL_UNSUPPORTED") != std::string::npos);
    }

    // 4. Invalid args -> exit code 2.
    EXPECT_EQ(runCli("unknown-cmd", "empty").exit_code, 2);

    // 5. Diag fault classification (4.6).
    {
        const auto r = runCli("diag --json", "tf_non_compliant");
        EXPECT_EQ(r.exit_code, 1);
        EXPECT_TRUE(r.output.find("\"fault_class\":\"tf_card_non_compliant\"") != std::string::npos);
    }
    {
        const auto r = runCli("diag --json", "sdk_mismatch");
        EXPECT_EQ(r.exit_code, 5);
        EXPECT_TRUE(r.output.find("\"fault_class\":\"sdk_version_mismatch\"") != std::string::npos);
    }
    {
        const auto r = runCli("diag --json", "single_ego");
        EXPECT_EQ(r.exit_code, 0);
        EXPECT_TRUE(r.output.find("\"fault_class\":\"none\"") != std::string::npos);
    }

    // 6. Dual EGO USB topology differentiation via CLI (REQ-EGO-SW-SN-02 / RL-05).
    {
        const auto amb = runCli("sn --json", "dual_ego");
        EXPECT_EQ(amb.exit_code, 2);
        const auto d1 = runCli("sn --device usb-1-2.1 --state-dir \"" + state_dir + "\"", "dual_ego");
        const auto d2 = runCli("sn --device usb-1-2.2 --state-dir \"" + state_dir + "\"", "dual_ego");
        EXPECT_EQ(d1.exit_code, 0);
        EXPECT_EQ(d2.exit_code, 0);
        EXPECT_TRUE(d1.output.find("EGO-RPE12-0001") != std::string::npos);
        EXPECT_TRUE(d2.output.find("EGO-RPE12-0002") != std::string::npos);
    }

    // 7. OTA dry-run and cross-flash rejection via CLI (RL-16 / RL-30).
    {
        const auto ego_img = tmp.path / "cli_ego_1.3.0.bin";
        const auto umi_img = tmp.path / "cli_umi_1.3.0.img";
        writeBinaryFile(ego_img, buildTestEgoBinImage("RPE1-2", "1.3.0"));
        writeBinaryFile(umi_img, std::vector<uint8_t>{'U', 'M', 'I', 0x01});

        const auto dry = runCli("ota --image \"" + ego_img.string() +
                                    "\" --dry-run --json --state-dir \"" + state_dir + "\"",
                                "single_ego");
        EXPECT_EQ(dry.exit_code, 0);
        EXPECT_TRUE(dry.output.find("\"dry_run\":true") != std::string::npos);

        const auto cross = runCli("ota --image \"" + umi_img.string() +
                                      "\" --json --state-dir \"" + state_dir + "\"",
                                  "single_ego");
        EXPECT_EQ(cross.exit_code, 5);
        EXPECT_TRUE(cross.output.find("CROSS_FLASH_REJECTED") != std::string::npos);

        const auto busy = runCli("ota --image \"" + ego_img.string() +
                                     "\" --json --state-dir \"" + state_dir + "\"",
                                 "recording");
        EXPECT_EQ(busy.exit_code, 1);
        EXPECT_TRUE(busy.output.find("DEVICE_BUSY") != std::string::npos);
    }
}
#endif

} // namespace

int main() {
    auto runSuite = [](const char* name, void (*fn)()) {
        const int before = g_failures;
        fn();
        std::cout << (g_failures == before ? "[PASS] " : "[FAIL] ") << name << "\n";
    };

    runSuite("testTypesAndExitCodes", testTypesAndExitCodes);
    runSuite("testMultiDeviceTopologyAndPermissions", testMultiDeviceTopologyAndPermissions);
    runSuite("testPhysicalButtonAndSoftwareCoordination", testPhysicalButtonAndSoftwareCoordination);
    runSuite("testZeroCopyStreamsAndDeviceTimestamps", testZeroCopyStreamsAndDeviceTimestamps);
    runSuite("testBandwidthDegradationAndTfCompliance", testBandwidthDegradationAndTfCompliance);
    runSuite("testRecordingConfigPatchAndStorageSwitchLock", testRecordingConfigPatchAndStorageSwitchLock);
    runSuite("testOtaManagerFullContract", testOtaManagerFullContract);
    runSuite("testMcapPowerLossAndDeterministicMeta", testMcapPowerLossAndDeterministicMeta);
#ifdef ROBOPARTY_EGO_CLI_BIN
    runSuite("testCliContractEndToEnd (incl. dual-EGO topology, diag, OTA dry-run/cross-flash)",
             testCliContractEndToEnd);
#endif

    if (g_failures == 0) {
        std::cout << "ALL 9 roboparty_ego_sdk & ego-cli unit test suites PASSED!\n";
        return 0;
    }
    std::cerr << g_failures << " unit test check(s) FAILED!\n";
    return 1;
}
