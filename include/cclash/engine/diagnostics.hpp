#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct DiagnosisInput {
    domain::ClashSettings settings;
    std::optional<std::string> controller_addr;
    std::string controller_secret;
    std::optional<domain::ProfileEntry> active_profile;
    std::optional<std::filesystem::path> profile_yaml_path;
    std::optional<std::string> primary_group;
    std::optional<bool> tun_verified;
    bool skip_os_proxy = false;
    bool zh = true;
};

[[nodiscard]] domain::DiagnosisReport run_network_diagnosis(const DiagnosisInput& input);

[[nodiscard]] domain::DiagnosisReport run_network_diagnosis_with_progress(
    const DiagnosisInput& input,
    const std::function<void(const domain::DiagnosisCheck&)>& on_check);

[[nodiscard]] std::optional<int64_t> parse_http_date_unix(std::string_view raw);

} // namespace cclash::engine
