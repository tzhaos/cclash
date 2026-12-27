#pragma once

#include <string_view>

#include "cclash/domain/types.hpp"

namespace cclash::ui {

void set_ui_lang(domain::Language lang) noexcept;
[[nodiscard]] domain::Language ui_lang() noexcept;
[[nodiscard]] bool is_zh() noexcept;

// Looks up a concise UI label key (or Chinese source text) in the active language.
[[nodiscard]] std::string_view tr(std::string_view key) noexcept;

// Inline bilingual selection helper.
[[nodiscard]] inline std::string_view tr(std::string_view zh, std::string_view en) noexcept {
    return is_zh() ? zh : en;
}

} // namespace cclash::ui
