#include "viewmodels/WipeJobTracker.hpp"

#include "mocks/MockWipeService.hpp"
#include "viewmodels/WipeCertificateWriter.hpp"

#include <gtest/gtest.h>

namespace {
auto make_plan(const std::string& id) -> WipePlan {
    WipePlan plan;
    plan.id = id;
    plan.device.disk.path = "/dev/test";
    plan.device.disk.serial = "confirmed";
    plan.firmware.cancellable = true;
    return plan;
}

TEST(WipeJobTrackerTest, DelayedFailureCannotRemoveReplacementJob) {
    WipeJobTracker jobs;
    const auto original = make_plan("first");
    const auto replacement = make_plan("second");
    const auto& path = original.device.disk.path;
    ASSERT_TRUE(jobs.start(original));
    ASSERT_TRUE(jobs.finish(path, original.id, WipeOutcome::UNKNOWN));
    ASSERT_TRUE(jobs.start(replacement));
    EXPECT_FALSE(jobs.update(path, original.id, {}));
    EXPECT_FALSE(jobs.finish(path, original.id, WipeOutcome::UNKNOWN));
    EXPECT_EQ(jobs.cancellable_id(path), replacement.id);
}

TEST(WipeJobTrackerTest, RestoredCompletionMergesTimingWithoutReplacingConfirmedDevice) {
    WipeJobTracker jobs;
    WipeJobSnapshot snapshot;
    snapshot.plan = make_plan("job");
    const auto& path = snapshot.plan.device.disk.path;
    ASSERT_TRUE(jobs.start(snapshot.plan));
    snapshot.plan.device.disk.serial = "changed";
    snapshot.started_at_unix = 100;
    snapshot.completed_at_unix = 150;
    snapshot.progress.is_complete = true;
    snapshot.peak_speed_bytes_per_sec = 4'096;
    ASSERT_EQ(jobs.restore(snapshot), WipeJobTracker::RestoreResult::FINISH_ACTIVE);
    const auto result = jobs.finish(path, snapshot.plan.id, WipeOutcome::SUCCESS);
    if (!result || !result->completed_at) {
        FAIL() << "Missing restored job or completion time";
    }
    EXPECT_EQ(result->plan.device.disk.serial, "confirmed");
    EXPECT_EQ(*result->completed_at - result->started_at, std::chrono::seconds{50});
    EXPECT_EQ(result->peak_speed, 4'096u);
    EXPECT_EQ(jobs.restore(snapshot), WipeJobTracker::RestoreResult::IGNORE);
}

TEST(WipeCertificateWriterTest, RequiresKnownSuccessAndConfiguredDirectory) {
    WipeCertificateWriter writer;
    WipeActivity activity;
    activity.plan = make_plan("job");
    WipeProgress progress;
    progress.is_complete = true;
    auto service = MockWipeService::CreateNiceMock();
    EXPECT_FALSE(writer.write(activity, progress, *service));
    writer.set_directory("/dev/null");
    EXPECT_CALL(*service, get_algorithm_name(testing::_)).Times(0);
    progress.reported_outcome = WipeOutcome::UNKNOWN;
    EXPECT_FALSE(writer.write(activity, progress, *service));
    progress.reported_outcome.reset();
    progress.bad_block_count = 1;
    EXPECT_FALSE(writer.write(activity, progress, *service));
}
}  // namespace
