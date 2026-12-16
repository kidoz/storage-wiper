/**
 * @file DoD522022MAlgorithm.hpp
 * @brief US Department of Defense 5220.22-M wipe algorithm implementation
 */

#pragma once

#include "IWipeAlgorithm.hpp"
#include "algorithms/VerificationHelper.hpp"

#include <span>

/**
 * @class DoD522022MAlgorithm
 * @brief DoD 5220.22-M 3-pass standard algorithm
 */
class DoD522022MAlgorithm : public IWipeAlgorithm {
public:
    explicit DoD522022MAlgorithm(bool verify = true) : capture_digest_(verify) {}
    bool execute(int fd, uint64_t size, ProgressCallback callback,
                 const std::atomic<bool>& cancel_flag) override;

    std::string get_name() const override { return "DoD 5220.22-M"; }

    std::string get_description() const override {
        return "US Department of Defense 3-pass standard";
    }

    int get_pass_count() const override { return 3; }

    bool is_ssd_compatible() const override { return false; }

    bool supports_verification() const override { return true; }

    bool verify(int fd, uint64_t size, ProgressCallback callback,
                const std::atomic<bool>& cancel_flag) override;

private:
    bool capture_digest_;
    std::string expected_digest_;
    static constexpr size_t BUFFER_SIZE = 1'024UL * 1'024UL;  // 1MB buffer

    bool write_pattern(int fd, uint64_t size, std::span<const uint8_t> pattern,
                       ProgressCallback callback, int pass, int total_passes,
                       const std::atomic<bool>& cancel_flag);
};
