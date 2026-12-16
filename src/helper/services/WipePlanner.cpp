#include "helper/services/WipePlanner.hpp"

#include "algorithms/ATASecureEraseAlgorithm.hpp"
#include "helper/services/DeviceIdentity.hpp"
#include "services/DevicePolicy.hpp"
#include "util/FileDescriptor.hpp"

#include <fcntl.h>

#include <algorithm>

auto WipePlanner::resolve_targets(const std::string& disk_path, WipeAlgorithm algorithm,
                                  const std::optional<WipePlan>& plan) const
    -> std::expected<std::vector<std::string>, util::Error> {
    if (!disk_service_)
        return std::unexpected(util::Error{"Disk service not configured"});
    return device_policy::resolve_wipe_targets(*disk_service_, disk_path, algorithm,
                                               !plan || plan->firmware.scope == "nvme-subsystem");
}

auto WipePlanner::matches_scope(const std::vector<std::string>& targets, const WipePlan& plan)
    -> bool {
    // Match in order: the executor pairs each claim with its confirmed identity.
    return std::ranges::equal(
        targets, plan.targets, {}, {},
        [](const auto& target) -> const std::string& { return target.disk.path; });
}

auto WipePlanner::prepare_plan(const std::string& disk_path, WipeAlgorithm algorithm,
                               bool verify) const -> std::expected<WipePlan, util::Error> {
    if (!disk_service_) {
        return std::unexpected(util::Error{"Disk service or algorithm unavailable"});
    }
    const auto targets =
        device_policy::resolve_wipe_targets(*disk_service_, disk_path, algorithm, false);
    if (!targets) {
        return std::unexpected(targets.error());
    }
    WipePlan plan;
    plan.algorithm = algorithm;
    plan.verify = verify;
    plan.firmware = {.method = "overwrite", .scope = "device", .cancellable = true};
    for (const auto& path : *targets) {
        const util::FileDescriptor fd{open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
        if (!fd) {
            return std::unexpected(util::Error{"Cannot open device to prepare wipe"});
        }
        const auto initial = device_identity::capture_kernel(fd.get());
        if (!initial) {
            return std::unexpected(initial.error());
        }
        // Read the displayed metadata while retaining the generation sampled
        // above, then prove that the locator still names that same generation.
        disk_service_->invalidate_cache();
        const auto disks = disk_service_->get_available_disks_blocking();
        if (!disks) {
            return std::unexpected(disks.error());
        }
        const auto disk = std::ranges::find(*disks, path, &DiskInfo::path);
        if (disk == disks->end()) {
            return std::unexpected(util::Error{"Device disappeared while preparing wipe"});
        }
        auto identity = device_identity::capture(fd.get(), *disk);
        if (!identity) {
            return std::unexpected(identity.error());
        }
        if (identity->disk_sequence != initial->disk_sequence ||
            identity->device_number != initial->device_number ||
            identity->disk.size_bytes != initial->disk.size_bytes) {
            return std::unexpected(util::Error{"Device changed while preparing confirmation"});
        }
        if (algorithm == WipeAlgorithm::ATA_SECURE_ERASE) {
            auto firmware = ATASecureEraseAlgorithm::prepare_firmware(fd.get(), path);
            if (!firmware) {
                return std::unexpected(firmware.error());
            }
            plan.firmware = std::move(*firmware);
            if (plan.firmware.scope == "nvme-subsystem") {
                if (auto topology = device_identity::validate_firmware_topology(path); !topology) {
                    return std::unexpected(topology.error());
                }
                const auto expanded =
                    device_policy::resolve_wipe_targets(*disk_service_, disk_path, algorithm, true);
                if (!expanded || *expanded != *targets) {
                    return std::unexpected(util::Error{
                        "Subsystem erase currently requires exactly one visible namespace"});
                }
            }
        }
        if (auto valid = device_identity::validate(fd.get(), *identity); !valid) {
            return std::unexpected(valid.error());
        }
        const util::FileDescriptor current{open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC)};
        if (!current) {
            return std::unexpected(util::Error{"Device disappeared while preparing confirmation"});
        }
        if (auto valid = device_identity::validate(current.get(), *identity); !valid) {
            return std::unexpected(valid.error());
        }
        plan.targets.push_back(std::move(*identity));
    }
    plan.device = plan.targets.front();
    return plan;
}
