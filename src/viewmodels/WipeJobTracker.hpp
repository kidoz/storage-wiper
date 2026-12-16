#pragma once

#include "models/WipeJobSnapshot.hpp"

#include <chrono>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct WipeActivity {
    WipePlan plan;
    std::chrono::system_clock::time_point started_at = std::chrono::system_clock::now();
    std::chrono::steady_clock::time_point started_steady = std::chrono::steady_clock::now();
    std::optional<std::chrono::system_clock::time_point> completed_at;
    uint64_t peak_speed = 0;

    [[nodiscard]] static auto from_snapshot(const WipeJobSnapshot& job) -> WipeActivity;
};

// Main-context only. A path can be reused while events for a previous plan are queued.
class WipeJobTracker {
public:
    struct ActiveJob {
        std::string id;
        bool cancellable;
    };
    enum class RestoreResult {
        IGNORE,
        OBSERVE,
        FINISH_ACTIVE,
        HISTORY
    };

    [[nodiscard]] auto start(const WipePlan& plan) -> bool;
    [[nodiscard]] auto restore(const WipeJobSnapshot& job) -> RestoreResult;
    [[nodiscard]] auto update(const std::string& path, const std::string& id,
                              const WipeProgress& progress) -> bool;
    [[nodiscard]] auto finish(const std::string& path, const std::string& id, WipeOutcome outcome)
        -> std::optional<WipeActivity>;
    [[nodiscard]] auto cancellable_id(const std::string& path) const -> std::optional<std::string>;
    [[nodiscard]] auto has_uncancellable() const -> bool;
    [[nodiscard]] auto active_plans() const -> std::vector<ActiveJob>;
    [[nodiscard]] auto empty() const -> bool { return active_.empty(); }
    [[nodiscard]] auto contains(const std::string& path) const -> bool {
        return active_.contains(path);
    }

private:
    std::map<std::string, WipeActivity> active_;
    std::set<std::string> completed_ids_;
};
