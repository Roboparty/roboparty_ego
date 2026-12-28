// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/ota_manager.hpp"
#include "roboparty/ego/json_util.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace roboparty::ego {

namespace {

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string trimCopy(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) {
        ++b;
    }
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
        --e;
    }
    return s.substr(b, e - b);
}

std::string sanitizeForFilename(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (unsigned char c : input) {
        if (std::isalnum(c) || c == '-' || c == '_') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    return out.empty() ? std::string("default") : out;
}

bool isCanonicalEgoModel(const std::string& model) {
    const std::string low = toLowerCopy(trimCopy(model));
    return low == "rpe1-2" || low == "ego" || low == "rpe1-2/ego" ||
           low == "ego-rpe1-2" || low == "roboparty-ego" ||
           low == "orbbec ego" || low == "orbbec-ego";
}

bool modelsCompatible(const std::string& a, const std::string& b) {
    if (isCanonicalEgoModel(a) && isCanonicalEgoModel(b)) {
        return true;
    }
    return toLowerCopy(trimCopy(a)) == toLowerCopy(trimCopy(b));
}

bool parseHex32(const std::string& s, uint32_t& out) {
    std::string val = s;
    if (val.size() >= 2 && val[0] == '0' && (val[1] == 'x' || val[1] == 'X')) {
        val = val.substr(2);
    }
    if (val.empty() || val.size() > 8) {
        return false;
    }
    for (unsigned char c : val) {
        if (!std::isxdigit(c)) {
            return false;
        }
    }
    try {
        size_t used = 0;
        const unsigned long long parsed = std::stoull(val, &used, 16);
        if (used != val.size() || parsed > std::numeric_limits<uint32_t>::max()) {
            return false;
        }
        out = static_cast<uint32_t>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

std::string inferModelFromFilename(const std::string& path) {
    const std::string stem = toLowerCopy(std::filesystem::path(path).stem().string());
    if (stem.find("wristcam") != std::string::npos || stem.find("wrist") != std::string::npos) {
        return "WristCam";
    }
    if (stem.find("egopro") != std::string::npos || stem.find("ego_pro") != std::string::npos) {
        return "EgoPro";
    }
    if (stem.find("umi") != std::string::npos) {
        return "UMI";
    }
    if (stem.find("rpe1-2") != std::string::npos || stem.find("rpe1_2") != std::string::npos ||
        stem.find("ego") != std::string::npos) {
        return "RPE1-2";
    }
    return "";
}

std::string inferVersionFromFilename(const std::string& path) {
    const std::string stem = std::filesystem::path(path).stem().string();
    for (size_t i = 0; i < stem.size(); ++i) {
        if ((stem[i] == 'v' || stem[i] == 'V' || std::isdigit(static_cast<unsigned char>(stem[i])))) {
            const size_t start = (stem[i] == 'v' || stem[i] == 'V') ? i + 1 : i;
            if (start < stem.size() && std::isdigit(static_cast<unsigned char>(stem[start]))) {
                size_t end = start;
                int dots = 0;
                while (end < stem.size() &&
                       (std::isdigit(static_cast<unsigned char>(stem[end])) || stem[end] == '.')) {
                    if (stem[end] == '.') {
                        ++dots;
                    }
                    ++end;
                }
                if (dots >= 1) {
                    const std::string candidate = stem.substr(start, end - start);
                    if (SemVer::parse(candidate).valid) {
                        return candidate;
                    }
                }
            }
        }
    }
    return "";
}

inline uint32_t leftRotate(uint32_t x, uint32_t c) {
    return (x << c) | (x >> (32U - c));
}

} // namespace

// --- Pure C++17 RFC 1321 MD5 ---

std::string computeMd5Hex(const uint8_t* data, size_t len) {
    static constexpr uint32_t kShifts[64] = {
        7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
        5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
        4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
        6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
    };
    static constexpr uint32_t kTable[64] = {
        0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU,
        0xf57c0fafU, 0x4787c62aU, 0xa8304613U, 0xfd469501U,
        0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU,
        0x6b901122U, 0xfd987193U, 0xa679438eU, 0x49b40821U,
        0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU,
        0xd62f105dU, 0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U,
        0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
        0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU,
        0xfffa3942U, 0x8771f681U, 0x6d9d6122U, 0xfde5380cU,
        0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U,
        0x289b7ec6U, 0xeaa127faU, 0xd4ef3085U, 0x04881d05U,
        0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U,
        0xf4292244U, 0x432aff97U, 0xab9423a7U, 0xfc93a039U,
        0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
        0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U,
        0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU, 0xeb86d391U,
    };

    uint32_t a0 = 0x67452301U;
    uint32_t b0 = 0xefcdab89U;
    uint32_t c0 = 0x98badcfeU;
    uint32_t d0 = 0x10325476U;

    auto processBlock = [&](const uint8_t block[64]) {
        uint32_t m[16];
        for (int i = 0; i < 16; ++i) {
            m[i] = static_cast<uint32_t>(block[i * 4]) |
                   (static_cast<uint32_t>(block[i * 4 + 1]) << 8U) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 16U) |
                   (static_cast<uint32_t>(block[i * 4 + 3]) << 24U);
        }
        uint32_t A = a0;
        uint32_t B = b0;
        uint32_t C = c0;
        uint32_t D = d0;
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t F = 0;
            uint32_t g = 0;
            if (i < 16) {
                F = (B & C) | ((~B) & D);
                g = i;
            } else if (i < 32) {
                F = (D & B) | ((~D) & C);
                g = (5U * i + 1U) % 16U;
            } else if (i < 48) {
                F = B ^ C ^ D;
                g = (3U * i + 5U) % 16U;
            } else {
                F = C ^ (B | (~D));
                g = (7U * i) % 16U;
            }
            const uint32_t tmp = D;
            D = C;
            C = B;
            B = B + leftRotate(A + F + kTable[i] + m[g], kShifts[i]);
            A = tmp;
        }
        a0 += A;
        b0 += B;
        c0 += C;
        d0 += D;
    };

    size_t offset = 0;
    while (offset + 64 <= len) {
        processBlock(data + offset);
        offset += 64;
    }

    uint8_t tail[128] = {};
    const size_t rem = len - offset;
    if (rem > 0 && data != nullptr) {
        std::memcpy(tail, data + offset, rem);
    }
    tail[rem] = 0x80U;

    const size_t total_tail_blocks = (rem < 56) ? 1 : 2;
    const uint64_t bit_len = static_cast<uint64_t>(len) * 8ULL;
    const size_t len_pos = total_tail_blocks * 64 - 8;
    for (size_t i = 0; i < 8; ++i) {
        tail[len_pos + i] = static_cast<uint8_t>((bit_len >> (i * 8U)) & 0xffU);
    }
    processBlock(tail);
    if (total_tail_blocks == 2) {
        processBlock(tail + 64);
    }

    const uint32_t digest[4] = {a0, b0, c0, d0};
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (int i = 0; i < 4; ++i) {
        for (int b = 0; b < 4; ++b) {
            oss << std::setw(2) << static_cast<unsigned>((digest[i] >> (b * 8)) & 0xffU);
        }
    }
    return oss.str();
}

std::vector<uint8_t> buildTestEgoBinImage(const std::string& model_tag,
                                          const std::string& version_tag,
                                          const std::string& extra_payload) {
    const std::string payload = extra_payload.empty() ? std::string("EGO_FW_PAYLOAD") : extra_payload;

    std::ostringstream prefix;
    prefix << "# MODEL=" << model_tag << "\n";
    prefix << "# VERSION=" << version_tag << "\n";
    prefix << "SCRIPT\n";
    const std::string prefix_str = prefix.str();

    // Fixed-width USB_UPDATER line so payload offset matches SigmaStar BIN format exactly.
    constexpr size_t kUpdaterLineLen = 36; // "USB_UPDATER 0x00000000 0x00000000\n%\n"
    const uint32_t payload_offset = static_cast<uint32_t>(prefix_str.size() + kUpdaterLineLen);
    const uint32_t payload_size = static_cast<uint32_t>(payload.size());

    std::ostringstream header;
    header << prefix_str
           << "USB_UPDATER 0x" << std::hex << std::setw(8) << std::setfill('0') << payload_offset
           << " 0x" << std::setw(8) << std::setfill('0') << payload_size << std::dec << "\n%\n";
    const std::string header_str = header.str();

    std::vector<uint8_t> buf;
    buf.reserve(header_str.size() + payload.size() + 32);
    buf.insert(buf.end(), header_str.begin(), header_str.end());
    buf.insert(buf.end(), payload.begin(), payload.end());

    const std::string md5 = computeMd5Hex(buf.data(), buf.size());
    buf.insert(buf.end(), md5.begin(), md5.end());
    return buf;
}

Result<FirmwareImageInfo> inspectFirmwareImage(const std::string& image_path) {
    if (image_path.empty()) {
        return Result<FirmwareImageInfo>::failure(ErrorCode::InvalidArgument, "Firmware image path is empty");
    }

    std::ifstream ifs(image_path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        return Result<FirmwareImageInfo>::failure(ErrorCode::IoError,
                                                  "Cannot open firmware image: " + image_path);
    }
    const std::streamoff size_off = ifs.tellg();
    if (size_off < 0) {
        return Result<FirmwareImageInfo>::failure(ErrorCode::IoError,
                                                  "Failed to determine firmware image size: " + image_path);
    }
    const size_t file_size = static_cast<size_t>(size_off);
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(file_size);
    if (file_size > 0 && !ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(file_size))) {
        return Result<FirmwareImageInfo>::failure(ErrorCode::IoError,
                                                  "Failed reading firmware image: " + image_path);
    }

    FirmwareImageInfo info;
    info.path = image_path;
    info.extension = toLowerCopy(std::filesystem::path(image_path).extension().string());
    info.file_size = file_size;

    if (info.extension != ".bin" && info.extension != ".img") {
        return Result<FirmwareImageInfo>::failure(
            ErrorCode::InvalidArgument,
            "Unsupported firmware extension '" + info.extension + "' (expected .bin or .img)");
    }

    if (info.extension == ".img") {
        // .img belongs to UMI / EgoPro; return parsed metadata so OtaManager explicitly rejects cross-flash (RL-16).
        info.md5_hex = computeMd5Hex(bytes.data(), bytes.size());
        info.checksum_valid = !bytes.empty();
        info.script_valid = false;
        info.target_model = inferModelFromFilename(image_path);
        if (info.target_model.empty()) {
            info.target_model = "UMI";
        }
        info.version = inferVersionFromFilename(image_path);
        return Result<FirmwareImageInfo>::success(std::move(info));
    }

    // Reject Rockchip RKFW/RKAF images (EgoPro/UMI .img) even if renamed to .bin (RL-16 / Orbbec model manual).
    if (bytes.size() >= 4 &&
        ((std::memcmp(bytes.data(), "RKFW", 4) == 0) || (std::memcmp(bytes.data(), "RKAF", 4) == 0))) {
        return Result<FirmwareImageInfo>::failure(
            ErrorCode::CrossFlashRejected,
            "Cross-flash rejected: firmware carries Rockchip RKFW/RKAF header (EgoPro/UMI .img), not dual-RGB EGO .bin");
    }

    // SigmaStar EGO BIN format (aligned with OrbbecSDK_v2-EGO EGOBinPackage.cpp):
    //   [text script header terminated by '%'] [binary payload] [32-byte ASCII hex MD5 trailer]
    if (bytes.size() < 34) {
        return Result<FirmwareImageInfo>::failure(ErrorCode::ChecksumMismatch,
                                                  "EGO .bin image is smaller than minimum 34-byte format");
    }

    const size_t payload_size = bytes.size() - 32;
    std::string trailer_md5(reinterpret_cast<const char*>(bytes.data() + payload_size), 32);
    for (unsigned char c : trailer_md5) {
        if (!std::isxdigit(c)) {
            return Result<FirmwareImageInfo>::failure(ErrorCode::ChecksumMismatch,
                                                      "Invalid non-hex SigmaStar BIN MD5 trailer");
        }
    }
    trailer_md5 = toLowerCopy(trailer_md5);
    const std::string actual_md5 = computeMd5Hex(bytes.data(), payload_size);
    info.md5_hex = actual_md5;

    if (actual_md5 != trailer_md5) {
        return Result<FirmwareImageInfo>::failure(
            ErrorCode::ChecksumMismatch,
            "SigmaStar BIN MD5 checksum mismatch (expected " + trailer_md5 + ", actual " + actual_md5 + ")");
    }
    info.checksum_valid = true;

    // Parse SigmaStar script header up to '%' terminator.
    size_t pos = 0;
    bool found_end = false;
    bool has_updater = false;
    while (pos < payload_size) {
        size_t line_end = pos;
        while (line_end < payload_size && bytes[line_end] != '\n' && bytes[line_end] != '\r') {
            ++line_end;
        }
        std::string line(reinterpret_cast<const char*>(bytes.data() + pos), line_end - pos);
        while (line_end < payload_size && (bytes[line_end] == '\n' || bytes[line_end] == '\r')) {
            ++line_end;
        }
        pos = line_end;
        line = trimCopy(line);
        if (line.empty()) {
            continue;
        }
        if (line.size() >= 2 && line[0] == '#' && line[1] == '@') {
            return Result<FirmwareImageInfo>::failure(
                ErrorCode::InvalidArgument,
                "EGO BIN requires an unsupported external custom script (#@)");
        }
        if (line[0] == '#') {
            const std::string comment = trimCopy(line.substr(1));
            const size_t eq = comment.find('=');
            if (eq != std::string::npos) {
                const std::string key = toLowerCopy(trimCopy(comment.substr(0, eq)));
                const std::string val = trimCopy(comment.substr(eq + 1));
                if ((key == "model" || key == "target_model") && !val.empty()) {
                    info.target_model = val;
                } else if ((key == "version" || key == "fw_version") && !val.empty()) {
                    info.version = val;
                }
            }
            continue;
        }
        if (line[0] == '%') {
            found_end = true;
            break;
        }

        std::istringstream iss(line);
        std::string op;
        iss >> op;
        if (op == "SCRIPT") {
            continue;
        }
        if (op == "USB_UPDATER") {
            std::string off_str, sz_str, extra;
            uint32_t seg_off = 0;
            uint32_t seg_sz = 0;
            if (!(iss >> off_str >> sz_str) || (iss >> extra) || has_updater ||
                !parseHex32(off_str, seg_off) || !parseHex32(sz_str, seg_sz) ||
                seg_sz == 0 || static_cast<uint64_t>(seg_off) + seg_sz > payload_size) {
                return Result<FirmwareImageInfo>::failure(
                    ErrorCode::ChecksumMismatch,
                    "Invalid USB_UPDATER segment in SigmaStar BIN script");
            }
            has_updater = true;
        }
    }

    if (!found_end) {
        return Result<FirmwareImageInfo>::failure(
            ErrorCode::ChecksumMismatch,
            "SigmaStar BIN missing '%' script terminator");
    }
    info.script_valid = true;

    if (info.target_model.empty()) {
        info.target_model = inferModelFromFilename(image_path);
    }
    if (info.version.empty()) {
        info.version = inferVersionFromFilename(image_path);
    }
    return Result<FirmwareImageInfo>::success(std::move(info));
}

// --- ExclusiveDeviceLock (RL-17 / REQ-EGO-SW-OTA-05) ---

ExclusiveDeviceLock::~ExclusiveDeviceLock() {
    release();
}

Status ExclusiveDeviceLock::acquire(const std::string& state_dir,
                                    const std::string& topology_uid,
                                    const std::string& owner_tag) {
    if (held_) {
        release();
    }
    std::error_code ec;
    const std::filesystem::path lock_dir = std::filesystem::path(state_dir) / "locks";
    std::filesystem::create_directories(lock_dir, ec);
    if (ec) {
        return Status::failure(ErrorCode::IoError,
                               "Failed to create lock directory '" + lock_dir.string() + "': " + ec.message());
    }
#ifndef _WIN32
    {
        std::error_code perm_ec;
        std::filesystem::permissions(
            lock_dir,
            std::filesystem::perms::all,
            std::filesystem::perm_options::replace,
            perm_ec);
    }
#endif

    const std::filesystem::path lock_file = lock_dir / ("ego-" + sanitizeForFilename(topology_uid) + ".lock");
    lock_path_ = lock_file.string();

#ifdef _WIN32
    // dwShareMode == 0 enforces strict exclusive lock across both threads and processes on Windows.
    HANDLE h = CreateFileA(lock_path_.c_str(),
                           GENERIC_READ | GENERIC_WRITE,
                           0,
                           nullptr,
                           OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION) {
            return Status::failure(
                ErrorCode::DeviceBusy,
                "Device is currently in use (lock held at " + lock_path_ + "); stop capture before OTA");
        }
        return Status::failure(ErrorCode::IoError,
                               "Failed to acquire device lock at " + lock_path_ +
                                   " (win32 error " + std::to_string(err) + ")");
    }
    handle_ = h;
    held_ = true;

    const std::string note = "owner=" + owner_tag + " pid=" + std::to_string(GetCurrentProcessId()) +
                             " at=" + utcNowIso8601() + "\n";
    SetFilePointer(h, 0, nullptr, FILE_BEGIN);
    SetEndOfFile(h);
    DWORD written = 0;
    WriteFile(h, note.data(), static_cast<DWORD>(note.size()), &written, nullptr);
    FlushFileBuffers(h);
    return Status::success();
#else
    const int fd = ::open(lock_path_.c_str(), O_CREAT | O_RDWR, 0666);
    if (fd < 0) {
        const int err = errno;
        if (err == EACCES || err == EPERM) {
            return Status::failure(
                ErrorCode::PermissionDenied,
                "Permission denied opening lock file '" + lock_path_ + "': " + std::strerror(err) +
                    " (check multi-user file ownership/permissions under " + state_dir + ")");
        }
        return Status::failure(ErrorCode::IoError,
                               "Failed to open lock file '" + lock_path_ + "': " + std::strerror(err));
    }
    if (::fchmod(fd, 0666) != 0) {
        // Best-effort: may return EPERM if an existing lockfile is owned by another user.
    }
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        const int err = errno;
        ::close(fd);
        if (err == EWOULDBLOCK || err == EAGAIN) {
            return Status::failure(
                ErrorCode::DeviceBusy,
                "Device is currently in use (lock held at " + lock_path_ + "); stop capture before OTA");
        }
        return Status::failure(ErrorCode::IoError,
                               "flock failed on '" + lock_path_ + "': " + std::strerror(err));
    }
    fd_ = fd;
    held_ = true;
    const std::string note = "owner=" + owner_tag + " pid=" + std::to_string(::getpid()) +
                             " at=" + utcNowIso8601() + "\n";
    if (::ftruncate(fd_, 0) == 0) {
        const ssize_t ignored = ::write(fd_, note.data(), note.size());
        (void)ignored;
    }
    return Status::success();
#endif
}

void ExclusiveDeviceLock::release() {
    if (!held_) {
        return;
    }
#ifdef _WIN32
    if (handle_ != nullptr) {
        CloseHandle(static_cast<HANDLE>(handle_));
        handle_ = nullptr;
    }
#else
    if (fd_ >= 0) {
        ::flock(fd_, LOCK_UN);
        ::close(fd_);
        fd_ = -1;
    }
#endif
    held_ = false;
}

// --- OtaManager (RL-16, RL-17, RL-18, RL-19, RL-30) ---

OtaManager::OtaManager(EgoSdk& sdk) : sdk_(sdk) {}

OtaResult OtaManager::execute(const OtaRequest& req, OtaProgressCallback progress_cb) {
    OtaResult res;
    res.dry_run = req.dry_run;

    auto emitStage = [&](OtaStage stage, int percent, const std::string& status, const std::string& detail) {
        // Deduplicate repeated identical progress callbacks emitted per USB packet by OrbbecSDK.
        if (!res.stages.empty()) {
            const auto& last = res.stages.back();
            if (last.stage == stage && last.percent == percent &&
                last.status == status && last.detail == detail) {
                return;
            }
        }
        res.stages.push_back(OtaStageEvent{stage, percent, status, detail});
        if (progress_cb) {
            progress_cb(stage, percent, detail);
        }
    };

    // Stage 1: Inspect and validate firmware image (RL-16).
    emitStage(OtaStage::Prepare, 0, "started", "Validating firmware image");
    auto img_res = inspectFirmwareImage(req.image_path);
    if (!img_res.ok()) {
        res.code = img_res.code;
        res.message = img_res.message;
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }
    const FirmwareImageInfo& img = img_res.value;
    res.target_firmware = img.version;

    // REQ-EGO-SW-OTA-07: EGO (RPE1-2) uses .bin only; reject .img (UMI/EgoPro) cross-flash immediately.
    if (img.extension != ".bin") {
        res.code = ErrorCode::CrossFlashRejected;
        res.message = "Cross-flash rejected: EGO (RPE1-2) requires .bin firmware, got '" +
                      img.extension + "' (model: " + img.target_model + ")";
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }
    if (img.target_model.empty()) {
        res.code = ErrorCode::ModelMismatch;
        res.message = "Firmware image does not declare a target model; blind flashing is forbidden (RL-16)";
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }
    if (!isCanonicalEgoModel(img.target_model)) {
        res.code = ErrorCode::CrossFlashRejected;
        res.message = "Cross-flash rejected: firmware target model '" + img.target_model +
                      "' does not match EGO (RPE1-2)";
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }
    if (!req.expected_model.empty() && !modelsCompatible(img.target_model, req.expected_model)) {
        res.code = ErrorCode::ModelMismatch;
        res.message = "Firmware target model '" + img.target_model +
                      "' does not match requested --model '" + req.expected_model + "'";
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }

    // Stage 2: Resolve target device (including SigmaStar recovery mode yellow-LED devices per RL-18).
    auto dev_res = sdk_.resolveTargetDevice(req.topology_selector, /*include_recovery=*/true);
    if (!dev_res.ok()) {
        res.code = dev_res.code;
        res.message = dev_res.message;
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }
    const DeviceDescriptor& dev = dev_res.value;
    res.device_sn = dev.serial_number;
    res.device_model = dev.model.empty() ? toString(dev.kind) : dev.model;
    res.topology_uid = dev.usb_topology_path.empty() ? dev.uid : dev.usb_topology_path;
    res.pre_firmware = dev.firmware_version;
    res.recovery_mode_used = dev.in_recovery_mode || isRecoveryKind(dev.kind);

    if (!res.recovery_mode_used) {
        if (!isEgoTargetKind(dev.kind) ||
            (!dev.model.empty() && !isCanonicalEgoModel(dev.model))) {
            res.code = ErrorCode::ModelMismatch;
            res.message = "Connected device model '" + res.device_model + "' is not an EGO (RPE1-2) device";
            emitStage(OtaStage::Prepare, 100, "failed", res.message);
            return res;
        }
        if (!req.expected_model.empty() && !modelsCompatible(res.device_model, req.expected_model)) {
            res.code = ErrorCode::ModelMismatch;
            res.message = "Connected device model '" + res.device_model +
                          "' does not match requested --model '" + req.expected_model + "'";
            emitStage(OtaStage::Prepare, 100, "failed", res.message);
            return res;
        }

        // Stage 3: Anti-downgrade check (RL-17 / REQ-EGO-SW-OTA-04).
        const SemVer cur_ver = SemVer::parse(dev.firmware_version);
        const SemVer tgt_ver = SemVer::parse(img.version);
        if (cur_ver.valid && tgt_ver.valid && tgt_ver < cur_ver && !req.allow_downgrade) {
            res.code = ErrorCode::DowngradeNotAllowed;
            res.message = "Firmware downgrade from " + dev.firmware_version + " to " + img.version +
                          " is blocked by default; pass --allow-downgrade to override";
            emitStage(OtaStage::Prepare, 100, "failed", res.message);
            return res;
        }
    }

    // Stage 4: Acquire cross-process exclusive device lock & check active recording (RL-17).
    ExclusiveDeviceLock device_lock;
    const Status lock_status = device_lock.acquire(req.state_dir, res.topology_uid, "ego-cli-ota");
    if (!lock_status.ok()) {
        res.code = lock_status.code;
        res.message = lock_status.message;
        emitStage(OtaStage::Prepare, 100, "failed", res.message);
        return res;
    }

    std::string state_warning;
    auto state_res = sdk_.queryState(dev.uid);
    if (state_res.ok()) {
        if (state_res.value.in_recovery_mode ||
            state_res.value.work_state == EgoWorkState::RecoveryMode) {
            res.recovery_mode_used = true;
        }
        if (state_res.value.isRecordingActive()) {
            res.code = ErrorCode::DeviceBusy;
            res.message = "Device is currently recording (" + toString(state_res.value.work_state) +
                          "); stop capture before executing OTA";
            emitStage(OtaStage::Prepare, 100, "failed", res.message);
            return res;
        }
        if (!res.recovery_mode_used && state_res.value.work_state == EgoWorkState::Unknown) {
            state_warning = state_res.message.empty()
                                ? "HID state probe returned unknown; unable to confirm idle state"
                                : state_res.message;
        }
    } else if (!res.recovery_mode_used) {
        state_warning = "HID state query failed (" + toString(state_res.code) + "): " + state_res.message;
    }

    auto logOtaWithWarning = [&](const std::string& image_md5) {
        const Status log_st = appendAndRotateOtaLog(req.state_dir, res, req.image_path, image_md5);
        if (!log_st.ok()) {
            const std::string warn = "Warning: failed to persist ota.log: " + log_st.message;
            emitStage(OtaStage::Reboot, 100, "warning", warn);
            if (!res.message.empty()) {
                res.message += "; ";
            }
            res.message += warn;
        }
    };

    std::string prepare_detail =
        res.recovery_mode_used
            ? "Pre-flight check passed (recovery mode yellow-LED device ready for re-flash)"
            : "Pre-flight check and exclusive lock passed";
    if (!state_warning.empty()) {
        prepare_detail += " [warning: " + state_warning + "]";
    }
    emitStage(OtaStage::Prepare, 100, "ok", prepare_detail);

    // Stage 5: Dry-run short-circuit (RL-30: complete validation without writing flash).
    if (req.dry_run) {
        emitStage(OtaStage::Transfer, 0, "skipped_dry_run", "Skipped transfer in --dry-run mode");
        emitStage(OtaStage::Verify, 0, "skipped_dry_run", "Skipped device verify in --dry-run mode");
        emitStage(OtaStage::Write, 0, "skipped_dry_run", "Skipped flash write in --dry-run mode");
        emitStage(OtaStage::Reboot, 0, "skipped_dry_run", "Skipped reboot in --dry-run mode");
        res.code = ErrorCode::Ok;
        res.post_firmware = res.pre_firmware;
        res.message = "OTA dry-run succeeded (image, model, version, and exclusive lock verified)";
        logOtaWithWarning(img.md5_hex);
        return res;
    }

    // Stage 6: Execute staged flash via OrbbecSDK backend (RL-18 / RL-27).
    auto backend = sdk_.backend();
    if (!backend) {
        res.code = ErrorCode::BackendUnavailable;
        res.message = "No SDK backend available for OTA flash";
        emitStage(OtaStage::Transfer, 0, "failed", res.message);
        logOtaWithWarning(img.md5_hex);
        return res;
    }

    const Status flash_status = backend->flashFirmware(
        dev.uid,
        req.image_path,
        res.recovery_mode_used,
        [&](OtaStage stage, int percent, const std::string& detail) {
            const std::string status_tag = (percent >= 100) ? "ok" : (percent == 0 ? "started" : "progress");
            emitStage(stage, percent, status_tag, detail);
        });

    if (flash_status.ok()) {
        auto post_dev = sdk_.resolveTargetDevice(req.topology_selector, /*include_recovery=*/true);
        if (post_dev.ok() && !post_dev.value.firmware_version.empty()) {
            res.post_firmware = post_dev.value.firmware_version;
        } else {
            res.post_firmware = img.version;
        }
        res.code = ErrorCode::Ok;
        res.message = res.recovery_mode_used
                          ? "Recovery mode re-flash completed successfully"
                          : "OTA firmware upgrade completed successfully";
        logOtaWithWarning(img.md5_hex);
        return res;
    }

    // Failure path: attempt automatic rollback to previous firmware (RL-18 / REQ-EGO-SW-OTA-03).
    res.code = flash_status.code;
    res.message = "Flash failed [" + toString(flash_status.code) + "]: " + flash_status.message;
    if (!res.recovery_mode_used && !res.pre_firmware.empty()) {
        const Status rb_status = backend->rollbackFirmware(dev.uid, res.pre_firmware);
        if (rb_status.ok()) {
            res.rolled_back = true;
            res.post_firmware = res.pre_firmware;
            res.message += " (automatically rolled back to " + res.pre_firmware + ")";
        } else {
            res.rolled_back = false;
            res.code = ErrorCode::OtaRollbackFailed;
            res.message += "; automatic rollback failed: " + rb_status.message;
        }
    }

    logOtaWithWarning(img.md5_hex);
    return res;
}

Status OtaManager::appendAndRotateOtaLog(const std::string& state_dir,
                                         const OtaResult& result,
                                         const std::string& image_path,
                                         const std::string& image_md5) {
    std::error_code ec;
    const std::filesystem::path dir(state_dir);
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return Status::failure(ErrorCode::IoError,
                               "Failed to create state directory '" + state_dir + "': " + ec.message());
    }

    std::vector<std::string> lines = readOtaLogEntries(state_dir);

    json::ObjectBuilder obj;
    obj.field("timestamp", utcNowIso8601())
        .field("status", result.ok() ? "ok" : "failed")
        .field("error_code", toString(result.code))
        .fieldBool("dry_run", result.dry_run)
        .fieldBool("recovery_mode_used", result.recovery_mode_used)
        .fieldBool("rolled_back", result.rolled_back)
        .field("device_sn", result.device_sn)
        .field("device_model", result.device_model)
        .field("topology_uid", result.topology_uid)
        .field("pre_firmware", result.pre_firmware)
        .field("target_firmware", result.target_firmware)
        .field("post_firmware", result.post_firmware)
        .field("image_path", image_path)
        .field("image_md5", image_md5)
        .field("message", result.message);

    lines.push_back(obj.build());
    if (lines.size() > kMaxLogEntries) {
        lines.erase(lines.begin(), lines.begin() + static_cast<std::ptrdiff_t>(lines.size() - kMaxLogEntries));
    }

    const std::filesystem::path log_path = dir / "ota.log";
#ifdef _WIN32
    const std::string tmp_suffix = "." + std::to_string(GetCurrentProcessId()) + ".tmp";
#else
    const std::string tmp_suffix = "." + std::to_string(::getpid()) + ".tmp";
#endif
    const std::filesystem::path tmp_path = dir / ("ota.log" + tmp_suffix);

    std::string serialized;
    for (const auto& line : lines) {
        serialized += line;
        serialized.push_back('\n');
    }

    auto setWorldWritable = [](const std::filesystem::path& p) {
#ifndef _WIN32
        std::error_code perm_ec;
        std::filesystem::permissions(
            p,
            std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                std::filesystem::perms::group_read | std::filesystem::perms::group_write |
                std::filesystem::perms::others_read | std::filesystem::perms::others_write,
            std::filesystem::perm_options::replace,
            perm_ec);
#else
        (void)p;
#endif
    };

    bool rotated = false;
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (ofs.is_open()) {
            ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
            ofs.flush();
            if (ofs.good()) {
                ofs.close();
                setWorldWritable(tmp_path);
                std::filesystem::rename(tmp_path, log_path, ec);
                if (!ec) {
                    rotated = true;
                } else {
                    std::error_code cleanup_ec;
                    std::filesystem::remove(tmp_path, cleanup_ec);
                }
            } else {
                ofs.close();
                std::error_code cleanup_ec;
                std::filesystem::remove(tmp_path, cleanup_ec);
            }
        }
    }

    if (!rotated) {
        // P1.7: In sticky-bit (1777) /var/lib/ego, a non-owner user cannot rename/unlink an existing
        // ota.log created by another user (e.g. root), but CAN truncate and overwrite it in place
        // because ota.log is mode 0666.
        std::ofstream ofs(log_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return Status::failure(
                (ec == std::errc::permission_denied || ec == std::errc::operation_not_permitted)
                    ? ErrorCode::PermissionDenied
                    : ErrorCode::IoError,
                "Failed writing OTA log '" + log_path.string() + "' (rename error: " +
                    (ec ? ec.message() : std::string("none")) +
                    "; in-place overwrite open also failed — check ownership/permissions under " + state_dir + ")");
        }
        ofs.write(serialized.data(), static_cast<std::streamsize>(serialized.size()));
        ofs.flush();
        if (!ofs.good()) {
            return Status::failure(ErrorCode::IoError, "Failed flushing OTA log in place: " + log_path.string());
        }
    }

    setWorldWritable(log_path);
    return Status::success();
}

std::vector<std::string> OtaManager::readOtaLogEntries(const std::string& state_dir) {
    std::vector<std::string> entries;
    const std::filesystem::path log_path = std::filesystem::path(state_dir) / "ota.log";
    std::ifstream ifs(log_path);
    if (!ifs.is_open()) {
        return entries;
    }
    std::string line;
    while (std::getline(ifs, line)) {
        const std::string trimmed = trimCopy(line);
        if (!trimmed.empty()) {
            entries.push_back(trimmed);
        }
    }
    return entries;
}

} // namespace roboparty::ego
