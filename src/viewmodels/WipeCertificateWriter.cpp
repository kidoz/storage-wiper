#include "viewmodels/WipeCertificateWriter.hpp"

#include "util/WipeCertificate.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>

#include "config.h"

auto WipeCertificateWriter::write(const WipeActivity& activity, const WipeProgress& progress,
                                  IWipeService& service) const
    -> std::expected<std::filesystem::path, std::string> {
    if (!enabled() || !wipe_succeeded(progress))
        return std::unexpected("A successful wipe and certificate directory are required");

    util::WipeCertificateData data{};
    util::apply_wipe_plan(data, activity.plan);
    data.algorithm_name = service.get_algorithm_name(activity.plan.algorithm);
    data.nist_category = service.get_nist_category(activity.plan.algorithm);
    data.total_passes = progress.total_passes > 0 ? progress.total_passes
                                                  : service.get_pass_count(activity.plan.algorithm);
    data.started_at = util::iso8601_utc(activity.started_at);
    data.completed_at =
        util::iso8601_utc(activity.completed_at.value_or(std::chrono::system_clock::now()));
    const auto elapsed = activity.completed_at
                             ? std::chrono::duration_cast<std::chrono::seconds>(
                                   *activity.completed_at - activity.started_at)
                             : std::chrono::duration_cast<std::chrono::seconds>(
                                   std::chrono::steady_clock::now() - activity.started_steady);
    data.duration_seconds = static_cast<uint64_t>(std::max<int64_t>(0, elapsed.count()));
    data.peak_speed_bytes_per_sec = activity.peak_speed;
    util::apply_wipe_result(data, progress);
    data.tool_version = PROJECT_VERSION;
    // The plan UUID names one audit record across reconnects. Restrict the
    // filename component even for alternate service implementations.
    auto record_id = activity.plan.id;
    for (auto& character : record_id) {
        if (!std::isalnum(static_cast<unsigned char>(character)) && character != '-' &&
            character != '_')
            character = '_';
    }

    if (record_id.empty())
        return util::write_wipe_certificate(directory_, data);
    return util::write_certificate_to_base(directory_ / ("wipe-" + record_id), data);
}
