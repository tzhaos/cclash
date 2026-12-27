#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct DiagnosisInput {
    domain::AppSettings settings;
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

[[nodiscard]] std::span<const domain::WebsiteProbeTarget> default_mainstream_websites() noexcept;

[[nodiscard]] domain::WebsiteProbeStatus classify_website_http_status(
    uint16_t http_status,
    bool geo_sensitive) noexcept;

[[nodiscard]] domain::WebsiteProbeResult probe_single_website(
    const domain::WebsiteProbeTarget& target,
    std::optional<uint16_t> local_proxy_port,
    uint32_t timeout_ms = 4000);

[[nodiscard]] std::vector<domain::WebsiteProbeResult> probe_websites_batch(
    std::span<const domain::WebsiteProbeTarget> targets,
    std::optional<uint16_t> local_proxy_port,
    const std::function<void(const domain::WebsiteProbeResult&)>& on_each = {},
    uint32_t timeout_ms = 4000,
    std::size_t max_concurrency = 8);

[[nodiscard]] std::vector<domain::WebsiteProbeResult> probe_mainstream_websites(
    std::optional<uint16_t> local_proxy_port,
    const std::function<void(const domain::WebsiteProbeResult&)>& on_each = {},
    uint32_t timeout_ms = 4000);

} // namespace cclash::engine
