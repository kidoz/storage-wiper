#include "viewmodels/ViewModelTasks.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>

namespace {
using namespace std::chrono_literals;

TEST(ViewModelTasksTest, ControlRunsDuringSaturationAndStoppedRequestsAreDropped) {
    ViewModelTasks tasks;
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto entered = std::make_shared<std::atomic<int>>(0);
    auto saturated = std::make_shared<std::promise<void>>();
    auto ready = saturated->get_future();
    for (int i = 0; i < 4; ++i) {
        tasks.request([entered, saturated, gate] {
            if (++*entered == 4)
                saturated->set_value();
            gate.wait();
        });
    }
    EXPECT_EQ(ready.wait_for(2s), std::future_status::ready);
    auto queued = std::make_shared<std::promise<void>>();
    auto result = queued->get_future();
    tasks.request([queued] { queued->set_value(); });
    queued.reset();
    tasks.stop_requests();
    auto control = std::make_shared<std::promise<void>>();
    auto completed = control->get_future();
    tasks.control([control] { control->set_value(); });
    EXPECT_EQ(completed.wait_for(2s), std::future_status::ready);
    release.set_value();
    // The skipped closure releases the only remaining promise without fulfilling it.
    ASSERT_EQ(result.wait_for(2s), std::future_status::ready);
    EXPECT_THROW(result.get(), std::future_error);
}

TEST(ViewModelTasksTest, DestructionDoesNotWaitForCleanupWorkOrDropIt) {
    std::promise<void> release;
    auto gate = release.get_future().share();
    auto done = std::make_shared<std::promise<bool>>();
    auto result = done->get_future();
    {
        ViewModelTasks tasks;
        tasks.control(
            [gate, done] { done->set_value(gate.wait_for(2s) == std::future_status::ready); });
    }
    release.set_value();
    ASSERT_EQ(result.wait_for(2s), std::future_status::ready);
    EXPECT_TRUE(result.get());
}
}  // namespace
