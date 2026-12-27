#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "host/android_host_actions.hpp"

// Note: included after `import cgui; import cgui.kit; import cclash.ui.common;`.

namespace cclash::android {

struct CachedAppBadge {
    std::string package_name;
    std::string label;
    std::vector<std::uint8_t> bgra;
    int width = 0;
    int height = 0;
    cgui::AtlasKey atlas_key{};

    [[nodiscard]] bool has_image() const noexcept {
        return width > 0 && height > 0 &&
               bgra.size() >= static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    }

    [[nodiscard]] std::string_view display_name() const noexcept {
        return label.empty() ? std::string_view{package_name} : std::string_view{label};
    }
};

class AppIconCache {
public:
    using ResolverFn = std::function<std::optional<AndroidAppBadge>(std::string_view, int)>;

    AppIconCache() = default;
    explicit AppIconCache(ResolverFn resolver) : resolver_(std::move(resolver)) {}

    void set_resolver(ResolverFn resolver) { resolver_ = std::move(resolver); }
    void clear() { cache_.clear(); }

    [[nodiscard]] const CachedAppBadge& resolve(std::string_view package_name, int size_px = 72);

    [[nodiscard]] cgui::AnyElement make_icon_element(
        std::string_view package_name,
        float dp_size,
        const ui::UiPalette& p);

private:
    ResolverFn resolver_;
    ankerl::unordered_dense::map<std::string, CachedAppBadge> cache_;
    CachedAppBadge empty_badge_{};
};

} // namespace cclash::android
