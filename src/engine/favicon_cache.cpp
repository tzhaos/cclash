#include "cclash/engine/favicon_cache.hpp"

#ifdef _WIN32
#include <Windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <thread>
#include <vector>

#include "cclash/domain/text.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

#ifdef __ANDROID__
std::atomic<AndroidImageDecoder> android_decoder{nullptr};
#endif

constexpr std::size_t kMaxFaviconBytes = 512u * 1024u;

std::uint64_t fnv1a_64(std::span<const std::uint8_t> bytes) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    for (const auto b : bytes) {
        h ^= static_cast<std::uint64_t>(b);
        h *= 1099511628211ull;
    }
    return h == 0ull ? 1ull : h;
}

bool is_safe_site_id(std::string_view id) noexcept {
    if (id.empty() || id.size() > 64u) return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

bool detect_dark_glyph(std::uint32_t w, std::uint32_t h, std::span<const std::uint8_t> bgra) noexcept {
    if (w == 0u || h == 0u || bgra.size() < static_cast<std::size_t>(w) * h * 4u) {
        return false;
    }
    std::uint32_t edge_total = 0u;
    std::uint32_t edge_trans = 0u;
    std::uint64_t opaque_cnt = 0u;
    double luma_sum = 0.0;

    const std::uint32_t border = std::max<std::uint32_t>(1u, std::min(w, h) / 14u);
    for (std::uint32_t y = 0u; y < h; ++y) {
        for (std::uint32_t x = 0u; x < w; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * w + x) * 4u;
            const std::uint8_t b = bgra[idx + 0u];
            const std::uint8_t g = bgra[idx + 1u];
            const std::uint8_t r = bgra[idx + 2u];
            const std::uint8_t a = bgra[idx + 3u];

            const bool on_edge = (x < border || x + border >= w || y < border || y + border >= h);
            if (on_edge) {
                ++edge_total;
                if (a < 48u) ++edge_trans;
            }
            if (a > 64u) {
                const double luma =
                    (0.2126 * static_cast<double>(r) +
                     0.7152 * static_cast<double>(g) +
                     0.0722 * static_cast<double>(b)) / 255.0;
                luma_sum += luma;
                ++opaque_cnt;
            }
        }
    }

    if (edge_total == 0u || opaque_cnt == 0u) return false;
    const double edge_trans_ratio = static_cast<double>(edge_trans) / static_cast<double>(edge_total);
    const double avg_luma = luma_sum / static_cast<double>(opaque_cnt);
    return (edge_trans_ratio > 0.35) && (avg_luma < 0.28);
}

bool url_is_loopback(std::string_view url) noexcept {
    std::string_view u = url;
    if (const auto scheme = u.find("://"); scheme != std::string_view::npos) {
        u.remove_prefix(scheme + 3u);
    }
    if (const auto slash = u.find('/'); slash != std::string_view::npos) {
        u = u.substr(0u, slash);
    }
    if (!u.empty() && u.front() == '[') {
        if (const auto rb = u.find(']'); rb != std::string_view::npos) {
            u = u.substr(1u, rb - 1u);
        }
    } else if (const auto colon = u.rfind(':'); colon != std::string_view::npos) {
        u = u.substr(0u, colon);
    }
    return domain::is_loopback_host(u);
}

#ifdef _WIN32

struct ComInitGuard {
    bool should_uninit = false;
    ComInitGuard() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        should_uninit = (hr == S_OK || hr == S_FALSE);
    }
    ~ComInitGuard() noexcept {
        if (should_uninit) CoUninitialize();
    }
    ComInitGuard(const ComInitGuard&) = delete;
    ComInitGuard& operator=(const ComInitGuard&) = delete;
};

HRESULT create_wic_factory(Microsoft::WRL::ComPtr<IWICImagingFactory>& out_factory) noexcept {
    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&out_factory));
    if (FAILED(hr)) {
        hr = CoCreateInstance(
            CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&out_factory));
    }
    return hr;
}

#endif

} // namespace

#ifdef __ANDROID__
void set_android_image_decoder(AndroidImageDecoder decoder) noexcept {
    android_decoder.store(decoder);
}
#endif

std::expected<DecodedFavicon, std::string> decode_favicon_bytes(
    std::span<const std::uint8_t> raw_bytes,
    std::uint32_t target_size) {
    if (raw_bytes.empty()) {
        return std::unexpected("empty favicon bytes");
    }
    if (raw_bytes.size() > 4u * 1024u * 1024u) {
        return std::unexpected("favicon payload exceeds 4 MB");
    }
    target_size = std::clamp<std::uint32_t>(target_size, 16u, 128u);

    // Quick reject for HTML / plain text error pages before touching WIC
    {
        std::size_t first = 0u;
        while (first < raw_bytes.size() &&
               (raw_bytes[first] == ' ' || raw_bytes[first] == '\t' ||
                raw_bytes[first] == '\r' || raw_bytes[first] == '\n')) {
            ++first;
        }
        if (first < raw_bytes.size() && raw_bytes[first] == '<') {
            return std::unexpected("markup payload is not a raster favicon");
        }
    }

#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    ComInitGuard com_guard;

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(create_wic_factory(factory)) || !factory) {
        return std::unexpected("failed to initialize WIC imaging factory");
    }

    ComPtr<IWICStream> stream;
    if (FAILED(factory->CreateStream(&stream)) || !stream) {
        return std::unexpected("failed to create WIC stream");
    }
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(raw_bytes.data()),
            static_cast<DWORD>(raw_bytes.size())))) {
        return std::unexpected("failed to initialize WIC memory stream");
    }

    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder)) || !decoder) {
        return std::unexpected("WIC could not decode favicon image");
    }

    UINT frame_count = 0u;
    if (FAILED(decoder->GetFrameCount(&frame_count)) || frame_count == 0u) {
        return std::unexpected("favicon contains zero image frames");
    }

    // Multi-frame .ico selection: pick sharpest frame (preferring 32..512px, else largest)
    UINT best_idx = 0u;
    std::uint32_t best_w = 0u;
    std::uint32_t best_h = 0u;
    double best_score = -1.0;

    for (UINT i = 0u; i < frame_count; ++i) {
        ComPtr<IWICBitmapFrameDecode> f;
        if (FAILED(decoder->GetFrame(i, &f)) || !f) continue;
        UINT fw = 0u;
        UINT fh = 0u;
        if (FAILED(f->GetSize(&fw, &fh)) || fw == 0u || fh == 0u) continue;
        const std::uint32_t max_dim = std::max<std::uint32_t>(fw, fh);
        double score = static_cast<double>(fw) * static_cast<double>(fh);
        if (max_dim >= 32u && max_dim <= 512u) {
            score += 1e9;
        } else if (max_dim > 512u) {
            score = 5e8 - static_cast<double>(max_dim);
        }
        if (score > best_score) {
            best_score = score;
            best_idx = i;
            best_w = fw;
            best_h = fh;
        }
    }

    if (best_w == 0u || best_h == 0u) {
        return std::unexpected("no valid favicon frame dimensions");
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(best_idx, &frame)) || !frame) {
        return std::unexpected("failed to decode selected favicon frame");
    }

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) || !converter) {
        return std::unexpected("failed to create WIC format converter");
    }
    if (FAILED(converter->Initialize(
            frame.Get(),
            GUID_WICPixelFormat32bppBGRA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom))) {
        return std::unexpected("failed to convert favicon to 32bpp BGRA");
    }

    // Preserve aspect ratio centered onto a square target_size x target_size canvas
    std::uint32_t dst_w = target_size;
    std::uint32_t dst_h = target_size;
    if (best_w != best_h) {
        if (best_w > best_h) {
            dst_h = std::max<std::uint32_t>(
                1u, static_cast<std::uint32_t>(std::lround(
                        static_cast<double>(target_size) * static_cast<double>(best_h) /
                        static_cast<double>(best_w))));
        } else {
            dst_w = std::max<std::uint32_t>(
                1u, static_cast<std::uint32_t>(std::lround(
                        static_cast<double>(target_size) * static_cast<double>(best_w) /
                        static_cast<double>(best_h))));
        }
    }

    ComPtr<IWICBitmapSource> source = converter;
    if (best_w != dst_w || best_h != dst_h) {
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler)) || !scaler) {
            return std::unexpected("failed to create WIC bitmap scaler");
        }
        if (FAILED(scaler->Initialize(
                converter.Get(), dst_w, dst_h, WICBitmapInterpolationModeHighQualityCubic))) {
            return std::unexpected("failed to scale favicon bitmap");
        }
        source = scaler;
    }

    std::vector<std::uint8_t> scaled_buf(static_cast<std::size_t>(dst_w) * dst_h * 4u, 0u);
    const UINT scaled_stride = dst_w * 4u;
    if (FAILED(source->CopyPixels(
            nullptr, scaled_stride, static_cast<UINT>(scaled_buf.size()), scaled_buf.data()))) {
        return std::unexpected("failed to copy WIC favicon pixels");
    }

    auto out_pixels = std::make_shared<std::vector<std::uint8_t>>(
        static_cast<std::size_t>(target_size) * target_size * 4u, 0u);
    if (dst_w == target_size && dst_h == target_size) {
        *out_pixels = std::move(scaled_buf);
    } else {
        const std::uint32_t ox = (target_size - dst_w) / 2u;
        const std::uint32_t oy = (target_size - dst_h) / 2u;
        const std::size_t dst_stride = static_cast<std::size_t>(target_size) * 4u;
        for (std::uint32_t y = 0u; y < dst_h; ++y) {
            std::memcpy(
                out_pixels->data() + static_cast<std::size_t>(oy + y) * dst_stride +
                    static_cast<std::size_t>(ox) * 4u,
                scaled_buf.data() + static_cast<std::size_t>(y) * scaled_stride,
                scaled_stride);
        }
    }

    const auto source_size = std::max(best_w, best_h);
#elif defined(__ANDROID__)
    const auto decode = android_decoder.load();
    auto out_pixels = std::make_shared<std::vector<std::uint8_t>>(target_size * target_size * 4u);
    if (!decode || !decode(raw_bytes, target_size, *out_pixels)) {
        return std::unexpected("Android favicon decode failed");
    }
    const auto source_size = target_size;
#endif
#if defined(_WIN32) || defined(__ANDROID__)
    DecodedFavicon icon;
    icon.width = target_size;
    icon.height = target_size;
    icon.source_size = source_size;
    icon.cache_hash = fnv1a_64(*out_pixels);
    icon.dark_glyph = detect_dark_glyph(target_size, target_size, *out_pixels);
    icon.bgra = std::move(out_pixels);
    return icon;
#else
    (void)target_size;
    return std::unexpected("no favicon decoder for this platform");
#endif
}

std::expected<std::vector<std::uint8_t>, std::string> encode_bgra_to_png(
    std::uint32_t width,
    std::uint32_t height,
    std::span<const std::uint8_t> bgra) {
    if (width == 0u || height == 0u ||
        bgra.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u) {
        return std::unexpected("invalid BGRA buffer dimensions for PNG encoding");
    }

#ifdef _WIN32
    using Microsoft::WRL::ComPtr;
    ComInitGuard com_guard;

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(create_wic_factory(factory)) || !factory) {
        return std::unexpected("failed to initialize WIC factory for PNG encoding");
    }

    ComPtr<IStream> mem_stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &mem_stream)) || !mem_stream) {
        return std::unexpected("failed to create memory stream for PNG encoding");
    }

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) || !encoder) {
        return std::unexpected("failed to create WIC PNG encoder");
    }
    if (FAILED(encoder->Initialize(mem_stream.Get(), WICBitmapEncoderNoCache))) {
        return std::unexpected("failed to initialize WIC PNG encoder");
    }

    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(encoder->CreateNewFrame(&frame, nullptr)) || !frame) {
        return std::unexpected("failed to create WIC PNG frame");
    }
    if (FAILED(frame->Initialize(nullptr))) {
        return std::unexpected("failed to initialize WIC PNG frame");
    }
    if (FAILED(frame->SetSize(width, height))) {
        return std::unexpected("failed to set WIC PNG frame size");
    }
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    if (FAILED(frame->SetPixelFormat(&fmt))) {
        return std::unexpected("failed to set WIC PNG pixel format");
    }
    const UINT stride = width * 4u;
    if (FAILED(frame->WritePixels(
            height, stride, static_cast<UINT>(bgra.size()), const_cast<BYTE*>(bgra.data())))) {
        return std::unexpected("failed to write WIC PNG pixels");
    }
    if (FAILED(frame->Commit()) || FAILED(encoder->Commit())) {
        return std::unexpected("failed to commit WIC PNG stream");
    }

    HGLOBAL hglobal = nullptr;
    if (FAILED(GetHGlobalFromStream(mem_stream.Get(), &hglobal)) || !hglobal) {
        return std::unexpected("failed to retrieve PNG HGLOBAL buffer");
    }
    STATSTG st{};
    if (FAILED(mem_stream->Stat(&st, STATFLAG_NONAME))) {
        return std::unexpected("failed to stat PNG stream");
    }
    const std::size_t png_size = static_cast<std::size_t>(st.cbSize.QuadPart);
    if (png_size == 0u) {
        return std::unexpected("encoded PNG stream is empty");
    }
    const void* locked = GlobalLock(hglobal);
    if (!locked) {
        return std::unexpected("failed to lock PNG HGLOBAL buffer");
    }
    std::vector<std::uint8_t> out(png_size);
    std::memcpy(out.data(), locked, png_size);
    GlobalUnlock(hglobal);
    return out;
#else
    return std::unexpected("PNG encoding is only supported on Windows");
#endif
}

std::optional<DecodedFavicon> load_cached_favicon(
    const std::filesystem::path& cache_dir,
    std::string_view site_id,
    std::chrono::hours max_age) {
    if (cache_dir.empty() || !is_safe_site_id(site_id)) {
        return std::nullopt;
    }
    const auto file_path = cache_dir / (std::string(site_id) + ".png");
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file_path, ec) || ec) {
        return std::nullopt;
    }
    if (max_age.count() > 0) {
        const auto mtime = std::filesystem::last_write_time(file_path, ec);
        if (ec) return std::nullopt;
        const auto now = std::filesystem::file_time_type::clock::now();
        if (now > mtime && (now - mtime) > max_age) {
            return std::nullopt;
        }
    }
    auto bytes = infra::read_binary_file(file_path);
    if (!bytes || bytes->empty()) {
        return std::nullopt;
    }
    auto decoded = decode_favicon_bytes(*bytes, 48u);
    if (!decoded) {
        return std::nullopt;
    }
    return std::move(*decoded);
}

std::expected<DecodedFavicon, std::string> fetch_and_cache_favicon(
    const domain::WebsiteProbeTarget& target,
    const std::filesystem::path& cache_dir,
    std::optional<std::uint16_t> local_proxy_port,
    bool persist_to_disk,
    std::uint32_t timeout_ms) {
    auto try_fetch_decode = [&](std::string_view url, bool use_proxy) -> std::optional<DecodedFavicon> {
        infra::HttpRequest req;
        req.method = "GET";
        req.url = std::string(url);
        req.timeout_ms = std::clamp<std::uint32_t>(timeout_ms, 800u, 10000u);
        req.max_redirects = 5u;
        req.max_response_bytes = kMaxFaviconBytes;
        req.https_only = false;
        req.headers.emplace_back(
            "User-Agent",
            "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
            "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");
        req.headers.emplace_back(
            "Accept",
            "image/png,image/x-icon,image/vnd.microsoft.icon,image/webp,image/*;q=0.8,*/*;q=0.5");

        if (use_proxy && local_proxy_port && *local_proxy_port > 0u && !url_is_loopback(url)) {
            req.proxy_kind = infra::HttpProxyKind::NamedProxy;
            req.proxy_host_port = std::format("127.0.0.1:{}", *local_proxy_port);
        } else {
            req.proxy_kind = infra::HttpProxyKind::BypassProxy;
        }

        auto resp = infra::http_request(req);
        if (!resp || resp->status_code != 200u || resp->body.empty()) {
            return std::nullopt;
        }
        const auto raw_span = std::span<const std::uint8_t>(
            reinterpret_cast<const std::uint8_t*>(resp->body.data()), resp->body.size());
        auto decoded = decode_favicon_bytes(raw_span, 48u);
        if (!decoded) {
            return std::nullopt;
        }
        return std::move(*decoded);
    };

    auto persist_and_return = [&](DecodedFavicon icon) -> std::expected<DecodedFavicon, std::string> {
        if (persist_to_disk && !cache_dir.empty() && is_safe_site_id(target.id)) {
            if (auto png = encode_bgra_to_png(icon.width, icon.height, *icon.bgra)) {
                std::error_code ec;
                std::filesystem::create_directories(cache_dir, ec);
                (void)infra::write_atomic_bytes(cache_dir / (target.id + ".png"), *png);
            }
        }
        return icon;
    };

    // Deterministic loopback path for unit tests
    if (!target.probe_url.empty() && url_is_loopback(target.probe_url)) {
        if (auto icon = try_fetch_decode(target.probe_url, false)) {
            return persist_and_return(std::move(*icon));
        }
        return std::unexpected("loopback favicon fetch failed");
    }

    const std::string host = domain::trim_copy(target.host);
    if (host.empty()) {
        return std::unexpected("empty website host");
    }

    std::optional<DecodedFavicon> best_fallback;
    auto consider = [&](std::optional<DecodedFavicon> cand) -> bool {
        if (!cand) return false;
        if (cand->source_size >= 24u) {
            best_fallback = std::move(*cand);
            return true;
        }
        if (!best_fallback || cand->source_size > best_fallback->source_size) {
            best_fallback = std::move(*cand);
        }
        return false;
    };

    const bool has_proxy = (local_proxy_port && *local_proxy_port > 0u);
    auto fetch_with_route_pref = [&](std::string_view url, bool prefer_proxy) -> std::optional<DecodedFavicon> {
        if (prefer_proxy && has_proxy) {
            if (auto r = try_fetch_decode(url, true)) return r;
            return try_fetch_decode(url, false);
        }
        if (auto r = try_fetch_decode(url, false)) return r;
        if (has_proxy) return try_fetch_decode(url, true);
        return std::nullopt;
    };

    // Candidate 1: Direct origin /favicon.ico (+ www.<host> if bare apex domain)
    std::vector<std::string> origin_urls;
    origin_urls.push_back(std::format("https://{}/favicon.ico", host));
    if (std::count(host.begin(), host.end(), '.') == 1 && !domain::istarts_with(host, "www.")) {
        origin_urls.push_back(std::format("https://www.{}/favicon.ico", host));
    }

    for (const auto& url : origin_urls) {
        if (consider(fetch_with_route_pref(url, target.overseas))) {
            return persist_and_return(std::move(*best_fallback));
        }
    }

    // Candidate 2: High-res official favicon services for Cloudflare-gated / SPA / SVG-only / 16px-only sites
    const std::array<std::string, 2> service_urls = {
        std::format("https://www.google.com/s2/favicons?domain={}&sz=64", host),
        std::format("https://icons.duckduckgo.com/ip3/{}.ico", host),
    };
    for (const auto& url : service_urls) {
        if (consider(fetch_with_route_pref(url, true))) {
            return persist_and_return(std::move(*best_fallback));
        }
    }

    if (best_fallback) {
        return persist_and_return(std::move(*best_fallback));
    }
    return std::unexpected(std::format("no decodable favicon found for {}", host));
}

void fetch_favicons_batch(
    std::span<const domain::WebsiteProbeTarget> targets,
    const std::filesystem::path& cache_dir,
    std::optional<std::uint16_t> local_proxy_port,
    bool persist_to_disk,
    const std::function<void(const std::string&, DecodedFavicon)>& on_each,
    std::uint32_t timeout_ms,
    std::size_t max_concurrency) {
    if (targets.empty()) return;

    std::vector<domain::WebsiteProbeTarget> missing;
    missing.reserve(targets.size());
    for (const auto& t : targets) {
        if (persist_to_disk && !cache_dir.empty()) {
            if (auto cached = load_cached_favicon(cache_dir, t.id)) {
                if (on_each) on_each(t.id, std::move(*cached));
                continue;
            }
        }
        missing.push_back(t);
    }
    if (missing.empty()) return;

    const std::size_t worker_count = std::clamp<std::size_t>(
        max_concurrency == 0u ? 6u : max_concurrency, 1u, missing.size());
    std::atomic<std::size_t> next_idx{0u};
    std::mutex cb_mu;

    std::vector<std::thread> workers;
    workers.reserve(worker_count);
    for (std::size_t w = 0u; w < worker_count; ++w) {
        workers.emplace_back([&]() {
            for (;;) {
                const std::size_t i = next_idx.fetch_add(1u, std::memory_order_relaxed);
                if (i >= missing.size()) break;
                auto res = fetch_and_cache_favicon(
                    missing[i], cache_dir, local_proxy_port, persist_to_disk, timeout_ms);
                if (res && on_each) {
                    std::lock_guard lk(cb_mu);
                    on_each(missing[i].id, std::move(*res));
                }
            }
        });
    }
    for (auto& th : workers) {
        if (th.joinable()) th.join();
    }
}

} // namespace cclash::engine
