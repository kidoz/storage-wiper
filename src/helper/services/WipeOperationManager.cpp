#include "helper/services/WipeOperationManager.hpp"

#include "helper/services/DevicePathMatcher.hpp"

#include <cstdio>
#include <exception>
#include <utility>

WipeOperationManager::~WipeOperationManager() {
    {
        std::lock_guard lock(operations_mutex_);
        for (auto& [path, op] : operations_) {
            if (op->operation_in_progress.load()) {
                op->cancel_requested.store(true);
            }
        }
    }

    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        bool all_stopped = true;
        for (auto& [path, op] : operations_) {
            if (op->operation_in_progress.load()) {
                all_stopped = false;
                break;
            }
        }
        if (all_stopped) {
            break;
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        if (elapsed >= SHUTDOWN_TIMEOUT) {
            const int log_result = std::fputs(
                "WipeOperationManager shutdown: operations did not respond to cancellation; "
                "waiting for worker completion to prevent data corruption.\n",
                stderr);
            (void)log_result;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{100});
    }

    for (auto& [path, op] : operations_) {
        if (op->thread.joinable()) {
            try {
                op->thread.join();
            } catch (...) {
                std::terminate();
            }
        }
    }

    std::lock_guard lock(operations_mutex_);
    operations_.clear();
}

auto WipeOperationManager::is_operation_in_progress(const std::string& disk_path) const -> bool {
    std::lock_guard lock(operations_mutex_);
    const auto it = operations_.find(disk_path);
    return it != operations_.end() && it->second->operation_in_progress.load();
}

auto WipeOperationManager::cancel_operation(const std::string& disk_path) -> bool {
    std::lock_guard lock(operations_mutex_);
    const auto it = operations_.find(disk_path);
    if (it == operations_.end() || !it->second->operation_in_progress.load()) {
        return false;
    }
    // The worker checks the flag and terminates gracefully; the entry is
    // reaped when the same device is wiped again or on destruction.
    it->second->cancel_requested.store(true);
    return true;
}

auto WipeOperationManager::start(const std::string& disk_path, std::vector<std::string> targets,
                                 std::chrono::steady_clock::time_point deadline, Task task,
                                 const ThreadFactory& factory) -> std::expected<void, util::Error> {
    if (targets.empty() || targets.front() != disk_path) {
        return std::unexpected(util::Error{"Invalid wipe target scope"});
    }
    auto operation = std::make_shared<Operation>();
    operation->targets = std::move(targets);
    std::lock_guard lock(operations_mutex_);
    // Reserve the entire affected scope atomically, including overlaps
    // between a disk and its partitions or controller-wide NVMe erases.
    for (const auto& [path, active] : operations_) {
        if (!active->operation_in_progress.load()) {
            continue;
        }
        for (const auto& target : operation->targets) {
            for (const auto& claimed : active->targets) {
                if (device_path_matcher::is_device_or_partition_of(target, claimed) ||
                    device_path_matcher::is_device_or_partition_of(claimed, target)) {
                    return std::unexpected(util::Error{
                        "A wipe operation is already in progress on an overlapping device"});
                }
            }
        }
    }
    if (const auto it = operations_.find(disk_path); it != operations_.end()) {
        if (it->second->thread.joinable()) {
            it->second->thread.join();
        }
        operations_.erase(it);
    }

    // Check the deadline under the reservation lock, after any wait for a prior worker.
    if (std::chrono::steady_clock::now() >= deadline)
        return std::unexpected(util::Error{"Wipe start validation timed out; prepare again"});

    operations_.emplace(disk_path, operation);
    try {
        operation->thread = factory([operation, task = std::move(task)] {
            task(operation->targets, operation->cancel_requested);
            operation->operation_in_progress.store(false);
        });
    } catch (...) {
        operations_.erase(disk_path);
        throw;
    }
    return {};
}
