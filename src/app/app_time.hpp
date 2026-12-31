#pragma once

#include <chrono>
#include <cstdint>

namespace cclash::app {

[[nodiscard]] inline std::int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
}

} // namespace cclash::app
