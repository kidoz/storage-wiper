#pragma once

#include "util/Result.hpp"

#include <atomic>
#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class WipeOperationManager {
public:
    using Task = std::function<void(const std::vector<std::string>&, const std::atomic<bool>&)>;
    using ThreadFactory = std::function<std::thread(std::function<void()>)>;

    ~WipeOperationManager();
    [[nodiscard]] auto is_operation_in_progress(const std::string& disk_path) const -> bool;
    auto cancel_operation(const std::string& disk_path) -> bool;
    [[nodiscard]] auto start(const std::string& disk_path, std::vector<std::string> targets,
                             std::chrono::steady_clock::time_point deadline, Task task,
                             const ThreadFactory& factory) -> std::expected<void, util::Error>;

private:
    static constexpr auto SHUTDOWN_TIMEOUT = std::chrono::seconds{5};
    // Workers never modify the map. A completed thread is joined on reuse or shutdown.
    struct Operation {
        std::atomic<bool> cancel_requested{false};
        std::atomic<bool> operation_in_progress{true};
        std::thread thread;
        std::vector<std::string> targets;
    };
    std::map<std::string, std::shared_ptr<Operation>> operations_;
    mutable std::mutex operations_mutex_;
};
