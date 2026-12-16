#include "algorithms/DoD522022MAlgorithm.hpp"

#include "algorithms/VerificationHelper.hpp"
#include "models/WipeTypes.hpp"
#include "util/RandomBuffer.hpp"
#include "util/WriteHelpers.hpp"

#include <unistd.h>

#include <algorithm>
#include <format>
#include <string>
#include <vector>

bool DoD522022MAlgorithm::execute(int fd, uint64_t size, ProgressCallback callback,
                                  const std::atomic<bool>& cancel_flag) {
    expected_digest_.clear();
    verification::Checksum digest{capture_digest_ ? g_checksum_new(G_CHECKSUM_SHA256) : nullptr,
                                  g_checksum_free};
    // Handle zero-size case
    if (size == 0) {
        return true;
    }

    // Pass 1: Zero fill
    std::vector<uint8_t> zeros(BUFFER_SIZE, 0x00);
    if (!write_pattern(fd, size, zeros, callback, 1, 3, cancel_flag)) {
        return false;
    }
    if (lseek(fd, 0, SEEK_SET) == -1)
        return false;

    // Pass 2: Ones fill
    std::vector<uint8_t> ones(BUFFER_SIZE, 0xFF);
    if (!write_pattern(fd, size, ones, callback, 2, 3, cancel_flag)) {
        return false;
    }
    if (lseek(fd, 0, SEEK_SET) == -1)
        return false;

    // Pass 3: Random data
    std::vector<uint8_t> random_buffer(BUFFER_SIZE);
    uint64_t written = 0;
    uint64_t bad_blocks = 0;

    while (written < size && !cancel_flag.load()) {
        // Generate fresh random data for each buffer efficiently
        util::RandomBufferGenerator::fill(random_buffer);

        size_t to_write = std::min(static_cast<uint64_t>(BUFFER_SIZE), size - written);
        uint64_t bad = 0;
        const auto result = util::write_with_bad_sector_tolerance(
            fd, std::span<const uint8_t>(random_buffer.data(), to_write), bad);

        if (result == 0) {
            return false;
        }
        bad_blocks += bad;

        if (digest)
            g_checksum_update(digest.get(), random_buffer.data(), static_cast<gssize>(to_write));
        written += result;

        if (callback) {
            WipeProgress progress{};
            progress.bytes_written = written;
            progress.total_bytes = size;
            progress.current_pass = 3;
            progress.total_passes = 3;
            progress.percentage =
                (static_cast<double>(written) / static_cast<double>(size)) * 100.0;
            progress.status = "Writing pattern (Pass 3/3)";
            progress.bad_block_count = bad_blocks;
            callback(progress);
        }
    }

    if (digest && written == size && !cancel_flag.load())
        expected_digest_ = g_checksum_get_string(digest.get());
    return !cancel_flag.load();
}

bool DoD522022MAlgorithm::verify(int fd, uint64_t size, ProgressCallback callback,
                                 const std::atomic<bool>& cancel_flag) {
    return verification::verify_digest(fd, size, expected_digest_, std::move(callback),
                                       cancel_flag);
}

bool DoD522022MAlgorithm::write_pattern(int fd, uint64_t size, std::span<const uint8_t> pattern,
                                        ProgressCallback callback, int pass, int total_passes,
                                        const std::atomic<bool>& cancel_flag) {
    uint64_t written = 0;
    uint64_t bad_blocks = 0;

    while (written < size && !cancel_flag.load()) {
        size_t to_write = std::min(pattern.size(), size - written);
        uint64_t bad = 0;
        const auto result = util::write_with_bad_sector_tolerance(
            fd, std::span<const uint8_t>(pattern.data(), to_write), bad);

        if (result == 0) {
            return false;
        }
        bad_blocks += bad;

        written += result;

        if (callback) {
            WipeProgress progress{};
            progress.bytes_written = written;
            progress.total_bytes = size;
            progress.current_pass = pass;
            progress.total_passes = total_passes;
            progress.percentage =
                (static_cast<double>(written) / static_cast<double>(size)) * 100.0;
            progress.status = std::format("Writing pattern (Pass {}/{})", pass, total_passes);
            progress.bad_block_count = bad_blocks;
            callback(progress);
        }
    }

    return !cancel_flag.load();
}
