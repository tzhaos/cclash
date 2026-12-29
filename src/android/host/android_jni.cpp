#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

import std;
import cgui;
import cbase;
import cclash.core;
import cclash.android;

#include "host/jni_bridge.hpp"

namespace {

using namespace cclash::android::detail;

std::mutex g_jni_mutex;
JniCache g_jni;
std::unique_ptr<cclash::android::AndroidAppController> g_controller;

bool decode_image(std::span<const std::uint8_t> bytes, std::uint32_t target_size, std::span<std::uint8_t> pixels) {
    ScopedJni jni(g_jni.jvm);
    if (!jni.env || !g_jni.platform_host_class || !g_jni.decode_image_method) return false;
    const auto input_len = static_cast<jsize>(bytes.size());
    LocalRef<jbyteArray> input(jni.env, jni.env->NewByteArray(input_len));
    if (!input) { clear_jni_exception(jni.env, "image allocation"); return false; }
    jni.env->SetByteArrayRegion(input.get(), 0, input_len, reinterpret_cast<const jbyte*>(bytes.data()));
    if (jni.env->ExceptionCheck()) { clear_jni_exception(jni.env, "image bytes"); return false; }
    LocalRef<jbyteArray> result(jni.env, static_cast<jbyteArray>(jni.env->CallStaticObjectMethod(
        g_jni.platform_host_class, g_jni.decode_image_method, input.get(), static_cast<jint>(target_size))));
    if (jni.env->ExceptionCheck()) { clear_jni_exception(jni.env, "decodeImageToBgra"); return false; }
    const auto expected_len = static_cast<jsize>(pixels.size());
    if (!result || jni.env->GetArrayLength(result.get()) != expected_len) return false;
    jni.env->GetByteArrayRegion(result.get(), 0, expected_len, reinterpret_cast<jbyte*>(pixels.data()));
    if (jni.env->ExceptionCheck()) { clear_jni_exception(jni.env, "image pixels"); return false; }
    return true;
}

cclash::android::AndroidHostActions make_host_actions() {
    cclash::android::AndroidHostActions actions;
    actions.start_vpn = [](const std::filesystem::path&, const std::filesystem::path& yaml_path,
                           std::string_view controller_addr, std::string_view secret,
                           const cclash::domain::AppSettings& settings)
        -> std::expected<cclash::domain::KernelRunningInfo, std::string> {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.start_vpn_method) {
            return std::unexpected("VPN bridge unavailable");
        }
        std::string packages_csv;
        for (std::size_t i = 0; i < settings.tun_scope_entries.size(); ++i) {
            if (i > 0) packages_csv += ',';
            packages_csv += settings.tun_scope_entries[i].value;
        }
        auto java_yaml = to_jstring(jni.env, cbase::path_to_utf8(yaml_path));
        auto java_ctrl = to_jstring(jni.env, controller_addr);
        auto java_secret = to_jstring(jni.env, secret);
        auto java_packages = to_jstring(jni.env, packages_csv);
        auto java_node = to_jstring(jni.env, g_controller ? g_controller->active_node_display_name() : std::string{});
        LocalRef<jstring> java_error(jni.env, static_cast<jstring>(jni.env->CallObjectMethod(
            g_jni.bridge_object, g_jni.start_vpn_method, java_yaml.get(), java_ctrl.get(), java_secret.get(),
            static_cast<jint>(settings.tun_scope_mode), java_packages.get(),
            settings.ipv6_enabled ? JNI_TRUE : JNI_FALSE, static_cast<jint>(settings.tun_mtu), java_node.get())));
        clear_jni_exception(jni.env, "startVpn");
        if (std::string error = from_jstring(jni.env, java_error.get()); !error.empty()) {
            return std::unexpected(error);
        }
        return cclash::domain::KernelRunningInfo{
            "Mihomo v1.19.36", std::string{controller_addr}, std::string{secret}, 0, yaml_path};
    };
    actions.stop_vpn = []() {
        ScopedJni jni(g_jni.jvm);
        if (jni.env && g_jni.bridge_object && g_jni.stop_vpn_method) {
            jni.env->CallVoidMethod(g_jni.bridge_object, g_jni.stop_vpn_method);
            clear_jni_exception(jni.env, "stopVpn");
        }
    };
    actions.reload_vpn = [](const std::filesystem::path& yaml_path) -> std::expected<void, std::string> {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.reload_vpn_method) {
            return std::unexpected("Reload bridge unavailable");
        }
        auto java_yaml = to_jstring(jni.env, cbase::path_to_utf8(yaml_path));
        LocalRef<jstring> java_error(jni.env, static_cast<jstring>(
            jni.env->CallObjectMethod(g_jni.bridge_object, g_jni.reload_vpn_method, java_yaml.get())));
        clear_jni_exception(jni.env, "reloadVpn");
        if (std::string error = from_jstring(jni.env, java_error.get()); !error.empty()) {
            return std::unexpected(error);
        }
        return {};
    };
    actions.is_vpn_running = []() -> bool {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.is_vpn_running_method) return false;
        const jboolean running = jni.env->CallBooleanMethod(g_jni.bridge_object, g_jni.is_vpn_running_method);
        clear_jni_exception(jni.env, "isVpnRunning");
        return running == JNI_TRUE;
    };
    actions.update_vpn_notification = [](std::uint64_t download_bps, std::uint64_t upload_bps,
                                         std::uint32_t conn_count, std::string_view active_node) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.update_vpn_notification_method) return;
        auto java_node = to_jstring(jni.env, active_node);
        jni.env->CallVoidMethod(
            g_jni.bridge_object, g_jni.update_vpn_notification_method,
            static_cast<jlong>(download_bps), static_cast<jlong>(upload_bps),
            static_cast<jint>(conn_count), java_node.get());
        clear_jni_exception(jni.env, "updateVpnNotification");
    };
    actions.open_per_app_picker = [](int mode, std::string_view packages_json) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.open_per_app_picker_method) return;
        auto java_packages = to_jstring(jni.env, packages_json);
        jni.env->CallVoidMethod(
            g_jni.bridge_object, g_jni.open_per_app_picker_method, static_cast<jint>(mode), java_packages.get());
        clear_jni_exception(jni.env, "openPerAppPicker");
    };
    actions.open_text_prompt = [](std::string_view prompt_id, std::string_view title,
                                  std::string_view hint, std::string_view initial_value) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.open_text_prompt_method) return;
        auto java_id = to_jstring(jni.env, prompt_id);
        auto java_title = to_jstring(jni.env, title);
        auto java_hint = to_jstring(jni.env, hint);
        auto java_initial = to_jstring(jni.env, initial_value);
        jni.env->CallVoidMethod(
            g_jni.bridge_object, g_jni.open_text_prompt_method,
            java_id.get(), java_title.get(), java_hint.get(), java_initial.get());
        clear_jni_exception(jni.env, "openTextPrompt");
    };
    actions.open_file_picker = []() {
        ScopedJni jni(g_jni.jvm);
        if (jni.env && g_jni.bridge_object && g_jni.open_file_picker_method) {
            jni.env->CallVoidMethod(g_jni.bridge_object, g_jni.open_file_picker_method);
            clear_jni_exception(jni.env, "openFilePicker");
        }
    };
    actions.export_file_saf = [](std::string_view suggested_name, std::string_view temp_file_path) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.export_file_saf_method) return;
        auto java_name = to_jstring(jni.env, suggested_name);
        auto java_path = to_jstring(jni.env, temp_file_path);
        jni.env->CallVoidMethod(
            g_jni.bridge_object, g_jni.export_file_saf_method, java_name.get(), java_path.get());
        clear_jni_exception(jni.env, "exportFileSaf");
    };
    actions.open_backup_zip_picker = []() {
        ScopedJni jni(g_jni.jvm);
        if (jni.env && g_jni.bridge_object && g_jni.open_backup_zip_picker_method) {
            jni.env->CallVoidMethod(g_jni.bridge_object, g_jni.open_backup_zip_picker_method);
            clear_jni_exception(jni.env, "openBackupZipPicker");
        }
    };
    actions.install_apk = [](std::string_view apk_path) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.install_apk_method) return;
        auto java_path = to_jstring(jni.env, apk_path);
        jni.env->CallVoidMethod(g_jni.bridge_object, g_jni.install_apk_method, java_path.get());
        clear_jni_exception(jni.env, "installApk");
    };
    actions.schedule_background_jobs = [](std::int32_t sub_hours, std::int32_t sync_hours,
                                          std::int32_t geo_hours, bool auto_start_boot) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.schedule_background_jobs_method) return;
        jni.env->CallVoidMethod(
            g_jni.bridge_object, g_jni.schedule_background_jobs_method,
            static_cast<jint>(sub_hours), static_cast<jint>(sync_hours), static_cast<jint>(geo_hours),
            auto_start_boot ? JNI_TRUE : JNI_FALSE);
        clear_jni_exception(jni.env, "scheduleBackgroundJobs");
    };
    actions.copy_to_clipboard = [](std::string_view text) {
        ScopedJni jni(g_jni.jvm);
        jmethodID method_id = g_jni.copy_clipboard_method ? g_jni.copy_clipboard_method : g_jni.set_clipboard_method;
        if (!jni.env || !g_jni.bridge_object || !method_id) return;
        auto java_text = to_jstring(jni.env, text);
        jni.env->CallVoidMethod(g_jni.bridge_object, method_id, java_text.get());
        clear_jni_exception(jni.env, "copyToClipboard");
    };
    actions.get_clipboard_text = []() -> std::string {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env) return {};
        LocalRef<jstring> text(jni.env, (g_jni.platform_host_class && g_jni.host_get_clipboard_method)
            ? static_cast<jstring>(jni.env->CallStaticObjectMethod(g_jni.platform_host_class, g_jni.host_get_clipboard_method))
            : ((g_jni.bridge_object && g_jni.get_clipboard_method)
                ? static_cast<jstring>(jni.env->CallObjectMethod(g_jni.bridge_object, g_jni.get_clipboard_method))
                : nullptr));
        clear_jni_exception(jni.env, "getClipboardText");
        return from_jstring(jni.env, text.get());
    };
    actions.get_device_abi = []() -> std::string {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.platform_host_class || !g_jni.get_device_abi_method) return "arm64-v8a";
        LocalRef<jstring> abi(jni.env, static_cast<jstring>(
            jni.env->CallStaticObjectMethod(g_jni.platform_host_class, g_jni.get_device_abi_method)));
        clear_jni_exception(jni.env, "getDeviceAbi");
        std::string out = from_jstring(jni.env, abi.get());
        return out.empty() ? std::string{"arm64-v8a"} : out;
    };
    actions.resolve_app_badge = [](std::string_view package_name, int size_px) -> std::optional<cclash::android::AndroidAppBadge> {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.platform_host_class || !g_jni.resolve_app_badge_method || !g_jni.app_badge_class) {
            return std::nullopt;
        }
        auto java_package = to_jstring(jni.env, package_name);
        LocalRef<jobject> result(jni.env, jni.env->CallStaticObjectMethod(
            g_jni.platform_host_class, g_jni.resolve_app_badge_method, java_package.get(), static_cast<jint>(size_px)));
        clear_jni_exception(jni.env, "resolveAppBadge");
        if (!result) return std::nullopt;
        cclash::android::AndroidAppBadge badge;
        LocalRef<jstring> label_ref(jni.env, static_cast<jstring>(
            jni.env->GetObjectField(result.get(), g_jni.app_badge_label_field)));
        LocalRef<jbyteArray> pixels_ref(jni.env, static_cast<jbyteArray>(
            jni.env->GetObjectField(result.get(), g_jni.app_badge_bgra_field)));
        badge.width = static_cast<int>(jni.env->GetIntField(result.get(), g_jni.app_badge_width_field));
        badge.height = static_cast<int>(jni.env->GetIntField(result.get(), g_jni.app_badge_height_field));
        badge.label = from_jstring(jni.env, label_ref.get());
        if (pixels_ref && badge.width > 0 && badge.height > 0) {
            const std::size_t expected = static_cast<std::size_t>(badge.width) * static_cast<std::size_t>(badge.height) * 4u;
            if (static_cast<std::size_t>(jni.env->GetArrayLength(pixels_ref.get())) >= expected) {
                badge.bgra.resize(expected);
                jni.env->GetByteArrayRegion(
                    pixels_ref.get(), 0, static_cast<jsize>(expected), reinterpret_cast<jbyte*>(badge.bgra.data()));
            }
        }
        clear_jni_exception(jni.env, "resolveAppBadge_fields");
        return (badge.label.empty() && badge.bgra.empty()) ? std::nullopt : std::optional{std::move(badge)};
    };
    actions.ui_action = [](std::string_view action_name, int value) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.activity_ref || !g_jni.on_native_ui_action_method) return;
        LocalRef<jobject> activity(jni.env, jni.env->NewLocalRef(g_jni.activity_ref));
        if (!activity) return;
        auto java_action = to_jstring(jni.env, action_name);
        jni.env->CallVoidMethod(
            activity.get(), g_jni.on_native_ui_action_method, java_action.get(), static_cast<jint>(value));
        clear_jni_exception(jni.env, "onNativeUiAction");
    };
    actions.notify_theme_changed = [](bool is_dark) {
        ScopedJni jni(g_jni.jvm);
        if (jni.env && g_jni.bridge_object && g_jni.notify_theme_changed_method) {
            jni.env->CallVoidMethod(
                g_jni.bridge_object, g_jni.notify_theme_changed_method, is_dark ? JNI_TRUE : JNI_FALSE);
            clear_jni_exception(jni.env, "notifyThemeChanged");
        }
    };
    actions.show_toast = [](std::string_view message) {
        ScopedJni jni(g_jni.jvm);
        if (!jni.env || !g_jni.bridge_object || !g_jni.show_toast_method) return;
        auto java_message = to_jstring(jni.env, message);
        jni.env->CallVoidMethod(g_jni.bridge_object, g_jni.show_toast_method, java_message.get());
        clear_jni_exception(jni.env, "showToast");
    };
    return actions;
}

} // namespace

extern "C" {

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*) {
    g_jni.jvm = vm;
    __android_log_print(ANDROID_LOG_INFO, kLogTag, "libcclash_android loaded");
    return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeInit(
    JNIEnv* env, jobject thiz, jstring data_dir, jstring device_name, jboolean is_zh, jboolean system_dark) {
    std::lock_guard lock(g_jni_mutex);
    auto reset_ref = [&](auto& global_ref) {
        if (global_ref) {
            env->DeleteGlobalRef(global_ref);
            global_ref = nullptr;
        }
    };
    reset_ref(g_jni.bridge_object);
    reset_ref(g_jni.bridge_class);
    reset_ref(g_jni.text_raster_class);
    reset_ref(g_jni.http_result_class);
    reset_ref(g_jni.platform_host_class);
    reset_ref(g_jni.app_badge_class);

    g_jni.bridge_object = env->NewGlobalRef(thiz);
    LocalRef<jclass> local_bridge_class(env, env->GetObjectClass(thiz));
    g_jni.bridge_class = static_cast<jclass>(env->NewGlobalRef(local_bridge_class.get()));
    auto cache_class = [&](const char* name) -> jclass {
        LocalRef<jclass> cls(env, env->FindClass(name));
        clear_jni_exception(env, name);
        return cls ? static_cast<jclass>(env->NewGlobalRef(cls.get())) : nullptr;
    };
    g_jni.text_raster_class = cache_class("dev/cclash/android/TextRasterResult");
    g_jni.http_result_class = cache_class("dev/cclash/android/HttpBridgeResult");
    g_jni.platform_host_class = cache_class("dev/cclash/android/PlatformHostBridge");
    g_jni.app_badge_class = cache_class("dev/cclash/android/AppBadgeResult");

    auto get_method = [&](jclass cls, const char* name, const char* sig) {
        jmethodID method_id = cls ? env->GetMethodID(cls, name, sig) : nullptr;
        clear_jni_exception(env, name);
        return method_id;
    };
    auto get_static_method = [&](jclass cls, const char* name, const char* sig) {
        jmethodID method_id = cls ? env->GetStaticMethodID(cls, name, sig) : nullptr;
        clear_jni_exception(env, name);
        return method_id;
    };
    auto get_field = [&](jclass cls, const char* name, const char* sig) {
        jfieldID field_id = cls ? env->GetFieldID(cls, name, sig) : nullptr;
        clear_jni_exception(env, name);
        return field_id;
    };

    g_jni.request_vsync_method = get_method(g_jni.bridge_class, "requestVsyncFrame", "()V");
    g_jni.schedule_timer_method = get_method(g_jni.bridge_class, "scheduleTimer", "(I)V");
    g_jni.set_clipboard_method = get_method(g_jni.bridge_class, "setClipboardText", "(Ljava/lang/String;)V");
    g_jni.get_clipboard_method = get_method(g_jni.bridge_class, "getClipboardText", "()Ljava/lang/String;");
    g_jni.copy_clipboard_method = get_method(g_jni.bridge_class, "copyToClipboard", "(Ljava/lang/String;)V");
    g_jni.rasterize_svg_method = get_method(g_jni.bridge_class, "rasterizeSvg", "(Ljava/lang/String;II)[B");
    g_jni.rasterize_text_method = get_method(g_jni.bridge_class, "rasterizeText", "(Ljava/lang/String;FIZFZ)Ldev/cclash/android/TextRasterResult;");
    g_jni.http_send_method = get_method(g_jni.bridge_class, "httpSend", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[BIIIZ)Ldev/cclash/android/HttpBridgeResult;");
    g_jni.http_download_method = get_method(g_jni.bridge_class, "httpDownload", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;II)Ldev/cclash/android/HttpBridgeResult;");
    g_jni.protect_secret_method = get_method(g_jni.bridge_class, "protectSecret", "(Ljava/lang/String;)Ljava/lang/String;");
    g_jni.unprotect_secret_method = get_method(g_jni.bridge_class, "unprotectSecret", "(Ljava/lang/String;)Ljava/lang/String;");
    g_jni.start_vpn_method = get_method(g_jni.bridge_class, "startVpn", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;ILjava/lang/String;ZILjava/lang/String;)Ljava/lang/String;");
    g_jni.stop_vpn_method = get_method(g_jni.bridge_class, "stopVpn", "()V");
    g_jni.reload_vpn_method = get_method(g_jni.bridge_class, "reloadVpn", "(Ljava/lang/String;)Ljava/lang/String;");
    g_jni.is_vpn_running_method = get_method(g_jni.bridge_class, "isVpnRunning", "()Z");
    g_jni.update_vpn_notification_method = get_method(g_jni.bridge_class, "updateVpnNotification", "(JJILjava/lang/String;)V");
    g_jni.open_per_app_picker_method = get_method(g_jni.bridge_class, "openPerAppPicker", "(ILjava/lang/String;)V");
    g_jni.open_text_prompt_method = get_method(g_jni.bridge_class, "openTextPrompt", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    g_jni.open_file_picker_method = get_method(g_jni.bridge_class, "openFilePicker", "()V");
    g_jni.export_file_saf_method = get_method(g_jni.bridge_class, "exportFileSaf", "(Ljava/lang/String;Ljava/lang/String;)V");
    g_jni.open_backup_zip_picker_method = get_method(g_jni.bridge_class, "openBackupZipPicker", "()V");
    g_jni.install_apk_method = get_method(g_jni.bridge_class, "installApk", "(Ljava/lang/String;)V");
    g_jni.schedule_background_jobs_method = get_method(g_jni.bridge_class, "scheduleBackgroundJobs", "(IIIZ)V");
    g_jni.notify_theme_changed_method = get_method(g_jni.bridge_class, "notifyThemeChanged", "(Z)V");
    g_jni.show_toast_method = get_method(g_jni.bridge_class, "showToast", "(Ljava/lang/String;)V");

    g_jni.decode_image_method = get_static_method(g_jni.platform_host_class, "decodeImageToBgra", "([BI)[B");
    cclash::engine::set_android_image_decoder(decode_image);
    g_jni.resolve_app_badge_method = get_static_method(
        g_jni.platform_host_class, "resolveAppBadge", "(Ljava/lang/String;I)Ldev/cclash/android/AppBadgeResult;");
    g_jni.host_get_clipboard_method = get_static_method(g_jni.platform_host_class, "getClipboardText", "()Ljava/lang/String;");
    g_jni.get_device_abi_method = get_static_method(g_jni.platform_host_class, "getDeviceAbi", "()Ljava/lang/String;");

    g_jni.app_badge_label_field = get_field(g_jni.app_badge_class, "label", "Ljava/lang/String;");
    g_jni.app_badge_bgra_field = get_field(g_jni.app_badge_class, "bgraBytes", "[B");
    g_jni.app_badge_width_field = get_field(g_jni.app_badge_class, "width", "I");
    g_jni.app_badge_height_field = get_field(g_jni.app_badge_class, "height", "I");

    g_jni.text_raster_width_field = get_field(g_jni.text_raster_class, "width", "I");
    g_jni.text_raster_height_field = get_field(g_jni.text_raster_class, "height", "I");
    g_jni.text_raster_line_height_field = get_field(g_jni.text_raster_class, "lineHeight", "F");
    g_jni.text_raster_line_count_field = get_field(g_jni.text_raster_class, "lineCount", "I");
    g_jni.text_raster_alpha_field = get_field(g_jni.text_raster_class, "alphaBytes", "[B");

    g_jni.http_result_ok_field = get_field(g_jni.http_result_class, "ok", "Z");
    g_jni.http_result_status_code_field = get_field(g_jni.http_result_class, "statusCode", "I");
    g_jni.http_result_body_field = get_field(g_jni.http_result_class, "bodyBytes", "[B");
    g_jni.http_result_headers_field = get_field(g_jni.http_result_class, "headersText", "Ljava/lang/String;");
    g_jni.http_result_etag_field = get_field(g_jni.http_result_class, "etag", "Ljava/lang/String;");
    g_jni.http_result_error_field = get_field(g_jni.http_result_class, "error", "Ljava/lang/String;");
    g_jni.http_result_bytes_written_field = get_field(g_jni.http_result_class, "bytesWritten", "J");
    g_jni.http_result_sha256_field = get_field(g_jni.http_result_class, "sha256Hex", "Ljava/lang/String;");

    install_platform_bridges(g_jni);
    g_controller = std::make_unique<cclash::android::AndroidAppController>();
    g_controller->initialize(
        from_jstring(env, data_dir), from_jstring(env, device_name),
        is_zh == JNI_TRUE, system_dark == JNI_TRUE, make_host_actions());
}

JNIEXPORT void JNICALL Java_dev_cclash_android_MainActivity_nativeUiReady(
    JNIEnv* env, jobject activity, jint accent, jboolean sort_by_delay, jboolean hide_timeout, jboolean battery_exempt) {
    if (!g_controller) return;
    if (g_jni.activity_ref) env->DeleteWeakGlobalRef(g_jni.activity_ref);
    g_jni.activity_ref = env->NewWeakGlobalRef(activity);
    LocalRef<jclass> activity_class(env, env->GetObjectClass(activity));
    g_jni.on_native_ui_action_method = env->GetMethodID(activity_class.get(), "onNativeUiAction", "(Ljava/lang/String;I)V");
    clear_jni_exception(env, "onNativeUiAction_mid");
    g_controller->set_mobile_preferences(
        accent, sort_by_delay == JNI_TRUE, hide_timeout == JNI_TRUE, battery_exempt == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_dev_cclash_android_MainActivity_nativeRefreshConnections(JNIEnv*, jobject) {
    if (g_controller) g_controller->refresh_connections();
}

JNIEXPORT void JNICALL Java_dev_cclash_android_MainActivity_nativeUpdateProgress(JNIEnv*, jobject, jint percent) {
    if (g_controller) g_controller->on_update_progress(percent);
}

JNIEXPORT void JNICALL Java_dev_cclash_android_MainActivity_nativeTouchAt(
    JNIEnv*, jobject, jint pointer_id, jint action, jfloat x_px, jfloat y_px, jlong event_ms) {
    if (g_controller) g_controller->on_touch(pointer_id, action, x_px, y_px, event_ms);
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeShutdown(JNIEnv* env, jobject) {
    std::lock_guard lock(g_jni_mutex);
    if (g_jni.activity_ref) {
        env->DeleteWeakGlobalRef(g_jni.activity_ref);
        g_jni.activity_ref = nullptr;
    }
    if (g_controller) {
        g_controller->shutdown();
        g_controller.reset();
    }
    cclash::engine::set_android_image_decoder(nullptr);
    cgui::set_svg_rasterizer({});
    if (g_jni.bridge_object) {
        env->DeleteGlobalRef(g_jni.bridge_object);
        g_jni.bridge_object = nullptr;
    }
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeSurfaceCreated(
    JNIEnv* env, jobject, jobject surface, jint width_px, jint height_px, jfloat density, jfloat safe_top_dp, jfloat safe_bottom_dp) {
    if (!g_controller || !surface) return;
    if (ANativeWindow* native_window = ANativeWindow_fromSurface(env, surface)) {
        g_controller->on_surface_created(native_window, width_px, height_px, density, safe_top_dp, safe_bottom_dp);
        ANativeWindow_release(native_window);
    }
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeSurfaceChanged(
    JNIEnv* env, jobject, jobject surface, jint width_px, jint height_px, jfloat density, jfloat safe_top_dp, jfloat safe_bottom_dp) {
    if (!g_controller || !surface) return;
    if (ANativeWindow* native_window = ANativeWindow_fromSurface(env, surface)) {
        g_controller->on_surface_changed(native_window, width_px, height_px, density, safe_top_dp, safe_bottom_dp);
        ANativeWindow_release(native_window);
    }
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeSurfaceDestroyed(JNIEnv*, jobject) {
    if (g_controller) g_controller->on_surface_destroyed();
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeInsetsChanged(
    JNIEnv*, jobject, jfloat safe_top_dp, jfloat safe_bottom_dp, jfloat ime_bottom_dp) {
    if (g_controller) g_controller->on_insets_changed(safe_top_dp, safe_bottom_dp, ime_bottom_dp);
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnVsync(JNIEnv*, jobject) {
    if (g_controller) g_controller->on_vsync();
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnTimer(JNIEnv*, jobject) {
    if (g_controller) g_controller->on_timer_fired();
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnTouch(
    JNIEnv*, jobject, jint pointer_id, jint action, jfloat x_px, jfloat y_px) {
    if (g_controller) {
        const auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now().time_since_epoch())
                                .count();
        g_controller->on_touch(pointer_id, action, x_px, y_px, now_ms);
    }
}

JNIEXPORT jboolean JNICALL Java_dev_cclash_android_NativeBridge_nativeOnBackPressed(JNIEnv*, jobject) {
    return (g_controller && g_controller->on_back_pressed()) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnSystemDarkChanged(JNIEnv*, jobject, jboolean is_dark) {
    if (g_controller) g_controller->on_system_dark_changed(is_dark == JNI_TRUE);
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnVpnStateChanged(
    JNIEnv* env, jobject, jboolean running, jstring controller_addr, jstring secret, jstring version) {
    if (g_controller) {
        g_controller->on_vpn_state_changed(
            running == JNI_TRUE, from_jstring(env, controller_addr),
            from_jstring(env, secret), from_jstring(env, version));
    }
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnVpnLog(
    JNIEnv* env, jobject, jstring level, jstring message) {
    if (g_controller) g_controller->on_vpn_log(from_jstring(env, level), from_jstring(env, message));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnTrafficTick(
    JNIEnv*, jobject, jlong upload_bps, jlong download_bps, jlong total_download, jlong total_upload, jint conn_count) {
    if (g_controller) {
        g_controller->on_traffic_tick(
            static_cast<std::uint64_t>(upload_bps), static_cast<std::uint64_t>(download_bps),
            static_cast<std::uint64_t>(total_download), static_cast<std::uint64_t>(total_upload),
            static_cast<std::uint32_t>(conn_count));
    }
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnPerAppResult(
    JNIEnv* env, jobject, jint mode, jstring packages_json) {
    if (g_controller) g_controller->on_per_app_result(mode, from_jstring(env, packages_json));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnTextPromptResult(
    JNIEnv* env, jobject, jstring prompt_id, jstring value) {
    if (g_controller) g_controller->on_text_prompt_result(from_jstring(env, prompt_id), from_jstring(env, value));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnLocalYamlImported(
    JNIEnv* env, jobject, jstring name, jstring yaml_content) {
    if (g_controller) g_controller->on_local_yaml_imported(from_jstring(env, name), from_jstring(env, yaml_content));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnBackupZipPicked(
    JNIEnv* env, jobject, jstring zip_path) {
    if (g_controller) g_controller->on_backup_zip_picked(from_jstring(env, zip_path));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeApplySyncZip(
    JNIEnv* env, jobject, jbyteArray zip_bytes) {
    if (!g_controller || !zip_bytes) return;
    const jsize len = env->GetArrayLength(zip_bytes);
    if (len <= 0) return;
    std::vector<std::uint8_t> data(static_cast<std::size_t>(len));
    env->GetByteArrayRegion(zip_bytes, 0, len, reinterpret_cast<jbyte*>(data.data()));
    if (env->ExceptionCheck()) {
        clear_jni_exception(env, "nativeApplySyncZip");
        return;
    }
    g_controller->on_lan_qr_zip_received(std::move(data));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnBackgroundTick(JNIEnv*, jobject, jint task_mask) {
    if (g_controller) g_controller->on_background_tick(static_cast<std::int32_t>(task_mask));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeOnDeepLink(JNIEnv* env, jobject, jstring url) {
    if (g_controller) g_controller->on_deep_link(from_jstring(env, url));
}

JNIEXPORT void JNICALL Java_dev_cclash_android_NativeBridge_nativeSelectTab(JNIEnv*, jobject, jint tab_index) {
    if (g_controller) g_controller->select_tab(tab_index);
}

JNIEXPORT jstring JNICALL Java_dev_cclash_android_NativeBridge_nativeRendererBackend(JNIEnv* env, jobject) {
    const std::string name = g_controller ? g_controller->renderer_backend_name() : "None";
    return env->NewStringUTF(name.c_str());
}

} // extern "C"
