#pragma once

#include "services/IWipeService.hpp"
#include "viewmodels/WipeJobTracker.hpp"

#include <expected>
#include <filesystem>
#include <string>

class WipeCertificateWriter {
public:
    void set_directory(const std::string& directory) { directory_ = directory; }
    [[nodiscard]] auto enabled() const -> bool { return !directory_.empty(); }
    [[nodiscard]] auto write(const WipeActivity& activity, const WipeProgress& progress,
                             IWipeService& service) const
        -> std::expected<std::filesystem::path, std::string>;

private:
    std::filesystem::path directory_;
};
