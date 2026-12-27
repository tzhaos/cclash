#pragma once

#include <android/log.h>
#include <jni.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Included by src/android/host/android_jni.cpp after `import cgui; import cbase; import cclash.core;`.

namespace cclash::android::detail {

constexpr const char* kLogTag = "cclash_jni";

struct JniCache {
    JavaVM* jvm = nullptr;
    jobject bridge_object = nullptr;
    jweak activity_ref = nullptr;
    jclass bridge_class = nullptr;
    jclass text_raster_class = nullptr;
    jclass http_result_class = nullptr;
    jclass platform_host_class = nullptr;
    jclass app_badge_class = nullptr;

    jmethodID request_vsync_method = nullptr;
    jmethodID schedule_timer_method = nullptr;
    jmethodID set_clipboard_method = nullptr;
    jmethodID get_clipboard_method = nullptr;
    jmethodID copy_clipboard_method = nullptr;
    jmethodID rasterize_text_method = nullptr;
    jmethodID http_send_method = nullptr;
    jmethodID http_download_method = nullptr;
    jmethodID protect_secret_method = nullptr;
    jmethodID unprotect_secret_method = nullptr;
    jmethodID start_vpn_method = nullptr;
    jmethodID stop_vpn_method = nullptr;
    jmethodID reload_vpn_method = nullptr;
    jmethodID is_vpn_running_method = nullptr;
    jmethodID update_vpn_notification_method = nullptr;
    jmethodID open_per_app_picker_method = nullptr;
    jmethodID open_text_prompt_method = nullptr;
    jmethodID open_file_picker_method = nullptr;
    jmethodID export_file_saf_method = nullptr;
    jmethodID open_backup_zip_picker_method = nullptr;
    jmethodID install_apk_method = nullptr;
    jmethodID schedule_background_jobs_method = nullptr;
    jmethodID notify_theme_changed_method = nullptr;
    jmethodID show_toast_method = nullptr;
    jmethodID on_native_ui_action_method = nullptr;
    jmethodID rasterize_svg_method = nullptr;

    jmethodID decode_image_method = nullptr;
    jmethodID resolve_app_badge_method = nullptr;
    jmethodID host_get_clipboard_method = nullptr;
    jmethodID get_device_abi_method = nullptr;

    jfieldID app_badge_label_field = nullptr;
    jfieldID app_badge_bgra_field = nullptr;
    jfieldID app_badge_width_field = nullptr;
    jfieldID app_badge_height_field = nullptr;

    jfieldID text_raster_width_field = nullptr;
    jfieldID text_raster_height_field = nullptr;
    jfieldID text_raster_line_height_field = nullptr;
    jfieldID text_raster_line_count_field = nullptr;
    jfieldID text_raster_alpha_field = nullptr;

    jfieldID http_result_ok_field = nullptr;
    jfieldID http_result_status_code_field = nullptr;
    jfieldID http_result_body_field = nullptr;
    jfieldID http_result_headers_field = nullptr;
    jfieldID http_result_etag_field = nullptr;
    jfieldID http_result_error_field = nullptr;
    jfieldID http_result_bytes_written_field = nullptr;
    jfieldID http_result_sha256_field = nullptr;
};

struct ScopedJni {
    JavaVM* jvm = nullptr;
    JNIEnv* env = nullptr;
    bool attached = false;
    explicit ScopedJni(JavaVM* vm) : jvm(vm) {
        if (!jvm) return;
        if (jvm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
            attached = (jvm->AttachCurrentThread(&env, nullptr) == JNI_OK);
        }
    }
    ~ScopedJni() {
        if (attached && jvm) jvm->DetachCurrentThread();
    }
};

template <typename T = jobject>
struct LocalRef {
    JNIEnv* env = nullptr;
    T ref = nullptr;
    LocalRef(JNIEnv* jni_env, T local_ref) noexcept : env(jni_env), ref(local_ref) {}
    ~LocalRef() {
        if (env && ref) env->DeleteLocalRef(ref);
    }
    LocalRef(const LocalRef&) = delete;
    LocalRef& operator=(const LocalRef&) = delete;
    explicit operator bool() const noexcept { return ref != nullptr; }
    T get() const noexcept { return ref; }
};

inline void clear_jni_exception(JNIEnv* env, const char* context) {
    if (env && env->ExceptionCheck()) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "JNI exception in %s", context);
        env->ExceptionDescribe();
        env->ExceptionClear();
    }
}

inline std::string from_jstring(JNIEnv* env, jstring java_str) {
    if (!env || !java_str) return {};
    const jsize length = env->GetStringUTFLength(java_str);
    if (length <= 0) return {};
    const char* utf = env->GetStringUTFChars(java_str, nullptr);
    if (!utf) return {};
    std::string out(utf, static_cast<std::size_t>(length));
    env->ReleaseStringUTFChars(java_str, utf);
    return out;
}

inline LocalRef<jstring> to_jstring(JNIEnv* env, std::string_view text) {
    std::string owned(text);
    return {env, env ? env->NewStringUTF(owned.c_str()) : nullptr};
}

inline void install_platform_bridges(JniCache& cache) {
    cgui::set_svg_rasterizer([&cache](
        std::string_view xml, std::int32_t width, std::int32_t height, std::vector<std::uint8_t>& pixels) {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.rasterize_svg_method) return false;
        auto svg = to_jstring(jni.env, xml);
        if (!svg) { clear_jni_exception(jni.env, "SVG source"); return false; }
        LocalRef<jbyteArray> bytes(jni.env, static_cast<jbyteArray>(
            jni.env->CallObjectMethod(cache.bridge_object, cache.rasterize_svg_method, svg.get(), width, height)));
        clear_jni_exception(jni.env, "rasterizeSvg");
        const jsize size = width * height * 4;
        if (!bytes || jni.env->GetArrayLength(bytes.get()) != size) return false;
        pixels.resize(static_cast<std::size_t>(size));
        jni.env->GetByteArrayRegion(bytes.get(), 0, size, reinterpret_cast<jbyte*>(pixels.data()));
        if (!jni.env->ExceptionCheck()) return true;
        clear_jni_exception(jni.env, "SVG pixels");
        return false;
    });

    cgui::HostEmbedderHooks hooks;
    hooks.request_vsync_frame = [&cache]() {
        ScopedJni jni(cache.jvm);
        if (jni.env && cache.bridge_object && cache.request_vsync_method) {
            jni.env->CallVoidMethod(cache.bridge_object, cache.request_vsync_method);
            clear_jni_exception(jni.env, "requestVsyncFrame");
        }
    };
    hooks.schedule_timer = [&cache](std::uint32_t delay_ms) {
        ScopedJni jni(cache.jvm);
        if (jni.env && cache.bridge_object && cache.schedule_timer_method) {
            jni.env->CallVoidMethod(cache.bridge_object, cache.schedule_timer_method, static_cast<jint>(delay_ms));
            clear_jni_exception(jni.env, "scheduleTimer");
        }
    };
    hooks.set_clipboard = [&cache](std::string_view text) {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.set_clipboard_method) return;
        auto java_text = to_jstring(jni.env, text);
        jni.env->CallVoidMethod(cache.bridge_object, cache.set_clipboard_method, java_text.get());
        clear_jni_exception(jni.env, "setClipboardText");
    };
    hooks.get_clipboard = [&cache]() -> std::optional<std::string> {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.get_clipboard_method) return std::nullopt;
        LocalRef<jstring> text(jni.env, static_cast<jstring>(
            jni.env->CallObjectMethod(cache.bridge_object, cache.get_clipboard_method)));
        clear_jni_exception(jni.env, "getClipboardText");
        return text ? std::optional<std::string>{from_jstring(jni.env, text.get())} : std::nullopt;
    };
    cgui::set_host_embedder_hooks(std::move(hooks));

    cgui::ExternalTextRasterizer rasterizer;
    rasterizer.layout_and_rasterize = [&cache](std::string_view text, const cgui::TextStyle& style,
                                               std::optional<cgui::Pixels> wrap_width, float scale,
                                               cgui::TextureAtlas& atlas, cgui::ShapedText& out) -> bool {
        if (text.empty()) {
            const float line_height = std::max(1.0f, style.font_size.value * std::max(1.0f, style.line_height_ratio));
            out.size = {cgui::px(0.0f), cgui::px(line_height)};
            out.line_height = cgui::px(line_height);
            out.line_count = 1;
            return true;
        }
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.rasterize_text_method) return false;
        auto java_text = to_jstring(jni.env, text);
        const jfloat font_px = style.font_size.value * scale;
        const jint weight = static_cast<jint>(style.font.weight);
        const jboolean mono = (style.font.family.find("Mono") != std::string::npos ||
                               style.font.family.find("Consolas") != std::string::npos) ? JNI_TRUE : JNI_FALSE;
        const jfloat max_width = (wrap_width && wrap_width->value > 0.0f) ? (wrap_width->value * scale) : -1.0f;
        LocalRef<jobject> result(jni.env, jni.env->CallObjectMethod(
            cache.bridge_object, cache.rasterize_text_method, java_text.get(), font_px, weight, mono, max_width,
            style.ellipsis ? JNI_TRUE : JNI_FALSE));
        clear_jni_exception(jni.env, "rasterizeText");
        if (!result) return false;

        const std::int32_t width = jni.env->GetIntField(result.get(), cache.text_raster_width_field);
        const std::int32_t height = jni.env->GetIntField(result.get(), cache.text_raster_height_field);
        const float line_height_px = jni.env->GetFloatField(result.get(), cache.text_raster_line_height_field);
        const std::int32_t line_count = jni.env->GetIntField(result.get(), cache.text_raster_line_count_field);
        LocalRef<jbyteArray> alpha(jni.env, static_cast<jbyteArray>(
            jni.env->GetObjectField(result.get(), cache.text_raster_alpha_field)));
        if (width <= 0 || height <= 0 || !alpha) return false;
        const std::size_t pixel_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        if (static_cast<std::size_t>(jni.env->GetArrayLength(alpha.get())) < pixel_count) return false;

        std::vector<std::uint8_t> pixels(pixel_count);
        jni.env->GetByteArrayRegion(alpha.get(), 0, static_cast<jsize>(pixel_count), reinterpret_cast<jbyte*>(pixels.data()));

        std::uint64_t hash_primary = 14695981039346656037ull;
        for (char ch : text) {
            hash_primary ^= static_cast<std::uint8_t>(ch);
            hash_primary *= 1099511628211ull;
        }
        const std::uint64_t hash_secondary =
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(width)) << 40) ^
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(height)) << 20) ^
            (static_cast<std::uint64_t>(static_cast<std::uint32_t>(std::lround(font_px * 4.0f))) << 6) ^
            (static_cast<std::uint64_t>(weight / 100) << 2) ^ (mono ? 2ull : 0ull) ^ (style.ellipsis ? 1ull : 0ull);
        const cgui::AtlasTile tile = atlas.insert(
            {hash_primary ^ 0x5354415449434C41ull, hash_secondary}, cgui::AtlasKind::Monochrome,
            {cgui::DevicePixels{width}, cgui::DevicePixels{height}}, pixels);
        if (!tile.valid()) return false;

        out.size = {cgui::px(static_cast<float>(width) / scale), cgui::px(static_cast<float>(height) / scale)};
        out.line_height = cgui::px(std::max(1.0f, line_height_px / scale));
        out.line_count = static_cast<std::uint32_t>(std::max<std::int32_t>(1, line_count));
        cgui::ShapedGlyph glyph;
        glyph.position = {cgui::ScaledPixels{0.0f}, cgui::ScaledPixels{0.0f}};
        glyph.size = {cgui::ScaledPixels{static_cast<float>(width)}, cgui::ScaledPixels{static_cast<float>(height)}};
        glyph.tile = tile;
        out.glyphs.assign(1, glyph);
        return true;
    };
    cgui::set_external_text_rasterizer(std::move(rasterizer));

    cbase::HttpTransportBackend http;
    http.send = [&cache](const cbase::HttpRequest& request) -> std::expected<cbase::HttpResponse, std::string> {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.http_send_method) {
            return std::unexpected("HTTP bridge unavailable");
        }
        auto java_method = to_jstring(jni.env, request.method);
        auto java_url = to_jstring(jni.env, request.url);
        auto java_user_agent = to_jstring(jni.env, request.user_agent);
        std::string headers_text;
        for (const auto& header : request.headers) {
            headers_text += header.name + ": " + header.value + "\n";
        }
        auto java_headers = to_jstring(jni.env, headers_text);
        LocalRef<jbyteArray> java_body(jni.env, request.body.empty()
            ? nullptr
            : jni.env->NewByteArray(static_cast<jsize>(request.body.size())));
        if (java_body) {
            jni.env->SetByteArrayRegion(
                java_body.get(), 0, static_cast<jsize>(request.body.size()),
                reinterpret_cast<const jbyte*>(request.body.data()));
        }

        LocalRef<jobject> response(jni.env, jni.env->CallObjectMethod(
            cache.bridge_object, cache.http_send_method, java_method.get(), java_url.get(),
            java_user_agent.get(), java_headers.get(), java_body.get(),
            request.local_proxy_port ? static_cast<jint>(*request.local_proxy_port) : 0,
            static_cast<jint>(request.timeout_ms), static_cast<jint>(request.max_response_bytes),
            request.follow_redirects ? JNI_TRUE : JNI_FALSE));
        clear_jni_exception(jni.env, "httpSend");
        if (!response) return std::unexpected("OkHttp bridge returned null");

        const bool ok = jni.env->GetBooleanField(response.get(), cache.http_result_ok_field) == JNI_TRUE;
        const auto status_code = static_cast<std::uint16_t>(
            jni.env->GetIntField(response.get(), cache.http_result_status_code_field));
        LocalRef<jbyteArray> resp_body(jni.env, static_cast<jbyteArray>(
            jni.env->GetObjectField(response.get(), cache.http_result_body_field)));
        LocalRef<jstring> resp_headers(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_headers_field)));
        LocalRef<jstring> resp_etag(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_etag_field)));
        LocalRef<jstring> resp_error(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_error_field)));

        if (!ok) {
            std::string error = from_jstring(jni.env, resp_error.get());
            return std::unexpected(error.empty() ? "HTTP request failed" : error);
        }
        cbase::HttpResponse out;
        out.status_code = status_code;
        out.etag = from_jstring(jni.env, resp_etag.get());
        if (resp_body) {
            const jsize byte_len = jni.env->GetArrayLength(resp_body.get());
            if (byte_len > 0) {
                out.body.resize(static_cast<std::size_t>(byte_len));
                jni.env->GetByteArrayRegion(resp_body.get(), 0, byte_len, reinterpret_cast<jbyte*>(out.body.data()));
            }
        }
        const std::string raw_headers = from_jstring(jni.env, resp_headers.get());
        for (std::size_t pos = 0; pos < raw_headers.size();) {
            const std::size_t newline = raw_headers.find('\n', pos);
            std::string_view line = (newline == std::string::npos)
                                        ? std::string_view(raw_headers).substr(pos)
                                        : std::string_view(raw_headers).substr(pos, newline - pos);
            if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
            if (const auto colon = line.find(':'); colon != std::string_view::npos && colon > 0) {
                const auto name = cclash::domain::trim_sv(line.substr(0, colon));
                const auto value = cclash::domain::trim_sv(line.substr(colon + 1));
                if (!name.empty()) out.headers.push_back({std::string(name), std::string(value)});
            }
            if (newline == std::string::npos) break;
            pos = newline + 1;
        }
        return out;
    };
    http.download_to_file = [&cache](const cbase::HttpRequest& request, const std::filesystem::path& dest_path,
                                     std::function<void(uint64_t, uint64_t)>, const std::atomic<bool>*)
        -> std::expected<cbase::HttpDownloadResult, std::string> {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.http_download_method) {
            return std::unexpected("HTTP download unavailable");
        }
        auto java_url = to_jstring(jni.env, request.url);
        auto java_dest = to_jstring(jni.env, cbase::path_to_utf8(dest_path));
        auto java_user_agent = to_jstring(jni.env, request.user_agent);
        LocalRef<jobject> response(jni.env, jni.env->CallObjectMethod(
            cache.bridge_object, cache.http_download_method, java_url.get(), java_dest.get(),
            java_user_agent.get(), request.local_proxy_port ? static_cast<jint>(*request.local_proxy_port) : 0,
            static_cast<jint>(request.timeout_ms)));
        clear_jni_exception(jni.env, "httpDownload");
        if (!response) return std::unexpected("OkHttp download returned null");
        const bool ok = jni.env->GetBooleanField(response.get(), cache.http_result_ok_field) == JNI_TRUE;
        const auto status_code = static_cast<std::uint16_t>(
            jni.env->GetIntField(response.get(), cache.http_result_status_code_field));
        const auto bytes_written = static_cast<std::uint64_t>(
            jni.env->GetLongField(response.get(), cache.http_result_bytes_written_field));
        LocalRef<jstring> sha256_hex(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_sha256_field)));
        LocalRef<jstring> resp_etag(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_etag_field)));
        LocalRef<jstring> resp_error(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(response.get(), cache.http_result_error_field)));
        if (!ok) {
            std::string error = from_jstring(jni.env, resp_error.get());
            return std::unexpected(error.empty() ? "Download failed" : error);
        }
        return cbase::HttpDownloadResult{
            status_code, bytes_written, bytes_written,
            from_jstring(jni.env, sha256_hex.get()), from_jstring(jni.env, resp_etag.get())};
    };
    cbase::set_http_transport_backend(std::move(http));

    cbase::SecretVaultBackend vault;
    vault.protect = [&cache](std::string_view plaintext, std::string_view) -> std::expected<std::string, std::string> {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.protect_secret_method) {
            return std::unexpected("KeyStore unavailable");
        }
        auto java_plain = to_jstring(jni.env, plaintext);
        LocalRef<jstring> out(jni.env, static_cast<jstring>(
            jni.env->CallObjectMethod(cache.bridge_object, cache.protect_secret_method, java_plain.get())));
        clear_jni_exception(jni.env, "protectSecret");
        return out ? std::expected<std::string, std::string>{from_jstring(jni.env, out.get())}
                   : std::unexpected("protectSecret null");
    };
    vault.unprotect = [&cache](std::string_view ciphertext, std::string_view) -> std::expected<std::string, std::string> {
        ScopedJni jni(cache.jvm);
        if (!jni.env || !cache.bridge_object || !cache.unprotect_secret_method) {
            return std::unexpected("KeyStore unavailable");
        }
        auto java_cipher = to_jstring(jni.env, ciphertext);
        LocalRef<jstring> out(jni.env, static_cast<jstring>(
            jni.env->CallObjectMethod(cache.bridge_object, cache.unprotect_secret_method, java_cipher.get())));
        clear_jni_exception(jni.env, "unprotectSecret");
        return out ? std::expected<std::string, std::string>{from_jstring(jni.env, out.get())}
                   : std::unexpected("unprotectSecret null");
    };
    cbase::set_secret_vault_backend(std::move(vault));
}

} // namespace cclash::android::detail
