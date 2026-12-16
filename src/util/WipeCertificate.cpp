/**
 * @file WipeCertificate.cpp
 * @brief Wipe certificate generation and export implementation
 */

#include "util/WipeCertificate.hpp"

#include "util/JsonEscape.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <format>

namespace util {

namespace {

constexpr uint64_t KIB = 1'024;
constexpr uint64_t MIB = KIB * 1'024;
constexpr uint64_t GIB = MIB * 1'024;

auto format_size(uint64_t bytes) -> std::string {
    if (bytes >= GIB) {
        return std::format("{:.1f} GB", static_cast<double>(bytes) / static_cast<double>(GIB));
    }
    if (bytes >= MIB) {
        return std::format("{:.1f} MB", static_cast<double>(bytes) / static_cast<double>(MIB));
    }
    if (bytes >= KIB) {
        return std::format("{:.1f} KB", static_cast<double>(bytes) / static_cast<double>(KIB));
    }
    return std::format("{} bytes", bytes);
}

auto format_speed(uint64_t bytes_per_sec) -> std::string {
    if (bytes_per_sec == 0) {
        return "not measured";
    }
    return std::format("{:.1f} MB/s",
                       static_cast<double>(bytes_per_sec) / static_cast<double>(MIB));
}

auto format_duration(uint64_t seconds) -> std::string {
    const auto hours = seconds / 3'600;
    const auto minutes = (seconds % 3'600) / 60;
    const auto secs = seconds % 60;
    if (hours > 0) {
        return std::format("{}h {:02d}m {:02d}s", hours, minutes, secs);
    }
    if (minutes > 0) {
        return std::format("{}m {:02d}s", minutes, secs);
    }
    return std::format("{}s", secs);
}

auto verification_label(const WipeCertificateData& data) -> std::string {
    if (!data.verification_enabled) {
        return "not requested";
    }
    return data.verification_passed ? "passed" : "FAILED";
}

auto device_basename(std::string_view path) -> std::string {
    const auto pos = path.rfind('/');
    auto name = std::string{pos == std::string_view::npos ? path : path.substr(pos + 1)};
    // Keep file names shell- and glob-friendly
    std::ranges::replace(name, '/', '_');
    return name;
}

}  // namespace

auto iso8601_utc(std::chrono::system_clock::time_point time) -> std::string {
    return std::format("{:%Y-%m-%dT%H:%M:%SZ}", std::chrono::floor<std::chrono::seconds>(time));
}

auto certificate_timestamp(std::chrono::system_clock::time_point time) -> std::string {
    return std::format("{:%Y%m%d-%H%M%S}", std::chrono::floor<std::chrono::seconds>(time));
}

void apply_wipe_result(WipeCertificateData& data, const WipeProgress& progress) {
    data.outcome = wipe_outcome(progress);
    data.verification_enabled = progress.verification_enabled;
    data.verification_passed = progress.verification_passed;
    data.bad_block_count = progress.bad_block_count;
}

void apply_wipe_plan(WipeCertificateData& data, const WipePlan& plan) {
    const auto& disk = plan.device.disk;
    data.plan_id = plan.id;
    data.device_path = disk.path;
    data.model = disk.model;
    data.serial = disk.serial;
    data.size_bytes = disk.size_bytes;
    data.is_partition = disk.is_partition;
    data.parent_disk = disk.parent_disk;
    data.device_number = plan.device.device_number;
    data.disk_sequence = plan.device.disk_sequence;
    data.partition_start = plan.device.partition_start;
    data.firmware_method = plan.firmware.method;
    data.erase_scope = plan.firmware.scope;
    data.affected_devices = plan.targets;
}

auto wipe_certificate_json(const WipeCertificateData& data) -> std::string {
    std::string json;
    json += "{\n";
    json += "  \"type\": \"storage-wiper-certificate\",\n";
    json += std::format("  \"tool_version\": \"{}\",\n", json_escape(data.tool_version));
    json += std::format("  \"outcome\": \"{}\",\n", outcome_name(data.outcome));
    json += std::format("  \"success\": {},\n",
                        data.outcome == WipeOutcome::SUCCESS ? "true" : "false");
    json += std::format("  \"plan_id\": \"{}\",\n", json_escape(data.plan_id));
    json += std::format("  \"firmware_method\": \"{}\",\n", json_escape(data.firmware_method));
    json += std::format("  \"erase_scope\": \"{}\",\n", json_escape(data.erase_scope));
    json += "  \"affected_devices\": [";
    for (size_t i = 0; i < data.affected_devices.size(); ++i) {
        const auto& target = data.affected_devices[i];
        if (i != 0)
            json += ",";
        json += std::format("{{\"path\":\"{}\",\"model\":\"{}\",\"serial\":\"{}\",\"size_bytes\":{}"
                            ",\"device_number\":{},\"disk_sequence\":{},\"partition_start\":{}}}",
                            json_escape(target.disk.path), json_escape(target.disk.model),
                            json_escape(target.disk.serial), target.disk.size_bytes,
                            target.device_number, target.disk_sequence, target.partition_start);
    }
    json += "],\n";
    json += "  \"device\": {\n";
    json += std::format("    \"path\": \"{}\",\n", json_escape(data.device_path));
    json += std::format("    \"model\": \"{}\",\n", json_escape(data.model));
    json += std::format("    \"serial\": \"{}\",\n", json_escape(data.serial));
    json += std::format("    \"size_bytes\": {},\n", data.size_bytes);
    json += std::format("    \"device_number\": {},\n", data.device_number);
    json += std::format("    \"disk_sequence\": {},\n", data.disk_sequence);
    json += std::format("    \"partition_start\": {},\n", data.partition_start);
    json += std::format("    \"is_partition\": {},\n", data.is_partition ? "true" : "false");
    json += std::format("    \"parent_disk\": \"{}\"\n", json_escape(data.parent_disk));
    json += "  },\n";
    json += "  \"wipe\": {\n";
    json += std::format("    \"algorithm\": \"{}\",\n", json_escape(data.algorithm_name));
    json += std::format("    \"nist_category\": \"{}\",\n", json_escape(data.nist_category));
    json += std::format("    \"passes\": {},\n", data.total_passes);
    json += std::format("    \"started_at\": \"{}\",\n", json_escape(data.started_at));
    json += std::format("    \"completed_at\": \"{}\",\n", json_escape(data.completed_at));
    json += std::format("    \"duration_seconds\": {},\n", data.duration_seconds);
    json += std::format("    \"peak_speed_bytes_per_sec\": {},\n", data.peak_speed_bytes_per_sec);
    json += std::format("    \"bad_block_count\": {}\n", data.bad_block_count);
    json += "  },\n";
    json += "  \"verification\": {\n";
    json += std::format("    \"enabled\": {},\n", data.verification_enabled ? "true" : "false");
    json += std::format("    \"passed\": {}\n", data.verification_passed ? "true" : "false");
    json += "  }\n";
    json += "}\n";
    return json;
}

auto wipe_certificate_text(const WipeCertificateData& data) -> std::string {
    const std::string rule(64, '=');
    const std::string thin(64, '-');

    std::string text;
    text += rule + "\n";
    text += "WIPE CERTIFICATE\n";
    text += std::format("Generated by Storage Wiper {}\n", data.tool_version);
    text += rule + "\n";
    text += std::format("Status:               {}\n", outcome_name(data.outcome));
    text += std::format("Device:               {}\n", data.device_path);
    text +=
        std::format("Scope:                {}\n",
                    !data.erase_scope.empty()
                        ? data.erase_scope
                        : (data.is_partition ? "partition of " + data.parent_disk : "whole disk"));
    text += std::format("Model:                {}\n", data.model.empty() ? "Unknown" : data.model);
    text +=
        std::format("Serial:               {}\n", data.serial.empty() ? "Unknown" : data.serial);
    text += std::format("Size:                 {} ({} bytes)\n", format_size(data.size_bytes),
                        data.size_bytes);
    text += std::format("Plan:                 {}\n", data.plan_id);
    text += std::format("Method:               {}\n", data.firmware_method);
    text += std::format("Kernel device:        {} (sequence {}, partition start {})\n",
                        data.device_number, data.disk_sequence, data.partition_start);
    for (const auto& target : data.affected_devices) {
        text += std::format("Affected device:      {} / {} / serial {} / {} bytes / kernel {} / "
                            "sequence {} / partition start {}\n",
                            target.disk.path, target.disk.model, target.disk.serial,
                            target.disk.size_bytes, target.device_number, target.disk_sequence,
                            target.partition_start);
    }
    text += std::format("Algorithm:            {}\n", data.algorithm_name);
    text += std::format("Sanitization:         {}\n", data.nist_category);
    text += std::format("Passes:               {}\n", data.total_passes);
    text += std::format("Started (UTC):        {}\n", data.started_at);
    text += std::format("Completed (UTC):      {}\n", data.completed_at);
    text += std::format("Duration:             {}\n", format_duration(data.duration_seconds));
    text += std::format("Peak speed:           {}\n", format_speed(data.peak_speed_bytes_per_sec));
    text += std::format("Verification:         {}\n", verification_label(data));
    if (data.bad_block_count > 0) {
        text += std::format("Bad sectors:          {} could not be overwritten\n",
                            data.bad_block_count);
    }
    text += thin + "\n";
    text += "This certificate records a sanitization operation performed by Storage\n";
    text += "Wiper at the time shown above. Overwrite algorithms correspond to the\n";
    text += "NIST SP 800-88 \"Clear\" category; firmware erase corresponds to \"Purge\".\n";
    return text;
}

auto wipe_certificate_default_dir() -> std::filesystem::path {
    namespace fs = std::filesystem;

    if (const char* xdg = std::getenv("XDG_DATA_HOME"); xdg != nullptr && *xdg != '\0') {
        return fs::path{xdg} / "storage-wiper" / "certificates";
    }
    if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        return fs::path{home} / ".local" / "share" / "storage-wiper" / "certificates";
    }
    return {};
}

auto write_certificate_to_base(const std::filesystem::path& base, const WipeCertificateData& data)
    -> std::expected<std::filesystem::path, std::string> {
    namespace fs = std::filesystem;

    std::error_code ec;
    if (base.has_parent_path()) {
        fs::create_directories(base.parent_path(), ec);
        if (ec) {
            return std::unexpected(
                std::format("cannot create {}: {}", base.parent_path().string(), ec.message()));
        }
    }

    // Stage both outputs before publishing either. Never truncate an existing
    // audit record. JSON is the commit marker and is published last.
    struct StagedFile {
        std::string path;
        ~StagedFile() {
            if (!path.empty())
                ::unlink(path.c_str());
        }
        bool write_contents(const std::string& destination, std::string_view contents) {
            auto pattern = destination + ".XXXXXX";
            const int fd = ::mkostemp(pattern.data(), O_CLOEXEC);
            if (fd < 0)
                return false;
            path = std::move(pattern);
            while (!contents.empty()) {
                const auto count = ::write(fd, contents.data(), contents.size());
                if (count < 0 && errno == EINTR)
                    continue;
                if (count <= 0)
                    break;
                contents.remove_prefix(static_cast<size_t>(count));
            }
            const bool flushed = contents.empty() && ::fsync(fd) == 0;
            return ::close(fd) == 0 && flushed;
        }
        bool publish(const std::string& destination) {
            if (::renameat2(AT_FDCWD, path.c_str(), AT_FDCWD, destination.c_str(),
                            RENAME_NOREPLACE) != 0)
                return false;
            path.clear();
            return true;
        }
    };
    const auto json_path = base.string() + ".json";
    const auto text_path = base.string() + ".txt";
    StagedFile json, text;
    if (!json.write_contents(json_path, wipe_certificate_json(data)) ||
        !text.write_contents(text_path, wipe_certificate_text(data))) {
        return std::unexpected("cannot stage certificate at " + base.string());
    }
    if (!text.publish(text_path))
        return std::unexpected("cannot create " + text_path + " without replacing existing files");
    if (!json.publish(json_path)) {
        if (::unlink(text_path.c_str()) != 0)
            return std::unexpected("incomplete certificate at " + text_path);
        return std::unexpected("cannot create " + json_path + " without replacing existing files");
    }

    return base;
}

auto write_wipe_certificate(const std::filesystem::path& directory, const WipeCertificateData& data)
    -> std::expected<std::filesystem::path, std::string> {
    namespace fs = std::filesystem;

    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec) {
        return std::unexpected(
            std::format("cannot create {}: {}", directory.string(), ec.message()));
    }

    const auto base =
        directory / std::format("wipe-{}-{}",
                                certificate_timestamp(std::chrono::system_clock::now()),
                                device_basename(data.device_path));
    return write_certificate_to_base(base, data);
}

}  // namespace util
