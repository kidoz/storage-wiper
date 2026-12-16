#include "viewmodels/WipeJobTracker.hpp"

#include <algorithm>
#include <utility>

auto WipeActivity::from_snapshot(const WipeJobSnapshot& job) -> WipeActivity {
    using namespace std::chrono;
    WipeActivity activity;
    activity.plan = job.plan;
    activity.started_at = system_clock::time_point{seconds{job.started_at_unix}};
    const auto elapsed =
        std::max(system_clock::duration::zero(), system_clock::now() - activity.started_at);
    activity.started_steady = steady_clock::now() - elapsed;
    if (job.completed_at_unix > 0)
        activity.completed_at = system_clock::time_point{seconds{job.completed_at_unix}};
    activity.peak_speed = std::max(job.peak_speed_bytes_per_sec, job.progress.speed_bytes_per_sec);
    return activity;
}

auto WipeJobTracker::start(const WipePlan& plan) -> bool {
    return active_.try_emplace(plan.device.disk.path, plan).second;
}

auto WipeJobTracker::restore(const WipeJobSnapshot& job) -> RestoreResult {
    if (completed_ids_.contains(job.plan.id))
        return RestoreResult::IGNORE;
    const auto& path = job.plan.device.disk.path;
    const auto it = active_.find(path);
    if (!job.progress.is_complete) {
        if (it != active_.end())
            return RestoreResult::IGNORE;
        active_.emplace(path, WipeActivity::from_snapshot(job));
        return RestoreResult::OBSERVE;
    }
    if (it != active_.end() && it->second.plan.id == job.plan.id) {
        // Preserve the confirmed device identity while merging helper timing and throughput.
        const auto restored = WipeActivity::from_snapshot(job);
        auto& current = it->second;
        current.completed_at = restored.completed_at;
        if (job.started_at_unix > 0) {
            current.started_at = restored.started_at;
            current.started_steady = restored.started_steady;
        }
        current.peak_speed = std::max(restored.peak_speed, current.peak_speed);
        return RestoreResult::FINISH_ACTIVE;
    }
    // Historical records never claim the device path.
    if (wipe_outcome(job.progress) != WipeOutcome::UNKNOWN)
        completed_ids_.insert(job.plan.id);
    return RestoreResult::HISTORY;
}

auto WipeJobTracker::update(const std::string& path, const std::string& id,
                            const WipeProgress& progress) -> bool {
    const auto it = active_.find(path);
    if (it == active_.end() || it->second.plan.id != id)
        return false;
    it->second.peak_speed = std::max(it->second.peak_speed, progress.speed_bytes_per_sec);
    return true;
}

auto WipeJobTracker::finish(const std::string& path, const std::string& id, WipeOutcome outcome)
    -> std::optional<WipeActivity> {
    const auto it = active_.find(path);
    if (it == active_.end() || it->second.plan.id != id)
        return std::nullopt;
    if (outcome != WipeOutcome::UNKNOWN && outcome != WipeOutcome::IN_PROGRESS)
        completed_ids_.insert(id);
    return std::move(active_.extract(it).mapped());
}

auto WipeJobTracker::cancellable_id(const std::string& path) const -> std::optional<std::string> {
    const auto it = active_.find(path);
    if (it == active_.end() || !it->second.plan.firmware.cancellable)
        return std::nullopt;
    return it->second.plan.id;
}

auto WipeJobTracker::has_uncancellable() const -> bool {
    return std::ranges::any_of(
        active_, [](const auto& entry) { return !entry.second.plan.firmware.cancellable; });
}

auto WipeJobTracker::active_plans() const -> std::vector<ActiveJob> {
    std::vector<ActiveJob> plans;
    plans.reserve(active_.size());
    for (const auto& [path, activity] : active_)
        plans.push_back({activity.plan.id, activity.plan.firmware.cancellable});
    return plans;
}
