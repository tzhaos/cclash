#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

#ifdef __ANDROID__
using AndroidImageDecoder = bool (*)(std::span<const std::uint8_t>, std::uint32_t, std::span<std::uint8_t>);
void set_android_image_decoder(AndroidImageDecoder decoder) noexcept;
#endif

struct DecodedFavicon {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t source_size = 0;
    std::uint64_t cache_hash = 0;
    bool dark_glyph = false;
    std::shared_ptr<const std::vector<std::uint8_t>> bgra;

    [[nodiscard]] bool valid() const noexcept {
        return width > 0u && height > 0u && bgra &&
               bgra->size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    }
};

[[nodiscard]] std::expected<DecodedFavicon, std::string> decode_favicon_bytes(
    std::span<const std::uint8_t> raw_bytes,
    std::uint32_t target_size = 48u);

[[nodiscard]] std::expected<std::vector<std::uint8_t>, std::string> encode_bgra_to_png(
    std::uint32_t width,
    std::uint32_t height,
    std::span<const std::uint8_t> bgra);

[[nodiscard]] std::optional<DecodedFavicon> load_cached_favicon(
    const std::filesystem::path& cache_dir,
    std::string_view site_id,
    std::chrono::hours max_age = std::chrono::hours(24 * 14));

[[nodiscard]] std::expected<DecodedFavicon, std::string> fetch_and_cache_favicon(
    const domain::WebsiteProbeTarget& target,
    const std::filesystem::path& cache_dir,
    std::optional<std::uint16_t> local_proxy_port,
    bool persist_to_disk = true,
    std::uint32_t timeout_ms = 4000u);

void fetch_favicons_batch(
    std::span<const domain::WebsiteProbeTarget> targets,
    const std::filesystem::path& cache_dir,
    std::optional<std::uint16_t> local_proxy_port,
    bool persist_to_disk,
    const std::function<void(const std::string&, DecodedFavicon)>& on_each,
    std::uint32_t timeout_ms = 4000u,
    std::size_t max_concurrency = 6u);

} // namespace cclash::engine
