/**
 * @file VerificationHelperTest.cpp
 * @brief Unit tests for post-wipe verification utilities.
 */

#include "algorithms/VerificationHelper.hpp"

#include "algorithms/DoD522022MAlgorithm.hpp"
#include "algorithms/RandomFillAlgorithm.hpp"
#include "fixtures/TestFixtures.hpp"

#include <gtest/gtest.h>

#include <unistd.h>

#include <span>
#include <vector>

namespace {

constexpr size_t TEST_SIZE = 256 * 1'024;  // 256 KiB

class VerificationHelperTest : public AlgorithmTestFixture {
protected:
    TempTestFile file;

    void WriteBytes(std::span<const uint8_t> bytes) {
        ASSERT_TRUE(file.valid());
        ASSERT_EQ(write(file.fd(), bytes.data(), bytes.size()), static_cast<ssize_t>(bytes.size()));
        ASSERT_TRUE(file.seek_start());
    }
};

TEST_F(VerificationHelperTest, VerifyZeros_AllZeros_Passes) {
    std::vector<uint8_t> zeros(TEST_SIZE, 0x00);
    WriteBytes(zeros);

    EXPECT_TRUE(verification::verify_zeros(file.fd(), TEST_SIZE, nullptr, cancel_flag));
}

TEST_F(VerificationHelperTest, VerifyZeros_SingleNonZeroByte_Fails) {
    std::vector<uint8_t> data(TEST_SIZE, 0x00);
    data[TEST_SIZE / 2] = 0x01;
    WriteBytes(data);

    EXPECT_FALSE(verification::verify_zeros(file.fd(), TEST_SIZE, nullptr, cancel_flag));
}

TEST_F(VerificationHelperTest, VerifyPattern_MatchingPattern_Passes) {
    std::vector<uint8_t> data(TEST_SIZE, 0xAA);
    WriteBytes(data);

    EXPECT_TRUE(verification::verify_pattern(file.fd(), TEST_SIZE, 0xAA, nullptr, cancel_flag));
}

TEST_F(VerificationHelperTest, VerifyPattern_WrongPattern_Fails) {
    std::vector<uint8_t> data(TEST_SIZE, 0xAA);
    WriteBytes(data);

    EXPECT_FALSE(verification::verify_pattern(file.fd(), TEST_SIZE, 0x55, nullptr, cancel_flag));
}

TEST_F(VerificationHelperTest, RandomFinalPassRequiresExactReadback) {
    RandomFillAlgorithm random;
    DoD522022MAlgorithm dod;
    for (IWipeAlgorithm* algorithm : std::array<IWipeAlgorithm*, 2>{&random, &dod}) {
        ASSERT_TRUE(file.seek_start());
        constexpr size_t length = 5 * TEST_SIZE + 17;
        ASSERT_TRUE(algorithm->execute(file.fd(), length, nullptr, cancel_flag));
        EXPECT_TRUE(algorithm->verify(file.fd(), length, CreateCapturingCallback(), cancel_flag));
        ASSERT_FALSE(captured_progress.empty());
        EXPECT_DOUBLE_EQ(captured_progress.back().verification_percentage, 100.0);
        std::vector<uint8_t> data(length);
        ASSERT_EQ(pread(file.fd(), data.data(), length, 0), static_cast<ssize_t>(length));
        auto different =
            std::find_if(data.begin(), data.end(), [&](auto byte) { return byte != data.front(); });
        ASSERT_NE(different, data.end());
        std::iter_swap(data.begin(), different);
        ASSERT_EQ(pwrite(file.fd(), data.data(), length, 0), static_cast<ssize_t>(length));
        EXPECT_FALSE(algorithm->verify(file.fd(), length, nullptr, cancel_flag));
    }
}

}  // namespace
