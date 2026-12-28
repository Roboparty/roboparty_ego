// SPDX-License-Identifier: GPL-3.0
// Copyright (C) 2026 duanleedu
// Copyright (C) 2026 wentywenty

#include "roboparty/ego/mcap_meta.hpp"
#include "roboparty/ego/json_util.hpp"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace roboparty::ego {

const uint8_t McapMetaManager::kMcapMagic[McapMetaManager::kMcapMagicSize] = {
    0x89, 'M', 'C', 'A', 'P', '0', '\r', '\n'
};

namespace {

void writeUint64LE(std::ostream& os, uint64_t value) {
    uint8_t bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<uint8_t>((value >> (i * 8U)) & 0xffU);
    }
    os.write(reinterpret_cast<const char*>(bytes), 8);
}

void appendUint32LE(std::vector<uint8_t>& buf, uint32_t value) {
    for (int i = 0; i < 4; ++i) {
        buf.push_back(static_cast<uint8_t>((value >> (i * 8U)) & 0xffU));
    }
}

void appendMcapString(std::vector<uint8_t>& buf, const std::string& s) {
    appendUint32LE(buf, static_cast<uint32_t>(s.size()));
    buf.insert(buf.end(), s.begin(), s.end());
}

uint64_t readUint64LE(const uint8_t* ptr) {
    uint64_t val = 0;
    for (int i = 0; i < 8; ++i) {
        val |= (static_cast<uint64_t>(ptr[i]) << (i * 8U));
    }
    return val;
}

void fsyncPath(const std::filesystem::path& path) {
#ifndef _WIN32
    int fd = ::open(path.c_str(), O_WRONLY);
    if (fd < 0) {
        fd = ::open(path.c_str(), O_RDONLY);
    }
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
#else
    (void)path;
#endif
}

Status writeTextFileFlushed(const std::filesystem::path& path, const std::string& content) {
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return Status::failure(ErrorCode::IoError, "Cannot open file for write: " + path.string());
    }
    ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
    ofs.flush();
    if (!ofs.good()) {
        return Status::failure(ErrorCode::IoError, "Failed flushing file: " + path.string());
    }
    ofs.close();
    fsyncPath(path);
    return Status::success();
}

bool replaceJsonStringFieldInRange(std::string& doc,
                                   size_t search_start,
                                   size_t search_end,
                                   const std::string& key,
                                   const std::string& new_val) {
    const std::string needle = "\"" + key + "\":\"";
    const size_t pos = doc.find(needle, search_start);
    if (pos == std::string::npos || pos >= search_end) {
        return false;
    }
    const size_t val_start = pos + needle.size();
    size_t val_end = val_start;
    while (val_end < doc.size() && val_end < search_end) {
        if (doc[val_end] == '\\' && val_end + 1 < doc.size()) {
            val_end += 2;
            continue;
        }
        if (doc[val_end] == '"') {
            break;
        }
        ++val_end;
    }
    if (val_end >= doc.size() || val_end >= search_end) {
        return false;
    }
    const std::string escaped = json::escape(new_val);
    doc.replace(pos + key.size() + 3, (val_end - val_start) + 2, escaped);
    return true;
}

bool replaceJsonStringField(std::string& doc, const std::string& key, const std::string& new_val) {
    return replaceJsonStringFieldInRange(doc, 0, doc.size(), key, new_val);
}

bool replaceJsonNestedStringField(std::string& doc,
                                  const std::string& parent_key,
                                  const std::string& child_key,
                                  const std::string& new_val) {
    const std::string obj_needle = "\"" + parent_key + "\":{";
    const size_t obj_pos = doc.find(obj_needle);
    if (obj_pos == std::string::npos) {
        return false;
    }
    const size_t body_start = obj_pos + obj_needle.size();
    size_t pos = body_start;
    int depth = 1;
    bool in_str = false;
    while (pos < doc.size() && depth > 0) {
        const char c = doc[pos];
        if (in_str) {
            if (c == '\\' && pos + 1 < doc.size()) {
                pos += 2;
                continue;
            }
            if (c == '"') {
                in_str = false;
            }
        } else {
            if (c == '"') {
                in_str = true;
            } else if (c == '{') {
                ++depth;
            } else if (c == '}') {
                --depth;
                if (depth == 0) {
                    break;
                }
            }
        }
        ++pos;
    }
    if (depth != 0) {
        return false;
    }
    return replaceJsonStringFieldInRange(doc, body_start, pos, child_key, new_val);
}

bool replaceJsonBoolField(std::string& doc, const std::string& key, bool new_val) {
    const std::string needle = "\"" + key + "\":";
    const size_t pos = doc.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    const size_t val_start = pos + needle.size();
    if (doc.compare(val_start, 4, "true") == 0) {
        doc.replace(val_start, 4, new_val ? "true" : "false");
        return true;
    }
    if (doc.compare(val_start, 5, "false") == 0) {
        doc.replace(val_start, 5, new_val ? "true" : "false");
        return true;
    }
    return false;
}

} // namespace

std::string McapMetaManager::serializeMetadataJson(const RecordingMetadata& meta) {
    // Strictly deterministic key order across RDK X5, Orin NX, RK3588, and amd64 (RL-21).
    json::ObjectBuilder calib_obj;
    calib_obj.field("camera_calib_file", meta.calibration.camera_calib_file)
        .field("camera_calib_sha256", meta.calibration.camera_calib_sha256)
        .field("imu_calib_file", meta.calibration.imu_calib_file)
        .field("imu_calib_sha256", meta.calibration.imu_calib_sha256);

    json::ArrayBuilder streams_arr;
    for (const auto& s : meta.streams) {
        json::ObjectBuilder s_obj;
        s_obj.field("stream_name", s.stream_name)
            .field("codec_or_format", s.codec_or_format)
            .fieldUint("width", s.width)
            .fieldUint("height", s.height)
            .fieldUint("rate_hz_or_fps", s.rate_hz_or_fps)
            .fieldUint("frames_written", s.frames_written)
            .fieldUint("frames_dropped", s.frames_dropped)
            .fieldUint("first_device_ts_us", s.first_device_ts_us)
            .fieldUint("last_device_ts_us", s.last_device_ts_us);
        streams_arr.addRaw(s_obj.build());
    }

    // Official Orbbec meta_*.json aligned nested blocks (SUP-14 / 录制文件内容说明汇总).
    json::ObjectBuilder device_obj;
    device_obj.field("name", meta.device_model)
        .field("serial_number", meta.device_sn)
        .field("firmware_version", meta.firmware_version)
        .field("sdk", "OrbbecSDK")
        .field("sdk_version", meta.sdk_version);

    json::ObjectBuilder files_obj;
    files_obj.field("calibration_camera", meta.calibration.camera_calib_file)
        .field("calibration_imu", meta.calibration.imu_calib_file)
        .field("mcap", meta.mcap_file);

    json::ObjectBuilder recording_obj;
    recording_obj.field("uuid", meta.session_id)
        .field("start_time", meta.started_at_utc)
        .field("end_time", meta.finished_at_utc)
        .field("status", meta.session_state == "clean_closed" ? "completed" : meta.session_state);

    json::ObjectBuilder timebase_obj;
    timebase_obj.field("clock_source", "device")
        .field("precision", "microsecond")
        .field("unit", "us");

    json::ObjectBuilder root;
    root.fieldUint("schema_version", meta.schema_version)
        .field("session_id", meta.session_id)
        .field("device_sn", meta.device_sn)
        .field("device_model", meta.device_model)
        .field("firmware_version", meta.firmware_version)
        .field("sdk_version", meta.sdk_version)
        .field("started_at_utc", meta.started_at_utc)
        .field("finished_at_utc", meta.finished_at_utc)
        .field("container_format", meta.container_format)
        .field("mcap_file", meta.mcap_file)
        .field("session_state", meta.session_state)
        .fieldBool("unclean_shutdown", meta.unclean_shutdown)
        .field("shutdown_reason", meta.shutdown_reason)
        .fieldRaw("device", device_obj.build())
        .fieldRaw("files", files_obj.build())
        .fieldRaw("recording", recording_obj.build())
        .fieldRaw("timebase", timebase_obj.build())
        .fieldRaw("calibration", calib_obj.build())
        .fieldRaw("streams", streams_arr.build());

    return root.build();
}

Status McapMetaManager::beginSession(const std::string& session_dir, RecordingMetadata& meta) {
    if (session_dir.empty()) {
        return Status::failure(ErrorCode::InvalidArgument, "session_dir must not be empty");
    }
    std::error_code ec;
    const std::filesystem::path dir(session_dir);
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return Status::failure(ErrorCode::IoError,
                               "Failed to create session directory '" + session_dir + "': " + ec.message());
    }

    if (meta.mcap_file.empty()) {
        meta.mcap_file = "recording.mcap";
    }
    if (meta.started_at_utc.empty()) {
        meta.started_at_utc = utcNowIso8601();
    }
    // Power-loss safe default: marked unclean until explicitly finalized (RL-21).
    meta.session_state = "recording";
    meta.unclean_shutdown = true;

    const std::filesystem::path mcap_path = dir / meta.mcap_file;
    {
        std::ofstream ofs(mcap_path, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) {
            return Status::failure(ErrorCode::IoError, "Cannot create MCAP file: " + mcap_path.string());
        }
        ofs.write(reinterpret_cast<const char*>(kMcapMagic), kMcapMagicSize);

        // Standard MCAP v0 Header record (opcode 0x01: profile + library strings).
        std::vector<uint8_t> header_payload;
        appendMcapString(header_payload, "roboparty_ego");
        appendMcapString(header_payload, "libroboparty_ego_sdk");
        const uint8_t header_opcode = 0x01;
        ofs.write(reinterpret_cast<const char*>(&header_opcode), 1);
        writeUint64LE(ofs, static_cast<uint64_t>(header_payload.size()));
        ofs.write(reinterpret_cast<const char*>(header_payload.data()),
                  static_cast<std::streamsize>(header_payload.size()));
        ofs.flush();
        if (!ofs.good()) {
            return Status::failure(ErrorCode::IoError, "Failed writing MCAP header: " + mcap_path.string());
        }
    }
    fsyncPath(mcap_path);

    const std::filesystem::path meta_path = dir / "metadata.json";
    return writeTextFileFlushed(meta_path, serializeMetadataJson(meta) + "\n");
}

Status McapMetaManager::appendRecord(const std::string& mcap_path,
                                     uint8_t opcode,
                                     const uint8_t* payload,
                                     size_t size) {
    if (mcap_path.empty()) {
        return Status::failure(ErrorCode::InvalidArgument, "mcap_path must not be empty");
    }
    if (size > 0 && payload == nullptr) {
        return Status::failure(ErrorCode::InvalidArgument, "Null payload with non-zero record size");
    }

    std::ofstream ofs(mcap_path, std::ios::binary | std::ios::app);
    if (!ofs.is_open()) {
        return Status::failure(ErrorCode::IoError, "Cannot open MCAP file for append: " + mcap_path);
    }
    ofs.write(reinterpret_cast<const char*>(&opcode), 1);
    writeUint64LE(ofs, static_cast<uint64_t>(size));
    if (size > 0) {
        ofs.write(reinterpret_cast<const char*>(payload), static_cast<std::streamsize>(size));
    }
    ofs.flush();
    if (!ofs.good()) {
        return Status::failure(ErrorCode::IoError, "Failed appending record to MCAP file: " + mcap_path);
    }
    return Status::success();
}

Status McapMetaManager::finalizeSession(const std::string& session_dir,
                                        RecordingMetadata& meta,
                                        const std::string& close_state,
                                        const std::string& reason) {
    if (session_dir.empty()) {
        return Status::failure(ErrorCode::InvalidArgument, "session_dir must not be empty");
    }
    const std::filesystem::path dir(session_dir);
    const std::filesystem::path mcap_path = dir / (meta.mcap_file.empty() ? "recording.mcap" : meta.mcap_file);

    {
        std::ofstream ofs(mcap_path, std::ios::binary | std::ios::app);
        if (!ofs.is_open()) {
            return Status::failure(ErrorCode::IoError, "Cannot open MCAP file to finalize: " + mcap_path.string());
        }
        // Standard MCAP v0 Footer record (opcode 0x02: 20 bytes = summary_start(u64), summary_offset_start(u64), crc(u32))
        const uint8_t footer_opcode = 0x02;
        const uint8_t footer_payload[20] = {};
        ofs.write(reinterpret_cast<const char*>(&footer_opcode), 1);
        writeUint64LE(ofs, sizeof(footer_payload));
        ofs.write(reinterpret_cast<const char*>(footer_payload), sizeof(footer_payload));
        ofs.write(reinterpret_cast<const char*>(kMcapMagic), kMcapMagicSize);
        ofs.flush();
        if (!ofs.good()) {
            return Status::failure(ErrorCode::IoError, "Failed finalizing MCAP file: " + mcap_path.string());
        }
    }
    fsyncPath(mcap_path);

    meta.finished_at_utc = utcNowIso8601();
    meta.session_state = close_state.empty() ? std::string("clean_closed") : close_state;
    meta.unclean_shutdown = (meta.session_state == "unclean_shutdown");
    meta.shutdown_reason = reason;

    const std::filesystem::path meta_path = dir / "metadata.json";
    return writeTextFileFlushed(meta_path, serializeMetadataJson(meta) + "\n");
}

McapMetaManager::InspectionResult McapMetaManager::inspectAndMarkPowerLoss(const std::string& session_dir,
                                                                           const std::string& mcap_filename) {
    InspectionResult res;
    const std::filesystem::path dir(session_dir);
    const std::filesystem::path mcap_path = dir / mcap_filename;
    const std::filesystem::path meta_path = dir / "metadata.json";
    res.meta_path = meta_path.string();

    std::ifstream ifs(mcap_path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) {
        res.detail = "MCAP file not found or unreadable: " + mcap_path.string();
        return res;
    }
    const std::streamoff size_off = ifs.tellg();
    if (size_off < static_cast<std::streamoff>(kMcapMagicSize)) {
        res.detail = "MCAP file smaller than 8-byte header magic";
        return res;
    }
    const uint64_t file_size = static_cast<uint64_t>(size_off);

    // P0.5: Streaming O(1)-memory header & record-length walk via seekg (safe for multi-GB MCAP files).
    ifs.seekg(0, std::ios::beg);
    uint8_t magic_buf[kMcapMagicSize] = {};
    if (!ifs.read(reinterpret_cast<char*>(magic_buf), static_cast<std::streamsize>(kMcapMagicSize))) {
        res.detail = "Failed reading MCAP v0 header magic";
        return res;
    }

    res.has_valid_header = (std::memcmp(magic_buf, kMcapMagic, kMcapMagicSize) == 0);
    if (!res.has_valid_header) {
        res.detail = "Invalid MCAP v0 header magic";
        return res;
    }

    // Walk length-prefixed records; tolerate truncated tail after power cut while counting complete records.
    uint64_t offset = kMcapMagicSize;
    bool truncated_tail = false;
    while (offset < file_size) {
        const uint64_t remaining = file_size - offset;
        if (remaining == kMcapMagicSize) {
            uint8_t tail_magic[kMcapMagicSize] = {};
            if (!ifs.read(reinterpret_cast<char*>(tail_magic), static_cast<std::streamsize>(kMcapMagicSize))) {
                truncated_tail = true;
                break;
            }
            if (std::memcmp(tail_magic, kMcapMagic, kMcapMagicSize) == 0) {
                res.has_valid_footer = true;
                offset += kMcapMagicSize;
                break;
            }
            truncated_tail = true;
            break;
        }
        if (remaining < 9) {
            truncated_tail = true;
            break;
        }
        uint8_t rec_hdr[9] = {};
        if (!ifs.read(reinterpret_cast<char*>(rec_hdr), 9)) {
            truncated_tail = true;
            break;
        }
        const uint64_t rec_len = readUint64LE(rec_hdr + 1);
        if (rec_len > remaining - 9) {
            truncated_tail = true;
            break;
        }
        offset += 9 + rec_len;
        ++res.readable_records;
        if (rec_len > 0) {
            ifs.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
            if (!ifs.good()) {
                truncated_tail = true;
                break;
            }
        }
    }

    res.readable = res.has_valid_header;

    std::string meta_text;
    bool meta_exists = false;
    {
        std::ifstream mfs(meta_path, std::ios::binary);
        if (mfs.is_open()) {
            meta_exists = true;
            std::ostringstream ss;
            ss << mfs.rdbuf();
            meta_text = ss.str();
        }
    }

    const bool meta_indicates_unclean =
        meta_text.find("\"session_state\":\"recording\"") != std::string::npos ||
        meta_text.find("\"unclean_shutdown\":true") != std::string::npos;

    if (!res.has_valid_footer || truncated_tail || meta_indicates_unclean) {
        const std::string reason = truncated_tail
                                       ? "power_loss_truncated_tail_detected"
                                       : "power_loss_missing_footer_detected";
        Status write_st = Status::success();
        if (meta_exists && !meta_text.empty()) {
            replaceJsonStringField(meta_text, "session_state", "unclean_shutdown");
            replaceJsonBoolField(meta_text, "unclean_shutdown", true);
            replaceJsonStringField(meta_text, "shutdown_reason", reason);
            replaceJsonNestedStringField(meta_text, "recording", "status", "unclean_shutdown");
            write_st = writeTextFileFlushed(meta_path, meta_text);
            if (write_st.ok()) {
                res.marked_unclean_shutdown = true;
            }
        } else {
            RecordingMetadata recovered;
            recovered.mcap_file = mcap_filename;
            recovered.session_state = "unclean_shutdown";
            recovered.unclean_shutdown = true;
            recovered.shutdown_reason = reason;
            recovered.finished_at_utc = utcNowIso8601();
            write_st = writeTextFileFlushed(meta_path, serializeMetadataJson(recovered) + "\n");
            if (write_st.ok()) {
                res.marked_unclean_shutdown = true;
            }
        }
        std::ostringstream detail;
        detail << "Unclean shutdown detected (readable_records=" << res.readable_records
               << ", has_footer=" << (res.has_valid_footer ? "true" : "false")
               << ", truncated_tail=" << (truncated_tail ? "true" : "false") << ")";
        if (res.marked_unclean_shutdown) {
            detail << "; marked unclean_shutdown=true";
        } else {
            detail << "; ERROR: failed writing unclean_shutdown marker to metadata.json: " << write_st.message;
        }
        res.detail = detail.str();
    } else {
        std::ostringstream detail;
        detail << "Clean MCAP session (readable_records=" << res.readable_records << ", valid footer)";
        res.detail = detail.str();
    }

    return res;
}

} // namespace roboparty::ego
