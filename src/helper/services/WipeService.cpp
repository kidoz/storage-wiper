#include "helper/services/WipeService.hpp"

#include "algorithms/ATASecureEraseAlgorithm.hpp"
#include "algorithms/DoD522022MAlgorithm.hpp"
#include "algorithms/GOSTAlgorithm.hpp"
#include "algorithms/GutmannAlgorithm.hpp"
#include "algorithms/RandomFillAlgorithm.hpp"
#include "algorithms/SchneierAlgorithm.hpp"
#include "algorithms/VSITRAlgorithm.hpp"
#include "algorithms/ZeroFillAlgorithm.hpp"
#include "helper/services/WipeExecutor.hpp"
#include "util/Logger.hpp"

#include <exception>
#include <format>
#include <utility>

WipeService::WipeService(std::shared_ptr<IDiskService> disk_service)
    : planner_(std::move(disk_service)) {
    initialize_algorithms();
}

WipeService::~WipeService() = default;

void WipeService::initialize_algorithms() {
    algorithms_[WipeAlgorithm::ZERO_FILL] = std::make_shared<ZeroFillAlgorithm>();
    algorithms_[WipeAlgorithm::RANDOM_FILL] = std::make_shared<RandomFillAlgorithm>();
    algorithms_[WipeAlgorithm::DOD_5220_22_M] = std::make_shared<DoD522022MAlgorithm>();
    algorithms_[WipeAlgorithm::SCHNEIER] = std::make_shared<SchneierAlgorithm>();
    algorithms_[WipeAlgorithm::VSITR] = std::make_shared<VSITRAlgorithm>();
    algorithms_[WipeAlgorithm::GUTMANN] = std::make_shared<GutmannAlgorithm>();
    algorithms_[WipeAlgorithm::GOST_R_50739_95] = std::make_shared<GOSTAlgorithm>();
    algorithms_[WipeAlgorithm::ATA_SECURE_ERASE] = std::make_shared<ATASecureEraseAlgorithm>();
}

auto WipeService::get_algorithm(WipeAlgorithm algo) const -> std::shared_ptr<IWipeAlgorithm> {
    auto it = algorithms_.find(algo);
    if (it != algorithms_.end()) {
        return it->second;
    }
    return nullptr;
}

auto WipeService::is_operation_in_progress(const std::string& disk_path) -> bool {
    return operations_.is_operation_in_progress(disk_path);
}

auto WipeService::cancel_operation(const std::string& disk_path) -> bool {
    return operations_.cancel_operation(disk_path);
}

auto WipeService::wipe_disk(const std::string& disk_path, WipeAlgorithm algorithm,
                            ProgressCallback callback) -> bool {
    // Delegate to the full overload with verify=false
    return wipe_disk(disk_path, algorithm, std::move(callback), false);
}

auto WipeService::get_algorithm_name(WipeAlgorithm algo) -> std::string {
    auto algorithm = get_algorithm(algo);
    if (algorithm) {
        return algorithm->get_name();
    }
    return "Unknown";
}

auto WipeService::get_algorithm_description(WipeAlgorithm algo) -> std::string {
    auto algorithm = get_algorithm(algo);
    if (algorithm) {
        return algorithm->get_description();
    }
    return "Unknown algorithm";
}

auto WipeService::get_pass_count(WipeAlgorithm algo) -> int {
    auto algorithm = get_algorithm(algo);
    if (algorithm) {
        return algorithm->get_pass_count();
    }
    return 0;
}

auto WipeService::is_ssd_compatible(WipeAlgorithm algo) -> bool {
    auto algorithm = get_algorithm(algo);
    if (algorithm) {
        return algorithm->is_ssd_compatible();
    }
    return false;
}

auto WipeService::supports_verification(WipeAlgorithm algo) -> bool {
    auto algorithm = get_algorithm(algo);
    if (algorithm) {
        return algorithm->supports_verification();
    }
    return false;
}

auto WipeService::create_worker_thread(std::function<void()> worker) -> std::thread {
    return std::thread(std::move(worker));
}

auto WipeService::wipe_disk(const std::string& disk_path, WipeAlgorithm algorithm,
                            ProgressCallback callback, bool verify) -> bool {
    return start_wipe(disk_path, algorithm, std::move(callback), verify).has_value();
}

auto WipeService::start_wipe(const std::string& disk_path, WipeAlgorithm algorithm,
                             ProgressCallback callback, bool verify)
    -> std::expected<void, util::Error> {
    return start_internal(disk_path, algorithm, std::move(callback), verify, std::nullopt);
}

auto WipeService::prepare_plan(const std::string& disk_path, WipeAlgorithm algorithm, bool verify)
    -> std::expected<WipePlan, util::Error> {
    const auto selected = get_algorithm(algorithm);
    if (!selected)
        return std::unexpected(util::Error{"Disk service or algorithm unavailable"});
    return planner_.prepare_plan(disk_path, algorithm, verify && selected->supports_verification());
}

auto WipeService::start_prepared(const WipePlan& plan, ProgressCallback callback,
                                 std::chrono::steady_clock::time_point deadline)
    -> std::expected<void, util::Error> {
    if (plan.version != WipePlan::VERSION || plan.targets.empty() ||
        plan.targets.front() != plan.device) {
        return std::unexpected(util::Error{"Invalid prepared wipe plan"});
    }
    return start_internal(plan.device.disk.path, plan.algorithm, std::move(callback), plan.verify,
                          plan, deadline);
}

auto WipeService::start_internal(const std::string& disk_path, WipeAlgorithm algorithm,
                                 ProgressCallback callback, bool verify,
                                 std::optional<WipePlan> plan,
                                 std::chrono::steady_clock::time_point deadline)
    -> std::expected<void, util::Error> {
    if (operations_.is_operation_in_progress(disk_path)) {
        return std::unexpected(
            util::Error{"A wipe operation is already in progress on this device"});
    }
    auto targets = planner_.resolve_targets(disk_path, algorithm, plan);
    if (!targets) {
        if (callback) {
            WipeProgress progress{};
            progress.has_error = true;
            progress.reported_outcome = WipeOutcome::WIPE_FAILED;
            progress.error_message = targets.error().message;
            progress.is_complete = true;
            callback(progress);
        }
        return std::unexpected(targets.error());
    }

    auto algorithm_ptr = get_algorithm(algorithm);
    if (!algorithm_ptr) {
        if (callback) {
            WipeProgress progress{};
            progress.has_error = true;
            progress.reported_outcome = WipeOutcome::WIPE_FAILED;
            progress.is_complete = true;
            progress.error_message = "Unknown algorithm";
            callback(progress);
        }
        return std::unexpected(util::Error{"Unknown algorithm"});
    }

    if (plan && !WipePlanner::matches_scope(*targets, *plan)) {
        return std::unexpected(util::Error{"Affected devices changed; confirm again"});
    }

    // Check if verification is requested but not supported
    const bool do_verify = verify && algorithm_ptr->supports_verification();
    if (verify && !do_verify) {
        // Never silently ignore an explicit --verify request: log it so the
        // audit trail shows verification did not run.
        LOG_WARNING("WipeService",
                    std::format("Verification requested but not supported by algorithm {}; "
                                "verification will be skipped",
                                algorithm_ptr->get_name()));
    }
    try {
        // The expected digest belongs to this job alone.
        if (algorithm == WipeAlgorithm::RANDOM_FILL)
            algorithm_ptr = std::make_shared<RandomFillAlgorithm>(do_verify);
        if (algorithm == WipeAlgorithm::DOD_5220_22_M)
            algorithm_ptr = std::make_shared<DoD522022MAlgorithm>(do_verify);

        return operations_.start(
            disk_path, std::move(*targets), deadline,
            WipeExecutor{disk_path, std::move(algorithm_ptr), callback, std::move(plan), do_verify},
            [this](std::function<void()> worker) {
                return create_worker_thread(std::move(worker));
            });
    } catch (const std::exception& error) {
        const auto message = std::format("Failed to start wipe worker: {}", error.what());
        if (callback) {
            WipeProgress progress{};
            progress.is_complete = true;
            progress.has_error = true;
            progress.reported_outcome = WipeOutcome::WIPE_FAILED;
            progress.error_message = message;
            callback(progress);
        }
        return std::unexpected(util::Error{message});
    }
}
