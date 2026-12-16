#include "algorithms/RandomFillAlgorithm.hpp"

#include "algorithms/VerificationHelper.hpp"
#include "models/WipeTypes.hpp"
#include "util/RandomBuffer.hpp"
#include "util/WriteHelpers.hpp"

#include <algorithm>
#include <vector>

bool RandomFillAlgorithm::execute(int fd, uint64_t size, ProgressCallback callback,
                                  const std::atomic<bool>& cancel_flag) {
    expected_digest_.clear();
    verification::Checksum digest{capture_digest_ ? g_checksum_new(G_CHECKSUM_SHA256) : nullptr,
                                  g_checksum_free};
    // Handle zero-size case
    if (size == 0) {
        return true;
    }

    std::vector<uint8_t> buffer(BUFFER_SIZE);
    uint64_t written = 0;
    uint64_t bad_blocks = 0;

    while (written < size && !cancel_flag.load()) {
        // Generate fresh random data for each buffer efficiently
        util::RandomBufferGenerator::fill(buffer);

        size_t to_write = std::min(static_cast<uint64_t>(BUFFER_SIZE), size - written);
        uint64_t bad = 0;
        const auto result = util::write_with_bad_sector_tolerance(
            fd, std::span<const uint8_t>(buffer.data(), to_write), bad);

        if (result == 0) {
            return false;
        }
        bad_blocks += bad;

        if (digest)
            g_checksum_update(digest.get(), buffer.data(), static_cast<gssize>(to_write));
        written += result;

        if (callback) {
            WipeProgress progress{};
            progress.bytes_written = written;
            progress.total_bytes = size;
            progress.current_pass = 1;
            progress.total_passes = 1;
            progress.percentage =
                (static_cast<double>(written) / static_cast<double>(size)) * 100.0;
            progress.status = "Writing random data...";
            progress.bad_block_count = bad_blocks;
            callback(progress);
        }
    }

    if (digest && written == size && !cancel_flag.load())
        expected_digest_ = g_checksum_get_string(digest.get());
    return !cancel_flag.load();
}

bool RandomFillAlgorithm::verify(int fd, uint64_t size, ProgressCallback callback,
                                 const std::atomic<bool>& cancel_flag) {
    return verification::verify_digest(fd, size, expected_digest_, std::move(callback),
                                       cancel_flag);
}
