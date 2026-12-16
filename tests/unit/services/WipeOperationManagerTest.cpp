#include "helper/services/WipeOperationManager.hpp"

#include <gtest/gtest.h>

#include <stdexcept>
#include <utility>

namespace {
using Deadline = std::chrono::steady_clock::time_point;

TEST(WipeOperationManagerTest, InvalidAndExpiredScopesNeverLaunch) {
    WipeOperationManager manager;
    const auto factory = [](std::function<void()>) {
        ADD_FAILURE() << "Rejected reservation launched a worker";
        return std::thread{};
    };
    EXPECT_FALSE(manager.start("/dev/sda", {}, Deadline::max(), {}, factory));
    EXPECT_FALSE(manager.start("/dev/sda", {"/dev/sdb"}, Deadline::max(), {}, factory));
    EXPECT_FALSE(manager.start("/dev/sda", {"/dev/sda"}, Deadline::min(), {}, factory));
    EXPECT_FALSE(manager.is_operation_in_progress("/dev/sda"));
    EXPECT_FALSE(manager.cancel_operation("/dev/sda"));
}

TEST(WipeOperationManagerTest, FailedLaunchReleasesEntireScopeForRetry) {
    std::atomic<bool> ran{false};
    {
        WipeOperationManager manager;
        const auto fail = [](std::function<void()>) -> std::thread {
            throw std::runtime_error("worker unavailable");
        };
        EXPECT_THROW(
            manager.start("/dev/sda", {"/dev/sda", "/dev/sdb"}, Deadline::max(), {}, fail).value(),
            std::runtime_error);
        EXPECT_FALSE(manager.is_operation_in_progress("/dev/sda"));
        const auto task = [&](const auto& targets, const auto&) {
            ran.store(targets == std::vector<std::string>{"/dev/sdb1"});
        };
        ASSERT_TRUE(manager.start(
            "/dev/sdb1", {"/dev/sdb1"}, Deadline::max(), task,
            [](std::function<void()> worker) { return std::thread(std::move(worker)); }));
    }
    EXPECT_TRUE(ran.load());
}
}  // namespace
