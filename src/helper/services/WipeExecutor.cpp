#include "helper/services/WipeExecutor.hpp"

#include "algorithms/ATASecureEraseAlgorithm.hpp"
#include "helper/services/DeviceIdentity.hpp"
#include "models/WipeTypes.hpp"
#include "util/FileDescriptor.hpp"
#include "util/Logger.hpp"

#include <system_error>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// System headers
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

// Linux-specific headers
#include <linux/fs.h>

namespace fs = std::filesystem;

namespace {

/**
 * @brief Progress tracker that calculates speed and ETA
 *
 * Wraps a progress callback to add speed and ETA calculations
 * using a rolling average of recent write speeds.
 *
 * @note This class is NOT thread-safe. It is designed to be used
 *       exclusively from a single thread (the wipe worker thread).
 *       Do not share instances between threads or call methods
 *       concurrently.
 */
class ProgressTracker {
public:
    explicit ProgressTracker(ProgressCallback callback)
        : callback_(std::move(callback)), last_update_time_(std::chrono::steady_clock::now()),
          last_bytes_written_(0) {}

    void report(WipeProgress progress) {
        if (!callback_)
            return;

        auto now = std::chrono::steady_clock::now();

        // Calculate speed using time since last update
        auto elapsed_since_update =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_update_time_).count();

        if (elapsed_since_update >= MIN_UPDATE_INTERVAL_MS &&
            progress.bytes_written > last_bytes_written_) {
            uint64_t bytes_delta = progress.bytes_written - last_bytes_written_;
            double seconds = static_cast<double>(elapsed_since_update) / 1000.0;

            if (seconds > 0) {
                auto current_speed =
                    static_cast<uint64_t>(static_cast<double>(bytes_delta) / seconds);

                // Add to rolling average
                speed_samples_.push_back(current_speed);
                if (speed_samples_.size() > MAX_SAMPLES) {
                    speed_samples_.pop_front();
                }

                // Calculate average speed
                uint64_t total_speed = 0;
                for (auto sample : speed_samples_) {
                    total_speed += sample;
                }
                progress.speed_bytes_per_sec = total_speed / speed_samples_.size();

                // Calculate ETA
                if (progress.speed_bytes_per_sec > 0 &&
                    progress.total_bytes > progress.bytes_written) {
                    uint64_t remaining_bytes = progress.total_bytes - progress.bytes_written;
                    // Account for remaining passes
                    if (progress.total_passes > progress.current_pass) {
                        remaining_bytes +=
                            progress.total_bytes *
                            static_cast<uint64_t>(progress.total_passes - progress.current_pass);
                    }
                    progress.estimated_seconds_remaining =
                        static_cast<int64_t>(remaining_bytes / progress.speed_bytes_per_sec);
                }

                last_update_time_ = now;
                last_bytes_written_ = progress.bytes_written;
            }
        } else if (!speed_samples_.empty()) {
            // Use last known speed between updates
            uint64_t total_speed = 0;
            for (auto sample : speed_samples_) {
                total_speed += sample;
            }
            progress.speed_bytes_per_sec = total_speed / speed_samples_.size();

            if (progress.speed_bytes_per_sec > 0 && progress.total_bytes > progress.bytes_written) {
                uint64_t remaining_bytes = progress.total_bytes - progress.bytes_written;
                if (progress.total_passes > progress.current_pass) {
                    remaining_bytes +=
                        progress.total_bytes *
                        static_cast<uint64_t>(progress.total_passes - progress.current_pass);
                }
                progress.estimated_seconds_remaining =
                    static_cast<int64_t>(remaining_bytes / progress.speed_bytes_per_sec);
            }
        }

        callback_(progress);
    }

private:
    static constexpr size_t MAX_SAMPLES = 10;               // Rolling average window
    static constexpr int64_t MIN_UPDATE_INTERVAL_MS = 100;  // Minimum ms between speed calculations

    ProgressCallback callback_;
    std::chrono::steady_clock::time_point last_update_time_;
    uint64_t last_bytes_written_;
    std::deque<uint64_t> speed_samples_;
};

/**
 * @brief Resolve the kernel name of the disk that owns a device
 *
 * For whole disks this is the device's own name; for partitions it is found
 * via the sysfs layout (/sys/block/<disk>/<partition>).
 */
auto parent_disk_name(const std::string& device_path) -> std::string {
    const auto name = fs::path{device_path}.filename().string();

    std::error_code ec;
    if (fs::exists(std::format("/sys/block/{}/queue/rotational", name), ec)) {
        return name;
    }

    std::error_code iter_ec;
    for (fs::directory_iterator it{"/sys/block", iter_ec}, end; it != end && !iter_ec;
         it.increment(iter_ec)) {
        std::error_code ec2;
        if (fs::exists(it->path() / name / "partition", ec2) && !ec2) {
            return it->path().filename().string();
        }
    }
    return name;
}

/**
 * @brief Check whether the device is an SSD (non-rotational media)
 */
auto is_non_rotational_device(const std::string& device_path) -> bool {
    std::ifstream file{
        std::format("/sys/block/{}/queue/rotational", parent_disk_name(device_path))};
    if (!file) {
        return false;  // unknown: do not touch the device with discards
    }
    int rotational = 1;
    file >> rotational;
    return rotational == 0;
}

/**
 * @brief Issue BLKDISCARD over the whole device to restore SSD performance
 *
 * Runs after a successful wipe (and its verification, if any), so the
 * discard can never hide wipe results from the read-back. Failures are
 * non-fatal: devices and bridges that do not support discard are simply
 * skipped.
 *
 * @return true when at least the first discard was accepted
 */
auto issue_trim_if_ssd(int fd, const std::string& disk_path, uint64_t device_size) -> bool {
    if (device_size == 0 || !is_non_rotational_device(disk_path)) {
        return false;
    }

    constexpr uint64_t DISCARD_CHUNK = 1'073'741'824ULL;  // 1 GiB per request
    uint64_t offset = 0;
    bool supported = true;

    while (offset < device_size) {
        const uint64_t range[2] = {offset, std::min(DISCARD_CHUNK, device_size - offset)};
        if (ioctl(fd, BLKDISCARD, range) != 0) {
            supported = false;
            break;
        }
        offset += range[1];
    }

    if (supported) {
        LOG_INFO("WipeService",
                 std::format("BLKDISCARD issued for {} ({} bytes)", disk_path, device_size));
    }
    return supported;
}

auto build_completion_status(WipeOutcome outcome, bool verify, bool verified, uint64_t bad_blocks,
                             bool trim_issued) -> WipeProgress {
    WipeProgress result{};
    result.is_complete = true;
    result.reported_outcome = outcome;
    result.has_error = outcome != WipeOutcome::SUCCESS;
    result.percentage = 100.0;
    result.verification_enabled = verify;
    result.verification_passed = verified;
    result.bad_block_count = bad_blocks;
    switch (outcome) {
        case WipeOutcome::SUCCESS:
            result.status = verify ? "Wipe and verification completed successfully."
                                   : "Wipe completed successfully.";
            break;
        case WipeOutcome::CANCELLED:
            result.percentage = 0;
            result.status = "Operation cancelled";
            result.error_message = "Operation was cancelled by user";
            break;
        case WipeOutcome::VERIFICATION_CANCELLED:
            result.status = "Wipe completed, verification cancelled";
            result.error_message = "Verification cancelled after writing completed";
            break;
        case WipeOutcome::VERIFICATION_FAILED:
            result.status = "Wipe completed but verification failed";
            result.error_message = "Verification failed: read error or data mismatch";
            break;
        case WipeOutcome::UNWRITABLE_SECTORS:
            result.status = verify ? "Wipe and verification completed with unwritable sectors"
                                   : "Wipe completed with unwritable sectors";
            result.error_message = std::format("{} bad sectors could not be overwritten; data in "
                                               "them may survive an overwrite wipe.",
                                               bad_blocks);
            break;
        default:
            result.percentage = 0;
            result.status = "Wipe operation failed";
            result.error_message = result.status;
            break;
    }
    if (trim_issued)
        result.status += " TRIM/discard issued.";
    return result;
}

void claim_devices(const std::vector<std::string>& targets, const std::optional<WipePlan>& plan,
                   std::vector<util::FileDescriptor>& claims) {
    for (const auto& target : targets) {
        claims.emplace_back(
            open(target.c_str(), O_RDWR | O_SYNC | O_EXCL | O_NOFOLLOW | O_CLOEXEC));
        if (!claims.back()) {
            const int error = errno;
            throw std::system_error(error, std::generic_category(),
                                    "Cannot exclusively claim " + target);
        }
        if (plan) {
            const auto& identity = plan->targets.at(claims.size() - 1);
            if (auto valid = device_identity::validate(claims.back().get(), identity); !valid) {
                throw std::runtime_error(valid.error().message);
            }
        }
    }
}

void validate_firmware(int fd, const std::string& disk_path, const FirmwarePlan& confirmed) {
    if (confirmed.scope == "nvme-subsystem") {
        if (auto topology = device_identity::validate_firmware_topology(disk_path); !topology) {
            throw std::runtime_error(topology.error().message);
        }
    }
    auto firmware = ATASecureEraseAlgorithm::prepare_firmware(fd, disk_path);
    if (!firmware || *firmware != confirmed) {
        throw std::runtime_error("Firmware method or scope changed; confirm again");
    }
}

}  // namespace

void WipeExecutor::operator()(const std::vector<std::string>& targets,
                              const std::atomic<bool>& cancel_requested) const {
    const bool requires_device_access = algorithm->requires_device_access();
    WipeOutcome outcome = WipeOutcome::WIPE_FAILED;
    bool wipe_result = false;
    bool verify_result = false;
    bool trim_issued = false;
    uint64_t device_size = 0;
    WipeProgress last_write{};
    std::string error_message;
    ProgressTracker tracker(callback);
    auto tracked_callback = [&](const WipeProgress& progress) {
        WipeProgress p = progress;
        if (!p.error_message.empty()) {
            error_message = p.error_message;
        }
        if (!p.verification_in_progress && !p.has_error) {
            last_write = p;
        }
        p.is_complete = false;
        p.verification_enabled = verify;
        p.bad_block_count = last_write.bad_block_count;
        tracker.report(p);
    };

    // Retain every exclusive claim through verification and completion.
    // Prepared firmware operations use these same descriptors.
    std::vector<util::FileDescriptor> claims;
    try {
        claim_devices(targets, plan, claims);
        const int fd = claims.front().get();
        if (ioctl(fd, BLKGETSIZE64, &device_size) == -1 || device_size == 0) {
            throw std::runtime_error("Failed to get a nonzero device size");
        }
        if (!cancel_requested.load()) {
            if (plan && requires_device_access) {
                validate_firmware(fd, disk_path, plan->firmware);
                // Firmware execution uses this retained, validated claim;
                // no pathname is reopened after identity validation.
                wipe_result =
                    dynamic_cast<ATASecureEraseAlgorithm&>(*algorithm)
                        .execute_prepared(fd, plan->firmware, tracked_callback, cancel_requested);
            } else {
                wipe_result =
                    requires_device_access
                        ? algorithm->execute_on_device(disk_path, device_size, tracked_callback,
                                                       cancel_requested)
                        : algorithm->execute(fd, device_size, tracked_callback, cancel_requested);
            }
            if (!requires_device_access && fsync(fd) != 0) {
                throw std::system_error(errno, std::generic_category(),
                                        "Failed to flush data to disk");
            }
        }

        // A late cancellation cannot undo an already completed operation.
        if (!wipe_result) {
            outcome = cancel_requested.load() ? WipeOutcome::CANCELLED : WipeOutcome::WIPE_FAILED;
        } else if (verify) {
            outcome = WipeOutcome::VERIFICATION_FAILED;
            if (!cancel_requested.load()) {
                auto verify_callback = [&](const WipeProgress& progress) {
                    WipeProgress p = progress;
                    p.verification_in_progress = true;
                    p.status = "Verifying wipe...";
                    tracked_callback(p);
                };
                verify_result =
                    algorithm->verify(fd, device_size, verify_callback, cancel_requested);
            }
            if (verify_result)
                outcome = WipeOutcome::SUCCESS;
            else if (cancel_requested.load())
                outcome = WipeOutcome::VERIFICATION_CANCELLED;
        } else {
            outcome = WipeOutcome::SUCCESS;
        }
        if (outcome == WipeOutcome::SUCCESS && last_write.bad_block_count > 0)
            outcome = WipeOutcome::UNWRITABLE_SECTORS;
        if ((outcome == WipeOutcome::SUCCESS || outcome == WipeOutcome::UNWRITABLE_SECTORS) &&
            !cancel_requested.load()) {
            trim_issued = issue_trim_if_ssd(fd, disk_path, device_size);
        }
    } catch (const std::exception& error) {
        error_message = error.what();
        if (outcome != WipeOutcome::VERIFICATION_FAILED)
            outcome = WipeOutcome::WIPE_FAILED;
    }

    auto final_progress = build_completion_status(outcome, verify, verify_result,
                                                  last_write.bad_block_count, trim_issued);
    final_progress.total_bytes = device_size;
    final_progress.bytes_written = last_write.bytes_written;
    final_progress.total_passes = algorithm->get_pass_count();
    final_progress.current_pass = last_write.current_pass;
    if (final_progress.has_error && !error_message.empty()) {
        final_progress.error_message = error_message;
    }
    tracker.report(final_progress);
}
