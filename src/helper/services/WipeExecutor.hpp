#pragma once

#include "models/WipePlan.hpp"

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

class IWipeAlgorithm;

// One worker's inputs. The operation manager owns the target list and cancellation flag.
struct WipeExecutor {
    std::string disk_path;
    std::shared_ptr<IWipeAlgorithm> algorithm;
    ProgressCallback callback;
    std::optional<WipePlan> plan;
    bool verify;

    void operator()(const std::vector<std::string>& targets,
                    const std::atomic<bool>& cancel_requested) const;
};
