#pragma once

#include "helper/services/WipeOperationManager.hpp"
#include "helper/services/WipePlanner.hpp"
#include "models/WipePlan.hpp"
#include "services/IDiskService.hpp"
#include "services/IWipeService.hpp"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <thread>

// Forward declaration
class IWipeAlgorithm;

class WipeService : public IWipeService {
public:
    explicit WipeService(std::shared_ptr<IDiskService> disk_service);
    ~WipeService() override;

    auto wipe_disk(const std::string& disk_path, WipeAlgorithm algorithm, ProgressCallback callback)
        -> bool override;

    auto wipe_disk(const std::string& disk_path, WipeAlgorithm algorithm, ProgressCallback callback,
                   bool verify) -> bool override;

    // The helper uses this result to return a specific start rejection reason.
    [[nodiscard]] auto start_wipe(const std::string& disk_path, WipeAlgorithm algorithm,
                                  ProgressCallback callback, bool verify)
        -> std::expected<void, util::Error>;

    [[nodiscard]] auto prepare_plan(const std::string& disk_path, WipeAlgorithm algorithm,
                                    bool verify) -> std::expected<WipePlan, util::Error>;
    [[nodiscard]] auto start_prepared(
        const WipePlan& plan, ProgressCallback callback,
        std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() +
                                                         std::chrono::seconds{5})
        -> std::expected<void, util::Error>;

    [[nodiscard]] auto supports_verification(WipeAlgorithm algo) -> bool override;
    [[nodiscard]] auto get_algorithm_name(WipeAlgorithm algo) -> std::string override;
    [[nodiscard]] auto get_algorithm_description(WipeAlgorithm algo) -> std::string override;
    [[nodiscard]] auto get_pass_count(WipeAlgorithm algo) -> int override;
    [[nodiscard]] auto is_ssd_compatible(WipeAlgorithm algo) -> bool override;
    auto cancel_operation(const std::string& device_path) -> bool override;

    [[nodiscard]] auto is_operation_in_progress(const std::string& disk_path) -> bool;

protected:
    virtual auto create_worker_thread(std::function<void()> worker) -> std::thread;

private:
    [[nodiscard]] auto start_internal(const std::string& disk_path, WipeAlgorithm algorithm,
                                      ProgressCallback callback, bool verify,
                                      std::optional<WipePlan> plan,
                                      std::chrono::steady_clock::time_point deadline =
                                          std::chrono::steady_clock::time_point::max())
        -> std::expected<void, util::Error>;
    WipePlanner planner_;
    std::map<WipeAlgorithm, std::shared_ptr<IWipeAlgorithm>> algorithms_;
    // Destroy first so workers finish before the service releases its dependencies.
    WipeOperationManager operations_;

    void initialize_algorithms();
    [[nodiscard]] auto get_algorithm(WipeAlgorithm algo) const -> std::shared_ptr<IWipeAlgorithm>;
};
