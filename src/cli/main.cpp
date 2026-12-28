// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/ego_sdk.hpp"
#include "roboparty/ego/json_util.hpp"
#include "roboparty/ego/ota_manager.hpp"
#include "roboparty/ego/types.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include <syslog.h>
#endif

namespace {

using namespace roboparty::ego;

std::string getEnvStr(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

std::string formatVidPid(uint16_t vid, uint16_t pid) {
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(4) << vid << ":" << std::setw(4) << pid;
    return oss.str();
}

std::string formatHex64(uint64_t val) {
    std::ostringstream oss;
    oss << "0x" << std::hex << val;
    return oss.str();
}

std::vector<std::string> decodeEgoErrorFlags(uint64_t flags) {
    struct FlagEntry {
        uint64_t mask;
        const char* name;
    };
    static constexpr FlagEntry kFlags[] = {
        {1ULL << 0, "unknown"},
        {1ULL << 1, "internal"},
        {1ULL << 2, "self_test"},
        {1ULL << 3, "camera"},
        {1ULL << 4, "imu"},
        {1ULL << 5, "sync"},
        {1ULL << 6, "mic"},
        {kEgoErrStorageNotFound, "storage_not_found"},
        {kEgoErrStorageReadOnly, "storage_read_only"},
        {kEgoErrStorageLowSpace, "storage_low_space"},
        {kEgoErrStorageFull, "storage_full"},
        {kEgoErrStorageWrite, "storage_write"},
        {kEgoErrFileSave, "file_save"},
        {kEgoErrPower, "power"},
        {kEgoErrOverTemp, "over_temp_protection"},
        {1ULL << 15, "wifi_config"},
        {1ULL << 16, "wifi_disconnected"},
        {1ULL << 17, "ble_disconnected"},
        {kEgoErrFwUpgrade, "fw_upgrade"},
        {kEgoErrRecordAborted, "record_aborted"},
    };
    std::vector<std::string> names;
    uint64_t known_mask = 0;
    for (const auto& entry : kFlags) {
        known_mask |= entry.mask;
        if ((flags & entry.mask) != 0) {
            names.emplace_back(entry.name);
        }
    }
    const uint64_t unknown_bits = flags & ~known_mask;
    if (unknown_bits != 0) {
        names.push_back("unmapped_bits(" + formatHex64(unknown_bits) + ")");
    }
    return names;
}

void logVersionToJournald(const std::string& sdk_ver,
                          const std::string& cli_ver,
                          const std::string& fw_ver,
                          const std::string& model) {
#ifndef _WIN32
    ::openlog("ego-cli", LOG_PID, LOG_USER);
    ::syslog(LOG_INFO,
             "version query: sdk=%s cli=%s firmware=%s model=%s",
             sdk_ver.c_str(),
             cli_ver.c_str(),
             fw_ver.c_str(),
             model.c_str());
    ::closelog();
#else
    (void)sdk_ver;
    (void)cli_ver;
    (void)fw_ver;
    (void)model;
#endif
}

std::shared_ptr<IEgoSdkBackend> buildBackendFromEnv() {
    // Hardware-free test scenarios are enabled ONLY when ROBOPARTY_EGO_MOCK_SCENARIO is explicitly set.
    // Production runs always use createOrbbecSdkBackend() (RL-27).
    const std::string scenario = getEnvStr("ROBOPARTY_EGO_MOCK_SCENARIO");
    if (scenario.empty()) {
        return createOrbbecSdkBackend();
    }

    auto mock = std::make_shared<MockSdkBackend>();
    if (scenario == "empty") {
        return mock;
    }

    auto makeHealthyEgo = [](const std::string& topo, const std::string& sn, const std::string& fw) {
        MockDeviceEntry e;
        e.desc.uid = topo;
        e.desc.usb_topology_path = topo;
        e.desc.serial_number = sn;
        e.desc.model = "RPE1-2";
        e.desc.firmware_version = fw;
        e.desc.vid = 0x2bc5;
        e.desc.pid = 0x1201;
        e.desc.kind = DeviceKind::Ego;
        e.desc.usb_speed = UsbSpeed::High_480Mbps;
        e.desc.accessible = true;
        e.state.work_state = EgoWorkState::Ready;
        e.tf_card.inserted = true;
        e.tf_card.is_micro_sdxc = true;
        e.tf_card.filesystem = "exfat";
        e.tf_card.sustained_write_mbps = 65.0;
        e.tf_card.total_bytes = 64ULL * 1024ULL * 1024ULL * 1024ULL;
        e.tf_card.free_bytes = 32ULL * 1024ULL * 1024ULL * 1024ULL;
        return e;
    };

    if (scenario == "single_ego") {
        mock->addDevice(makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0"));
    } else if (scenario == "dual_ego") {
        mock->addDevice(makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0"));
        mock->addDevice(makeHealthyEgo("usb-1-2.2", "EGO-RPE12-0002", "1.2.0"));
        MockDeviceEntry wrist;
        wrist.desc.uid = "usb-1-2.3";
        wrist.desc.usb_topology_path = "usb-1-2.3";
        wrist.desc.serial_number = "WRIST-0001";
        wrist.desc.model = "WristCam";
        wrist.desc.firmware_version = "1.0.0";
        wrist.desc.vid = 0x2bc5;
        wrist.desc.pid = 0x1203;
        wrist.desc.kind = DeviceKind::WristCam;
        wrist.desc.usb_speed = UsbSpeed::High_480Mbps;
        mock->addDevice(wrist);
        MockDeviceEntry umi;
        umi.desc.uid = "usb-1-2.4";
        umi.desc.usb_topology_path = "usb-1-2.4";
        umi.desc.serial_number = "UMI-0001";
        umi.desc.model = "UMI";
        umi.desc.firmware_version = "1.0.0";
        umi.desc.vid = 0x2bc5;
        umi.desc.pid = 0x1202;
        umi.desc.kind = DeviceKind::Umi;
        umi.desc.usb_speed = UsbSpeed::High_480Mbps;
        mock->addDevice(umi);
    } else if (scenario == "permission_denied") {
        auto e = makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0");
        e.desc.accessible = false;
        e.desc.access_error = ErrorCode::PermissionDenied;
        mock->addDevice(e);
    } else if (scenario == "protocol_unsupported") {
        auto e = makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "0.9.0");
        e.protocol_unsupported = true;
        mock->addDevice(e);
    } else if (scenario == "recovery") {
        MockDeviceEntry e;
        e.desc.uid = "usb-1-2.1";
        e.desc.usb_topology_path = "usb-1-2.1";
        e.desc.serial_number = "EGO-RPE12-REC1";
        e.desc.model = "RPE1-2";
        e.desc.firmware_version = "recovery";
        e.desc.vid = 0x1b20;
        e.desc.pid = 0x0300;
        e.desc.kind = DeviceKind::RecoveryRom;
        e.desc.usb_speed = UsbSpeed::High_480Mbps;
        e.desc.in_recovery_mode = true;
        e.state.in_recovery_mode = true;
        e.state.work_state = EgoWorkState::RecoveryMode;
        mock->addDevice(e);
    } else if (scenario == "recording") {
        auto e = makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0");
        e.state.work_state = EgoWorkState::Recording;
        mock->addDevice(e);
    } else if (scenario == "tf_non_compliant") {
        auto e = makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0");
        e.tf_card.filesystem = "fat32";
        e.tf_card.sustained_write_mbps = 20.0;
        mock->addDevice(e);
    } else if (scenario == "sdk_mismatch") {
        mock->setRuntimeVersion("2.8.0");
        mock->addDevice(makeHealthyEgo("usb-1-2.1", "EGO-RPE12-0001", "1.2.0"));
    }
    return mock;
}

std::string defaultStateDir() {
    const std::string env_dir = getEnvStr("ROBOPARTY_EGO_STATE_DIR");
    if (!env_dir.empty()) {
        return env_dir;
    }
    return "/var/lib/ego";
}

bool persistLastSn(const std::string& state_dir, const std::string& json_payload) {
    std::error_code ec;
    const std::filesystem::path dir(state_dir);
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return false;
    }
    const std::filesystem::path target = dir / "last_sn.json";
    std::ofstream ofs(target, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << json_payload << "\n";
    ofs.flush();
    const bool ok = ofs.good();
    ofs.close();
    if (ok) {
        std::error_code perm_ec;
        std::filesystem::permissions(
            target,
            std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                std::filesystem::perms::group_read | std::filesystem::perms::group_write |
                std::filesystem::perms::others_read | std::filesystem::perms::others_write,
            std::filesystem::perm_options::replace,
            perm_ec);
    }
    return ok;
}

void printError(bool json_mode, bool quiet, ErrorCode code, const std::string& message) {
    if (json_mode) {
        json::ObjectBuilder obj;
        obj.fieldBool("ok", false)
            .field("error_code", toString(code))
            .fieldInt("exit_code", static_cast<int>(toExitCode(code)))
            .field("message", message);
        std::cout << obj.build() << "\n";
    } else if (!quiet) {
        std::cerr << "Error [" << toString(code) << "]: " << message << "\n";
    }
}

void printUsage() {
    std::cerr << "Usage: ego-cli <sn|version|ota|diag> [options]\n"
              << "Common options:\n"
              << "  --json                 Output machine-readable JSON\n"
              << "  --quiet                Suppress non-essential output\n"
              << "  --device <topology>    Select device by USB topology path / UID\n"
              << "  --state-dir <dir>      Override state directory (default: /var/lib/ego)\n"
              << "Subcommand options:\n"
              << "  sn  [--all]            Read device SN(s) and write last_sn.json\n"
              << "  version                Output SDK, CLI, and firmware version triplet\n"
              << "  ota --image <file> [--model <name>] [--allow-downgrade] [--dry-run]\n"
              << "  diag                   Run full host & device diagnostic check\n";
}

int cmdSn(EgoSdk& sdk, const std::vector<std::string>& args) {
    bool json_mode = false;
    bool quiet = false;
    bool show_all = false;
    std::string device_selector;
    std::string state_dir = defaultStateDir();

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") {
            json_mode = true;
        } else if (a == "--quiet") {
            quiet = true;
        } else if (a == "--all") {
            show_all = true;
        } else if (a == "--device" && i + 1 < args.size()) {
            device_selector = args[++i];
        } else if (a == "--state-dir" && i + 1 < args.size()) {
            state_dir = args[++i];
        } else {
            printError(json_mode, quiet, ErrorCode::InvalidArgument, "Unknown option for sn: " + a);
            return static_cast<int>(ExitCode::InvalidArgs);
        }
    }

    const std::string read_at = utcNowIso8601();

    if (show_all) {
        auto devs_res = sdk.enumerateDevices(/*filter_ego_only=*/true);
        if (!devs_res.ok()) {
            printError(json_mode, quiet, devs_res.code, devs_res.message);
            return static_cast<int>(toExitCode(devs_res.code));
        }
        if (devs_res.value.empty()) {
            printError(json_mode, quiet, ErrorCode::DeviceNotFound, "No EGO device detected");
            return static_cast<int>(ExitCode::DeviceNotFound);
        }
        json::ArrayBuilder arr;
        for (const auto& d : devs_res.value) {
            if (!d.accessible) {
                printError(json_mode, quiet, ErrorCode::PermissionDenied,
                           "Permission denied accessing device: " + d.usb_topology_path);
                return static_cast<int>(ExitCode::PermissionDenied);
            }
            json::ObjectBuilder item;
            item.field("sn", d.serial_number)
                .field("model", d.model)
                .field("firmware", d.firmware_version)
                .field("read_at", read_at)
                .field("usb_topology_path", d.usb_topology_path)
                .field("usb_speed", toString(d.usb_speed));
            arr.addRaw(item.build());
        }
        const std::string json_out = arr.build();
        persistLastSn(state_dir, json_out);
        if (json_mode) {
            std::cout << json_out << "\n";
        } else {
            for (const auto& d : devs_res.value) {
                if (quiet) {
                    std::cout << d.serial_number << "\n";
                } else {
                    std::cout << d.usb_topology_path << "\t" << d.serial_number << "\n";
                }
            }
        }
        return static_cast<int>(ExitCode::Ok);
    }

    auto dev_res = sdk.resolveTargetDevice(device_selector, /*include_recovery=*/false);
    if (!dev_res.ok()) {
        printError(json_mode, quiet, dev_res.code, dev_res.message);
        return static_cast<int>(toExitCode(dev_res.code));
    }
    const DeviceDescriptor& dev = dev_res.value;

    // Verify device protocol health (REQ-EGO-SW-SN-03: distinguish protocol_unsupported).
    auto st_res = sdk.queryState(dev.uid);
    if (!st_res.ok() && st_res.code == ErrorCode::ProtocolUnsupported) {
        printError(json_mode, quiet, ErrorCode::ProtocolUnsupported, st_res.message);
        return static_cast<int>(toExitCode(ErrorCode::ProtocolUnsupported));
    }
    if (dev.serial_number.empty()) {
        printError(json_mode, quiet, ErrorCode::ProtocolUnsupported,
                   "Device returned empty serial number (protocol unsupported)");
        return static_cast<int>(toExitCode(ErrorCode::ProtocolUnsupported));
    }

    json::ObjectBuilder obj;
    obj.field("sn", dev.serial_number)
        .field("model", dev.model)
        .field("firmware", dev.firmware_version)
        .field("read_at", read_at)
        .field("usb_topology_path", dev.usb_topology_path)
        .field("usb_speed", toString(dev.usb_speed));
    const std::string json_out = obj.build();

    // REQ-EGO-SW-SN-04: persist to <state_dir>/last_sn.json
    persistLastSn(state_dir, json_out);

    if (json_mode) {
        std::cout << json_out << "\n";
    } else {
        std::cout << dev.serial_number << "\n";
    }
    return static_cast<int>(ExitCode::Ok);
}

int cmdVersion(EgoSdk& sdk, const std::vector<std::string>& args) {
    bool json_mode = false;
    bool quiet = false;
    std::string device_selector;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") {
            json_mode = true;
        } else if (a == "--quiet") {
            quiet = true;
        } else if (a == "--device" && i + 1 < args.size()) {
            device_selector = args[++i];
        } else {
            printError(json_mode, quiet, ErrorCode::InvalidArgument, "Unknown option for version: " + a);
            return static_cast<int>(ExitCode::InvalidArgs);
        }
    }

    const std::string sdk_ver = sdk.sdkPackageVersion();
#ifdef ROBOPARTY_EGO_CLI_VERSION
    const std::string cli_ver = ROBOPARTY_EGO_CLI_VERSION;
#else
    const std::string cli_ver = "1.0.0";
#endif
    std::string fw_ver = "unavailable";
    std::string model = "unavailable";

    // REQ-EGO-SW-VER-02: if no device attached, still output SDK & CLI versions, firmware="unavailable", exit 0.
    auto dev_res = sdk.resolveTargetDevice(device_selector, /*include_recovery=*/true);
    if (dev_res.ok()) {
        if (!dev_res.value.firmware_version.empty()) {
            fw_ver = dev_res.value.firmware_version;
        }
        if (!dev_res.value.model.empty()) {
            model = dev_res.value.model;
        } else {
            model = toString(dev_res.value.kind);
        }
    }

    // REQ-EGO-SW-VER-04: record version query in journald/syslog on Linux.
    logVersionToJournald(sdk_ver, cli_ver, fw_ver, model);

    if (json_mode) {
        // REQ-EGO-SW-VER-03 / RL-23: FIXED JSON schema (sdk, cli, firmware, model).
        json::ObjectBuilder obj;
        obj.field("sdk", sdk_ver)
            .field("cli", cli_ver)
            .field("firmware", fw_ver)
            .field("model", model);
        std::cout << obj.build() << "\n";
    } else if (quiet) {
        std::cout << sdk_ver << " " << cli_ver << " " << fw_ver << "\n";
    } else {
        std::cout << "sdk: " << sdk_ver << "\n"
                  << "cli: " << cli_ver << "\n"
                  << "firmware: " << fw_ver << "\n"
                  << "model: " << model << "\n";
    }
    return static_cast<int>(ExitCode::Ok);
}

int cmdOta(EgoSdk& sdk, const std::vector<std::string>& args) {
    bool json_mode = false;
    bool quiet = false;
    OtaRequest req;
    req.state_dir = defaultStateDir();

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") {
            json_mode = true;
        } else if (a == "--quiet") {
            quiet = true;
        } else if (a == "--allow-downgrade") {
            req.allow_downgrade = true;
        } else if (a == "--dry-run") {
            req.dry_run = true;
        } else if (a == "--image" && i + 1 < args.size()) {
            req.image_path = args[++i];
        } else if (a == "--device" && i + 1 < args.size()) {
            req.topology_selector = args[++i];
        } else if (a == "--model" && i + 1 < args.size()) {
            req.expected_model = args[++i];
        } else if (a == "--state-dir" && i + 1 < args.size()) {
            req.state_dir = args[++i];
        } else {
            printError(json_mode, quiet, ErrorCode::InvalidArgument, "Unknown option for ota: " + a);
            return static_cast<int>(ExitCode::InvalidArgs);
        }
    }

    if (req.image_path.empty()) {
        printError(json_mode, quiet, ErrorCode::InvalidArgument, "Missing required option: --image <file>");
        return static_cast<int>(ExitCode::InvalidArgs);
    }

    OtaManager mgr(sdk);
    OtaProgressCallback cb = nullptr;
    if (!json_mode && !quiet) {
        cb = [](OtaStage stage, int percent, const std::string& detail) {
            std::cout << "[" << toString(stage) << "] " << percent << "% - " << detail << "\n";
        };
    }

    const OtaResult res = mgr.execute(req, cb);

    if (json_mode) {
        json::ArrayBuilder stages_arr;
        for (const auto& ev : res.stages) {
            json::ObjectBuilder s;
            s.field("stage", toString(ev.stage))
                .fieldInt("percent", ev.percent)
                .field("status", ev.status)
                .field("detail", ev.detail);
            stages_arr.addRaw(s.build());
        }
        json::ObjectBuilder obj;
        obj.fieldBool("ok", res.ok())
            .field("error_code", toString(res.code))
            .fieldInt("exit_code", static_cast<int>(toExitCode(res.code)))
            .field("message", res.message)
            .field("device_sn", res.device_sn)
            .field("device_model", res.device_model)
            .field("topology_uid", res.topology_uid)
            .field("pre_firmware", res.pre_firmware)
            .field("target_firmware", res.target_firmware)
            .field("post_firmware", res.post_firmware)
            .fieldBool("dry_run", res.dry_run)
            .fieldBool("recovery_mode_used", res.recovery_mode_used)
            .fieldBool("rolled_back", res.rolled_back)
            .fieldRaw("stages", stages_arr.build());
        std::cout << obj.build() << "\n";
    } else if (!quiet) {
        if (res.ok()) {
            std::cout << "OTA OK: " << res.message << " (" << res.pre_firmware << " -> " << res.post_firmware << ")\n";
        } else {
            std::cerr << "OTA FAILED [" << toString(res.code) << "]: " << res.message << "\n";
        }
    }
    return static_cast<int>(toExitCode(res.code));
}

int cmdDiag(EgoSdk& sdk, const std::vector<std::string>& args) {
    bool json_mode = false;
    bool quiet = false;
    std::string device_selector;

    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (a == "--json") {
            json_mode = true;
        } else if (a == "--quiet") {
            quiet = true;
        } else if (a == "--device" && i + 1 < args.size()) {
            device_selector = args[++i];
        } else {
            printError(json_mode, quiet, ErrorCode::InvalidArgument, "Unknown option for diag: " + a);
            return static_cast<int>(ExitCode::InvalidArgs);
        }
    }

    const std::string sdk_pkg_ver = sdk.sdkPackageVersion();
    const std::string sdk_rt_ver = sdk.sdkRuntimeVersion();
    std::string sdk_root = getEnvStr("EGO_SDK_ROOT");
    if (sdk_root.empty()) {
#ifdef ROBOPARTY_EGO_DEFAULT_SDK_ROOT
        sdk_root = ROBOPARTY_EGO_DEFAULT_SDK_ROOT;
#else
        sdk_root = "/usr/lib/ego";
#endif
    }

    const std::string udev_path = "/etc/udev/rules.d/90-ego.rules";
    std::error_code ec;
    const bool udev_present = std::filesystem::exists(udev_path, ec);

    const SemVer expected_sdk = SemVer::parse(sdk_pkg_ver);
    const SemVer actual_sdk = SemVer::parse(sdk_rt_ver);
    const bool sdk_version_mismatch =
        expected_sdk.valid && actual_sdk.valid && !(expected_sdk == actual_sdk);

    auto all_devs_res = sdk.enumerateDevices(/*filter_ego_only=*/false);
    const std::vector<DeviceDescriptor> all_devs = all_devs_res.ok() ? all_devs_res.value : std::vector<DeviceDescriptor>{};

    auto target_res = sdk.resolveTargetDevice(device_selector, /*include_recovery=*/true);

    std::string fault_class = "none";
    ErrorCode exit_err = ErrorCode::Ok;
    std::string usb_speed_str = "unavailable";
    std::string work_state_str = "unknown";
    std::string led_state_str = "unknown";
    uint64_t state_error_flags = kEgoErrNone;
    std::vector<std::string> state_error_names;
    std::string state_note;
    TfCardStatus tf_status{};
    TfCardComplianceResult tf_comp{};
    bool tf_checked = false;

    if (sdk_version_mismatch) {
        fault_class = "sdk_version_mismatch";
        exit_err = ErrorCode::SdkVersionMismatch;
    } else if (!target_res.ok()) {
        if (target_res.code == ErrorCode::PermissionDenied) {
            fault_class = "permission_denied";
            exit_err = ErrorCode::PermissionDenied;
        } else if (target_res.code == ErrorCode::DeviceNotFound) {
            fault_class = "device_not_found";
            exit_err = ErrorCode::DeviceNotFound;
        } else {
            fault_class = toString(target_res.code);
            exit_err = target_res.code;
        }
    } else {
        const DeviceDescriptor& dev = target_res.value;
        usb_speed_str = toString(dev.usb_speed);

        auto st_res = sdk.queryState(dev.uid);
        if (st_res.ok()) {
            work_state_str = toString(st_res.value.work_state);
            led_state_str = toString(st_res.value.ledState());
            state_error_flags = st_res.value.error_flags;
            state_error_names = decodeEgoErrorFlags(state_error_flags);
            state_note = st_res.message;
            if (st_res.value.work_state == EgoWorkState::Fault) {
                fault_class = "device_fault";
                exit_err = ErrorCode::UnknownError;
            }
        } else if (dev.in_recovery_mode) {
            work_state_str = toString(EgoWorkState::RecoveryMode);
            led_state_str = toString(EgoLedState::RecoveryYellow);
        } else {
            state_note = "State query failed [" + toString(st_res.code) + "]: " + st_res.message;
            fault_class = toString(st_res.code);
            exit_err = st_res.code;
        }

        if (!dev.in_recovery_mode) {
            auto tf_res = sdk.queryTfCard(dev.uid);
            if (tf_res.ok()) {
                tf_checked = true;
                tf_status = tf_res.value;
                tf_comp = sdk.evaluateTfCardCompliance(tf_status);
                if (!tf_comp.compliant) {
                    if (exit_err == ErrorCode::Ok) {
                        fault_class = "tf_card_non_compliant";
                        exit_err = ErrorCode::TfCardNonCompliant;
                    }
                } else if (tf_comp.requires_safe_stop) {
                    if (exit_err == ErrorCode::Ok) {
                        fault_class = "tf_card_low_space";
                        exit_err = ErrorCode::TfCardLowSpace;
                    }
                }
            } else {
                tf_comp.reasons.push_back("TF card query failed [" + toString(tf_res.code) + "]: " + tf_res.message);
            }
        }
    }

    if (json_mode) {
        json::ArrayBuilder devs_arr;
        for (const auto& d : all_devs) {
            json::ObjectBuilder dobj;
            dobj.field("uid", d.uid)
                .field("usb_topology_path", d.usb_topology_path)
                .field("sn", d.serial_number)
                .field("model", d.model)
                .field("firmware", d.firmware_version)
                .field("vid_pid", formatVidPid(d.vid, d.pid))
                .field("kind", toString(d.kind))
                .field("usb_speed", toString(d.usb_speed))
                .fieldBool("accessible", d.accessible)
                .fieldBool("in_recovery_mode", d.in_recovery_mode);
            devs_arr.addRaw(dobj.build());
        }

        json::ArrayBuilder err_flags_arr;
        for (const auto& name : state_error_names) {
            err_flags_arr.addString(name);
        }

        json::ArrayBuilder tf_reasons;
        for (const auto& r : tf_comp.reasons) {
            tf_reasons.addString(r);
        }
        json::ObjectBuilder tf_obj;
        tf_obj.fieldBool("checked", tf_checked)
            .fieldBool("inserted", tf_status.inserted)
            .fieldBool("compliant", tf_comp.compliant)
            .fieldBool("low_space_warning", tf_comp.low_space_warning)
            .fieldBool("requires_safe_stop", tf_comp.requires_safe_stop)
            .field("filesystem", tf_status.filesystem)
            .fieldDouble("sustained_write_mbps", tf_status.sustained_write_mbps)
            .fieldUint("free_bytes", tf_status.free_bytes)
            .fieldRaw("reasons", tf_reasons.build());

        json::ObjectBuilder root;
        root.fieldBool("ok", exit_err == ErrorCode::Ok)
            .field("fault_class", fault_class)
            .field("error_code", toString(exit_err))
            .field("sdk_package_version", sdk_pkg_ver)
            .field("sdk_runtime_version", sdk_rt_ver)
            .field("sdk_install_path", sdk_root)
            .field("backend", sdk.backendName())
            .field("udev_rule_path", udev_path)
            .fieldBool("udev_rule_present", udev_present)
            .field("usb_speed", usb_speed_str)
            .field("work_state", work_state_str)
            .field("led_state", led_state_str)
            .field("error_flags_hex", formatHex64(state_error_flags))
            .fieldRaw("error_flags", err_flags_arr.build())
            .field("state_note", state_note)
            .fieldRaw("tf_card", tf_obj.build())
            .fieldRaw("devices", devs_arr.build());
        std::cout << root.build() << "\n";
    } else if (!quiet) {
        std::cout << "fault_class: " << fault_class << "\n"
                  << "sdk_package_version: " << sdk_pkg_ver << "\n"
                  << "sdk_runtime_version: " << sdk_rt_ver << "\n"
                  << "sdk_install_path: " << sdk_root << "\n"
                  << "udev_rule: " << udev_path << " (" << (udev_present ? "present" : "missing") << ")\n"
                  << "devices_found: " << all_devs.size() << "\n"
                  << "usb_speed: " << usb_speed_str << "\n"
                  << "work_state: " << work_state_str << "\n"
                  << "led_state: " << led_state_str << "\n"
                  << "error_flags: " << formatHex64(state_error_flags);
        if (!state_error_names.empty()) {
            std::cout << " [";
            for (size_t i = 0; i < state_error_names.size(); ++i) {
                if (i > 0) std::cout << ", ";
                std::cout << state_error_names[i];
            }
            std::cout << "]";
        }
        std::cout << "\n";
        if (!state_note.empty()) {
            std::cout << "state_note: " << state_note << "\n";
        }
        std::cout << "tf_card_compliant: " << (tf_checked ? (tf_comp.compliant ? "yes" : "no") : "unchecked") << "\n";
        for (const auto& r : tf_comp.reasons) {
            std::cout << "  tf_note: " << r << "\n";
        }
    }

    return static_cast<int>(toExitCode(exit_err));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage();
        return static_cast<int>(roboparty::ego::ExitCode::InvalidArgs);
    }

    const std::string subcmd = argv[1];
    if (subcmd == "-h" || subcmd == "--help") {
        printUsage();
        return static_cast<int>(roboparty::ego::ExitCode::Ok);
    }

    std::vector<std::string> sub_args;
    for (int i = 2; i < argc; ++i) {
        sub_args.emplace_back(argv[i]);
    }

    roboparty::ego::EgoSdk sdk(buildBackendFromEnv());

    if (subcmd == "sn") {
        return cmdSn(sdk, sub_args);
    }
    if (subcmd == "version") {
        return cmdVersion(sdk, sub_args);
    }
    if (subcmd == "ota") {
        return cmdOta(sdk, sub_args);
    }
    if (subcmd == "diag") {
        return cmdDiag(sdk, sub_args);
    }

    bool json_mode = false;
    bool quiet = false;
    for (const auto& a : sub_args) {
        if (a == "--json") json_mode = true;
        if (a == "--quiet") quiet = true;
    }
    printError(json_mode, quiet, roboparty::ego::ErrorCode::InvalidArgument, "Unknown subcommand: " + subcmd);
    return static_cast<int>(roboparty::ego::ExitCode::InvalidArgs);
}
