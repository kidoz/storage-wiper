/**
 * @file VerificationHelper.hpp
 * @brief Utility functions for verifying wipe operations
 */

#pragma once

#include "models/WipeTypes.hpp"

#include <glib.h>

#include <atomic>
#include <cstdint>
#include <memory>

namespace verification {

/**
 * @brief Verify that a device contains all zeros
 * @param fd File descriptor (opened for reading)
 * @param size Device size in bytes
 * @param callback Progress callback
 * @param cancel_flag Cancellation flag
 * @return true if all bytes are zero
 */
[[nodiscard]] auto verify_zeros(int fd, uint64_t size, ProgressCallback callback,
                                const std::atomic<bool>& cancel_flag) -> bool;

/**
 * @brief Verify that a device contains a repeating byte pattern
 * @param fd File descriptor (opened for reading)
 * @param size Device size in bytes
 * @param pattern Expected byte value
 * @param callback Progress callback
 * @param cancel_flag Cancellation flag
 * @return true if all bytes match the pattern
 */
[[nodiscard]] auto verify_pattern(int fd, uint64_t size, uint8_t pattern, ProgressCallback callback,
                                  const std::atomic<bool>& cancel_flag) -> bool;

using Checksum = std::unique_ptr<GChecksum, decltype(&g_checksum_free)>;

[[nodiscard]] auto verify_digest(int fd, uint64_t size, const std::string& expected,
                                 ProgressCallback callback, const std::atomic<bool>& cancel_flag)
    -> bool;

}  // namespace verification
