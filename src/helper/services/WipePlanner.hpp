#pragma once

#include "models/WipePlan.hpp"
#include "services/IDiskService.hpp"
#include "util/Result.hpp"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

class WipePlanner {
public:
    explicit WipePlanner(std::shared_ptr<IDiskService> disks) : disk_service_(std::move(disks)) {}

    [[nodiscard]] auto prepare_plan(const std::string& disk_path, WipeAlgorithm algorithm,
                                    bool verify) const -> std::expected<WipePlan, util::Error>;

    [[nodiscard]] auto resolve_targets(const std::string& disk_path, WipeAlgorithm algorithm,
                                       const std::optional<WipePlan>& plan) const
        -> std::expected<std::vector<std::string>, util::Error>;

    [[nodiscard]] static auto matches_scope(const std::vector<std::string>& targets,
                                            const WipePlan& plan) -> bool;

private:
    std::shared_ptr<IDiskService> disk_service_;
};
