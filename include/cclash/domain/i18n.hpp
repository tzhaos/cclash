#pragma once

#include <string_view>

#include "cclash/domain/types.hpp"

namespace cclash::i18n {

void set_ui_lang(domain::Language lang) noexcept;
[[nodiscard]] domain::Language ui_lang() noexcept;
void set_system_language_zh(bool zh) noexcept;
[[nodiscard]] bool system_language_is_zh() noexcept;
[[nodiscard]] bool is_zh() noexcept;

// Looks up a concise UI label key (or Chinese/English source text) in the active language.
[[nodiscard]] std::string_view tr(std::string_view key) noexcept;

// Inline bilingual selection helper.
[[nodiscard]] inline std::string_view tr(std::string_view zh, std::string_view en) noexcept {
    return is_zh() ? zh : en;
}

} // namespace cclash::i18n
