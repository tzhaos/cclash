#include "cclash/engine/clash_importer.hpp"

namespace cclash::engine {

std::vector<bool> compute_default_external_selection(
    std::span<const DiscoveredExternalProfile> discovered) {
    std::vector<bool> selected(discovered.size(), false);
    for (size_t i = 0; i < discovered.size(); ++i) {
        selected[i] = !discovered[i].already_exists && !discovered[i].is_unusable();
    }
    return selected;
}

std::vector<DiscoveredExternalProfile> scan_default_external_clash_clients(
    std::span<const domain::ProfileEntry> /*existing_profiles*/) {
    return {};
}

std::vector<DiscoveredExternalProfile> scan_external_clash_directory(
    const std::filesystem::path& /*dir*/,
    std::span<const domain::ProfileEntry> /*existing_profiles*/,
    std::string_view /*source_label*/) {
    return {};
}

} // namespace cclash::engine
