/**
 * @file RandomFillAlgorithm.hpp
 * @brief Random data fill wipe algorithm implementation
 */

#pragma once

#include "IWipeAlgorithm.hpp"
#include "algorithms/VerificationHelper.hpp"

/**
 * @class RandomFillAlgorithm
 * @brief Single-pass random data fill algorithm
 */
class RandomFillAlgorithm : public IWipeAlgorithm {
public:
    explicit RandomFillAlgorithm(bool verify = true) : capture_digest_(verify) {}
    bool execute(int fd, uint64_t size, ProgressCallback callback,
                 const std::atomic<bool>& cancel_flag) override;

    std::string get_name() const override { return "Random Data"; }

    std::string get_description() const override {
        return "Single pass overwrite with random data";
    }

    int get_pass_count() const override { return 1; }

    bool is_ssd_compatible() const override { return true; }

    bool supports_verification() const override { return true; }

    bool verify(int fd, uint64_t size, ProgressCallback callback,
                const std::atomic<bool>& cancel_flag) override;

private:
    bool capture_digest_;
    std::string expected_digest_;
    static constexpr size_t BUFFER_SIZE = 1'024UL * 1'024UL;  // 1MB buffer
};
