#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct DiscoveredExternalProfile {
    std::string source_app; // "Clash Verge Rev", "Clash Nyanpasu", "Mihomo Party", "FlClash", "Clash for Windows", "Custom Folder"
    std::string name;
    std::optional<std::string> url;
    std::string yaml_content;
    size_t node_count = 0;
    std::optional<domain::SubscriptionUserInfo> userinfo;
    uint32_t update_interval_hours = 24;
    bool already_exists = false;

    [[nodiscard]] bool operator==(const DiscoveredExternalProfile&) const = default;
};

// Pure on-demand explicit-consent scanner (NEVER called automatically in background).
// Reads standard data directories of Clash Verge Rev, Clash Nyanpasu, Mihomo Party, FlClash,
// and Clash for Windows read-only.
[[nodiscard]] std::vector<DiscoveredExternalProfile> scan_default_external_clash_clients(
    std::span<const domain::ProfileEntry> existing_profiles);

// Scans a user-selected or explicit client data directory read-only across all 5 known schemas
// with a generic *.yaml / *.yml fallback.
[[nodiscard]] std::vector<DiscoveredExternalProfile> scan_external_clash_directory(
    const std::filesystem::path& dir,
    std::span<const domain::ProfileEntry> existing_profiles,
    std::string_view source_label = {});

} // namespace cclash::engine
