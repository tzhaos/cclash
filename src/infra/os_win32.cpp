#include "cclash/infra/os.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#include <bcrypt.h>
#include <iphlpapi.h>
#include <sddl.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <wininet.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <format>
#include <mutex>
#include <thread>
#include <utility>

#include <ankerl/unordered_dense.h>

#include "cbase/app_identity.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::infra {

namespace {

constexpr size_t kMaxIpcBodyBytes = 8 * 1024 * 1024;
constexpr std::string_view kServiceParameters = R"(SYSTEM\CurrentControlSet\Services\cclashTunService\Parameters)";

const cbase::AppIdentity& cclash_app_identity() {
    static const cbase::AppIdentity kId{
        "cclash",
        "cclash",
        "ArtCraft",
        "0.2.5",
        "cclash.exe",
        "cclash-setup.exe",
        "cclash — Native C++23 Proxy Client",
        "portable.txt",
        cbase::AppIdentity::make_magic("CCSETUP2"),
    };
    return kId;
}

std::expected<std::string, std::string> generate_service_token() {
    std::array<std::uint8_t, 32> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        return std::unexpected("Failed to generate service token");
    }
    return cbase::sha256_hex(bytes);
}

std::optional<std::string> read_service_token(const std::filesystem::path& token_path) {
    auto raw = read_text_file(token_path);
    if (!raw) return std::nullopt;
    std::string t = domain::trim_copy(*raw);
    return t.empty() ? std::nullopt : std::optional<std::string>(std::move(t));
}

bool send_all_sock(SOCKET s, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const int n = send(s, data + sent, static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

bool write_ipc_json_response(SOCKET s, uint16_t status, const json::Value& payload) {
    const std::string body = payload.dump();
    const char* reason = "Internal Server Error";
    if (status == 200) reason = "OK";
    else if (status == 400) reason = "Bad Request";
    else if (status == 401) reason = "Unauthorized";
    else if (status == 404) reason = "Not Found";
    else if (status == 409) reason = "Conflict";

    const std::string resp = std::format(
        "HTTP/1.1 {} {}\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
        status, reason, body.size(), body);
    return send_all_sock(s, resp.data(), resp.size());
}

struct ParsedHttpReq {
    std::string method;
    std::string path;
    std::optional<std::string> auth;
    std::string body;
};

std::optional<ParsedHttpReq> read_ipc_http_request(SOCKET s) {
    DWORD timeout = 5000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

    std::string raw;
    std::array<char, 4096> buf{};
    size_t header_end = std::string::npos;
    while (header_end == std::string::npos && raw.size() < 64 * 1024) {
        const int n = recv(s, buf.data(), static_cast<int>(buf.size()), 0);
        if (n <= 0) break;
        raw.append(buf.data(), static_cast<size_t>(n));
        header_end = raw.find("\r\n\r\n");
    }
    if (header_end == std::string::npos) return std::nullopt;

    const std::string_view head_sv(raw.data(), header_end);
    const auto first_eol = head_sv.find("\r\n");
    const std::string_view req_line =
        (first_eol == std::string_view::npos) ? head_sv : head_sv.substr(0, first_eol);

    const auto sp1 = req_line.find(' ');
    if (sp1 == std::string_view::npos) return std::nullopt;
    const auto sp2 = req_line.find(' ', sp1 + 1);
    if (sp2 == std::string_view::npos) return std::nullopt;

    ParsedHttpReq out;
    out.method = std::string(req_line.substr(0, sp1));
    out.path = std::string(req_line.substr(sp1 + 1, sp2 - sp1 - 1));

    size_t content_len = 0;
    if (first_eol != std::string_view::npos) {
        size_t pos = first_eol + 2;
        while (pos < head_sv.size()) {
            const size_t eol = head_sv.find("\r\n", pos);
            const std::string_view line =
                (eol == std::string_view::npos) ? head_sv.substr(pos) : head_sv.substr(pos, eol - pos);
            if (const auto colon = line.find(':'); colon != std::string_view::npos) {
                const std::string_view k = domain::trim_sv(line.substr(0, colon));
                const std::string_view v = domain::trim_sv(line.substr(colon + 1));
                if (domain::iequals(k, "content-length")) {
                    try {
                        content_len = std::stoull(std::string(v));
                    } catch (...) {
                        content_len = 0;
                    }
                } else if (domain::iequals(k, "authorization")) {
                    out.auth = std::string(v);
                }
            }
            if (eol == std::string_view::npos) break;
            pos = eol + 2;
        }
    }

    if (content_len > kMaxIpcBodyBytes) return std::nullopt;
    out.body = raw.substr(header_end + 4);
    while (out.body.size() < content_len) {
        const int n = recv(s, buf.data(),
                           static_cast<int>(std::min<size_t>(buf.size(), content_len - out.body.size())), 0);
        if (n <= 0) break;
        out.body.append(buf.data(), static_cast<size_t>(n));
    }
    if (out.body.size() < content_len) return std::nullopt;
    out.body.resize(content_len);
    return out;
}

struct CloseProcess {
    void operator()(HANDLE process) const noexcept { CloseHandle(process); }
};
using ProcessHandle = std::unique_ptr<void, CloseProcess>;

void handle_ipc_connection(
    SOCKET client,
    const std::string& expected_token,
    const ServiceCoreCallbacks& callbacks,
    std::optional<domain::KernelRunningInfo>& running_info, ProcessHandle& owner) {
    auto req = read_ipc_http_request(client);
    if (!req) {
        write_ipc_json_response(client, 400, json::Value::object({
            {"ok", false}, {"data", nullptr}, {"error", "Malformed HTTP request"},
        }));
        return;
    }

    const std::string expected_header = std::format("Bearer {}", expected_token);
    if (!req->auth || *req->auth != expected_header) {
        write_ipc_json_response(client, 401, json::Value::object({
            {"ok", false}, {"data", nullptr}, {"error", "Unauthorized"},
        }));
        return;
    }

    if (req->method == "GET" && req->path == "/health") {
        const bool alive = callbacks.is_core_running ? callbacks.is_core_running() : false;
        if (!alive) {
            running_info.reset();
            owner.reset();
        }
        write_ipc_json_response(client, 200, json::Value::object({
            {"ok", true},
            {"data", json::Value::object({
                {"running", alive},
                {"info", running_info ? json::to_json(*running_info) : json::Value(nullptr)},
            })},
            {"error", nullptr},
        }));
    } else if (req->method == "POST" && req->path == "/start") {
        auto parsed = json::parse(req->body);
        if (!parsed || !parsed->is_object()) {
            write_ipc_json_response(client, 400, json::Value::object({
                {"ok", false}, {"data", nullptr}, {"error", "Invalid start payload"},
            }));
            return;
        }
        if (!callbacks.start_core) {
            write_ipc_json_response(client, 500, json::Value::object({
                {"ok", false}, {"data", nullptr}, {"error", "Service core launcher not configured"},
            }));
            return;
        }
        if (callbacks.is_core_running && callbacks.is_core_running()) {
            write_ipc_json_response(client, 409, json::Value::object({
                {"ok", false}, {"error", "The service already has a running core"},
            }));
            return;
        }
        const auto pid = static_cast<DWORD>(parsed->at_or_null("owner_pid").as_u64());
        ProcessHandle requested_owner(OpenProcess(SYNCHRONIZE, FALSE, pid));
        if (!requested_owner || WaitForSingleObject(requested_owner.get(), 0) != WAIT_TIMEOUT) {
            write_ipc_json_response(client, 400, json::Value::object({
                {"ok", false}, {"error", "The desktop session has ended"},
            }));
            return;
        }
        const std::filesystem::path core_exe(utf8_to_wide(parsed->at_or_null("core_exe").as_string()));
        const std::filesystem::path data_dir(utf8_to_wide(parsed->at_or_null("data_dir").as_string()));
        const std::string profile_yaml = parsed->at_or_null("profile_yaml").as_string();
        const domain::AppSettings settings = json::app_settings_from_json(parsed->at_or_null("settings"));
        std::vector<domain::SubscriptionSource> extra_sources;
        if (const auto* es = parsed->find("extra_sources"); es && es->is_array()) {
            extra_sources.reserve(es->size());
            for (const auto& item : *es->try_array()) {
                extra_sources.push_back(json::subscription_source_from_json(item));
            }
        }
        const bool primary_health_unusable = parsed->at_or_null("primary_health_unusable").as_bool(false);

        auto res = callbacks.start_core(
            core_exe, data_dir, profile_yaml, settings, extra_sources, primary_health_unusable);
        if (res) {
            owner = std::move(requested_owner);
            running_info = *res;
            if (WaitForSingleObject(owner.get(), 0) != WAIT_TIMEOUT ||
                !write_ipc_json_response(client, 200, json::Value::object({
                    {"ok", true}, {"data", json::to_json(*res)}, {"error", nullptr},
                }))) {
                callbacks.stop_core();
                running_info.reset();
                owner.reset();
            }
        } else {
            if (!callbacks.is_core_running || !callbacks.is_core_running()) running_info.reset();
            write_ipc_json_response(client, 500, json::Value::object({
                {"ok", false}, {"data", nullptr}, {"error", res.error()},
            }));
        }
    } else if (req->method == "POST" && req->path == "/stop") {
        const auto parsed = json::parse(req->body);
        if (!parsed || !parsed->at_or_null("expected_pid").is_int()) {
            write_ipc_json_response(client, 400, json::Value::object({
                {"ok", false}, {"error", "Invalid stop payload"},
            }));
            return;
        }
        const auto expected = parsed->at_or_null("expected_pid").as_u64();
        if (expected && running_info && running_info->pid != expected) {
            write_ipc_json_response(client, 409, json::Value::object({
                {"ok", false}, {"error", "The service is running a different core"},
            }));
            return;
        }
        if (callbacks.stop_core) callbacks.stop_core();
        running_info.reset();
        owner.reset();
        write_ipc_json_response(client, 200, json::Value::object({
            {"ok", true}, {"data", nullptr}, {"error", nullptr},
        }));
    } else {
        write_ipc_json_response(client, 404, json::Value::object({
            {"ok", false}, {"data", nullptr}, {"error", "Not found"},
        }));
    }
}

// Win32 SCM globals for StartServiceCtrlDispatcherW
std::mutex g_scm_mtx;
SERVICE_STATUS_HANDLE g_svc_status_handle = nullptr;
void (*g_svc_worker)(std::shared_ptr<std::atomic<bool>>) = nullptr;
std::shared_ptr<std::atomic<bool>> g_svc_stop_flag;

SERVICE_STATUS make_service_status(DWORD state, DWORD controls) noexcept {
    SERVICE_STATUS st{};
    st.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    st.dwCurrentState = state;
    st.dwControlsAccepted = controls;
    return st;
}

void WINAPI service_ctrl_handler(DWORD control) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        std::shared_ptr<std::atomic<bool>> flag;
        SERVICE_STATUS_HANDLE h = nullptr;
        {
            std::lock_guard<std::mutex> lock(g_scm_mtx);
            flag = g_svc_stop_flag;
            h = g_svc_status_handle;
        }
        if (flag) flag->store(true, std::memory_order_release);
        if (h) {
            auto st = make_service_status(SERVICE_STOP_PENDING, 0);
            SetServiceStatus(h, &st);
        }
    }
}

void WINAPI service_main(DWORD /*argc*/, LPWSTR* /*argv*/) {
    const std::wstring name = utf8_to_wide(kTunServiceName);
    SERVICE_STATUS_HANDLE h = RegisterServiceCtrlHandlerW(name.c_str(), service_ctrl_handler);
    if (!h) return;

    auto stop_flag = std::make_shared<std::atomic<bool>>(false);
    void (*worker)(std::shared_ptr<std::atomic<bool>>) = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_scm_mtx);
        g_svc_status_handle = h;
        g_svc_stop_flag = stop_flag;
        worker = g_svc_worker;
    }

    auto running = make_service_status(SERVICE_RUNNING, SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN);
    SetServiceStatus(h, &running);

    if (worker) {
        worker(stop_flag);
    }

    auto stopped = make_service_status(SERVICE_STOPPED, 0);
    SetServiceStatus(h, &stopped);
    {
        std::lock_guard<std::mutex> lock(g_scm_mtx);
        g_svc_status_handle = nullptr;
        g_svc_stop_flag.reset();
    }
}

} // namespace

// ============================================================================
// Executable paths & atomic file I/O (delegated to cbase)
// ============================================================================

std::filesystem::path current_executable_path() {
    return cbase::current_executable_path();
}

bool is_portable_mode() {
    return cbase::is_portable_mode();
}

std::filesystem::path default_data_dir() {
    return cbase::resolve_app_data_dir(cclash_app_identity());
}

std::expected<void, std::string> write_atomic_bytes(
    const std::filesystem::path& path,
    std::span<const uint8_t> bytes) {
    return cbase::write_binary_file_atomic(path, bytes);
}

std::expected<void, std::string> write_atomic_string(
    const std::filesystem::path& path,
    std::string_view text) {
    return cbase::write_text_file_atomic(path, text);
}

std::expected<std::vector<uint8_t>, std::string> read_binary_file(const std::filesystem::path& path) {
    return cbase::read_binary_file(path);
}

std::expected<std::string, std::string> read_text_file(const std::filesystem::path& path) {
    return cbase::read_text_file(path);
}

void RuntimeLock::Release::operator()(void* mutex) const noexcept {
    ReleaseMutex(mutex);
    CloseHandle(mutex);
}

std::expected<RuntimeLock, std::string> RuntimeLock::acquire(const std::atomic<bool>* cancelled) {
    // Elevated and ordinary desktop commands share this mutex. Service IPC
    // dispatch is serialized independently and never takes the desktop lock.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;GA;;;SY)(A;;0x00100001;;;AU)", SDDL_REVISION_1, &descriptor, nullptr)) {
        return std::unexpected(std::format("Create runtime mutex permissions failed (Win32 error {})", GetLastError()));
    }
    SECURITY_ATTRIBUTES sa{sizeof(sa), descriptor, FALSE};
    HANDLE mutex = CreateMutexExW(&sa, L"Global\\cclash_runtime", 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
    const auto error = GetLastError();
    LocalFree(descriptor);
    if (!mutex) return std::unexpected(std::format("Open runtime mutex failed (Win32 error {})", error));
    // An owner notification is sent before a CLI write. Keep observing it
    // through a slow reload or process death, but allow the desktop to close.
    DWORD result;
    do {
        result = WaitForSingleObject(mutex, cancelled ? 250 : 15000);
    } while (result == WAIT_TIMEOUT && cancelled && !cancelled->load());
    if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED) return RuntimeLock(mutex);
    CloseHandle(mutex);
    return std::unexpected("Could not acquire cclash runtime lock");
}

// ============================================================================
// WinINet System Proxy Fuse
// ============================================================================

std::expected<SystemProxySnapshot, std::string> get_live_system_proxy() {
    struct Query {
        INTERNET_PER_CONN_OPTIONW opts[4]{};
        ~Query() {
            for (size_t i = 1; i < 4; ++i) GlobalFree(opts[i].Value.pszValue);
        }
    } query;
    auto& opts = query.opts;
    opts[0].dwOption = INTERNET_PER_CONN_FLAGS_UI;
    opts[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    opts[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    opts[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;

    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.dwOptionCount = 4;
    list.pOptions = opts;
    DWORD size = sizeof(list);
    if (!InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &size)) {
        return std::unexpected(std::format("Read WinINet proxy settings failed (Win32 error {})", GetLastError()));
    }

    SystemProxySnapshot snap;
    snap.raw_flags = opts[0].Value.dwValue;
    snap.enabled = (snap.raw_flags & PROXY_TYPE_PROXY) != 0;
    if (opts[1].Value.pszValue) snap.server = wide_to_utf8(opts[1].Value.pszValue);
    if (opts[2].Value.pszValue) snap.bypass = wide_to_utf8(opts[2].Value.pszValue);
    if (opts[3].Value.pszValue) snap.auto_config_url = wide_to_utf8(opts[3].Value.pszValue);
    return snap;
}

namespace {

uint16_t loopback_proxy_port(std::string_view server) {
    uint16_t port = 0;
    // Mixed protocol mappings belong to someone else if even one endpoint differs.
    while (!server.empty()) {
        const auto end = server.find(';');
        auto entry = domain::trim_sv(server.substr(0, end));
        if (!entry.empty()) {
            if (const auto eq = entry.find('='); eq != std::string_view::npos) {
                entry = domain::trim_sv(entry.substr(eq + 1));
            }
            if (domain::istarts_with(entry, "http://")) entry.remove_prefix(7);
            if (entry.ends_with('/')) entry.remove_suffix(1);
            const auto colon = entry.rfind(':');
            if (colon == std::string_view::npos) return 0;
            const auto host = entry.substr(0, colon);
            if (host != "127.0.0.1" && !domain::iequals(host, "localhost")) return 0;
            entry.remove_prefix(colon + 1);
            uint16_t value = 0;
            const auto [ptr, ec] = std::from_chars(entry.data(), entry.data() + entry.size(), value);
            if (ec != std::errc{} || ptr != entry.data() + entry.size() || !value || (port && port != value)) {
                return 0;
            }
            port = value;
        }
        if (end == std::string_view::npos) break;
        server.remove_prefix(end + 1);
    }
    return port;
}

std::expected<void, std::string> write_system_proxy(const SystemProxySnapshot& snap) {
    auto server = utf8_to_wide(snap.server);
    auto bypass = utf8_to_wide(snap.bypass);
    auto pac = utf8_to_wide(snap.auto_config_url);
    INTERNET_PER_CONN_OPTIONW opts[4]{};
    opts[0].dwOption = INTERNET_PER_CONN_FLAGS;
    opts[0].Value.dwValue = snap.raw_flags;
    opts[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    opts[1].Value.pszValue = server.data();
    opts[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    opts[2].Value.pszValue = bypass.data();
    opts[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
    opts[3].Value.pszValue = pac.data();

    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.dwOptionCount = 4;
    list.pOptions = opts;
    if (!InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list))) {
        return std::unexpected(std::format("Write WinINet proxy settings failed (Win32 error {})", GetLastError()));
    }
    InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
    InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
    return {};
}

// There is one WinINet proxy, hence one original configuration. Record both
// endpoints before a move. The live WinINet value tells us which side of the
// write a crash interrupted without requiring another metadata commit.
struct ProxyLease {
    uint16_t previous = 0;
    uint16_t target = 0;
    SystemProxySnapshot original;

    bool contains(uint16_t port) const {
        return port && (port == target || port == previous);
    }
};

std::filesystem::path proxy_snapshot_path() {
    return default_data_dir() / "wininet.dpapi";
}

std::expected<void, std::string> save_proxy_snapshot(const ProxyLease& lease) {
    const auto& snap = lease.original;
    const auto json_text = json::Value::object({
        {"previous", lease.previous}, {"target", lease.target}, {"flags", snap.raw_flags},
        {"server", snap.server}, {"bypass", snap.bypass}, {"pac", snap.auto_config_url}
    }).dump();
    auto encrypted = cbase::dpapi_protect_to_base64(json_text);
    if (!encrypted) return std::unexpected(encrypted.error());
    return cbase::write_text_file_atomic(proxy_snapshot_path(), *encrypted);
}

void discard_proxy_snapshot() {
    std::error_code ec;
    std::filesystem::remove(proxy_snapshot_path(), ec);
}

bool uses_automatic_proxy(const SystemProxySnapshot& snap) {
    return (snap.raw_flags & (PROXY_TYPE_AUTO_PROXY_URL | PROXY_TYPE_AUTO_DETECT)) != 0;
}

void remove_manual_proxy(SystemProxySnapshot& snap) {
    snap.enabled = false;
    snap.server.clear();
    snap.bypass.clear();
    snap.raw_flags &= ~static_cast<uint32_t>(PROXY_TYPE_PROXY);
    if (!snap.raw_flags) snap.raw_flags = PROXY_TYPE_DIRECT;
}

std::expected<std::optional<ProxyLease>, std::string> read_proxy_snapshot() {
    const auto path = proxy_snapshot_path();
    std::error_code ec;
    const bool saved = std::filesystem::exists(path, ec);
    if (ec) return std::unexpected(std::format("Read proxy snapshot: {}", ec.message()));
    if (!saved) return std::nullopt;
    auto encrypted = cbase::read_text_file(path);
    if (!encrypted) return std::unexpected(encrypted.error());
    auto text = cbase::dpapi_unprotect_from_base64(*encrypted);
    if (!text) return std::unexpected(text.error());
    const auto doc = json::parse(*text);
    if (!doc || !doc->at_or_null("flags").is_int()) return std::unexpected("Invalid WinINet proxy snapshot");
    const auto previous = doc->at_or_null("previous").as_u64();
    const auto target = doc->at_or_null("target").as_u64();
    if (previous > 65535 || !target || target > 65535) return std::unexpected("Invalid WinINet proxy port");
    ProxyLease lease;
    lease.previous = static_cast<uint16_t>(previous);
    lease.target = static_cast<uint16_t>(target);
    auto& snap = lease.original;
    snap.raw_flags = static_cast<uint32_t>(doc->at_or_null("flags").as_u64());
    snap.enabled = (snap.raw_flags & PROXY_TYPE_PROXY) != 0;
    snap.server = doc->at_or_null("server").as_string();
    snap.bypass = doc->at_or_null("bypass").as_string();
    snap.auto_config_url = doc->at_or_null("pac").as_string();
    return lease;
}

std::expected<bool, std::string> restore_proxy(uint16_t port_hint, bool stale_only) {
    auto guard = RuntimeLock::acquire();
    if (!guard) return std::unexpected(guard.error());
    auto live = get_live_system_proxy();
    if (!live) return std::unexpected(live.error());
    auto saved = read_proxy_snapshot();
    if (!saved) return std::unexpected(saved.error());
    const auto& lease = *saved;
    const auto port = live->enabled ? loopback_proxy_port(live->server) : uint16_t{0};
    const bool ours = lease && lease->contains(port);
    if (!ours && lease) {
        // The user selected another proxy, or the first write never happened.
        discard_proxy_snapshot();
        return false;
    }
    if (stale_only) {
        if (!port || (!ours && port != port_hint)) return false;
        if (wait_for_local_port(port, std::chrono::milliseconds(250))) return false;
    } else if (!ours || port != port_hint) {
        return false;
    }
    // Preserve PAC/auto-detect configured externally after cclash took control.
    if (ours && !uses_automatic_proxy(*live)) *live = lease->original;
    else remove_manual_proxy(*live);
    if (auto result = write_system_proxy(*live); !result) return std::unexpected(result.error());
    discard_proxy_snapshot();
    return true;
}

} // namespace

bool is_loopback_proxy_server(std::string_view server, uint16_t port) {
    return port && loopback_proxy_port(server) == port;
}

std::expected<bool, std::string> clear_stale_loopback_proxy(uint16_t port) {
    return restore_proxy(port, true);
}

bool wait_for_local_port(uint16_t port, std::chrono::milliseconds timeout) {
    if (port == 0) return false;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    struct WinsockGuard {
        ~WinsockGuard() { WSACleanup(); }
    } guard;

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s != INVALID_SOCKET) {
            u_long nonblock = 1;
            if (ioctlsocket(s, FIONBIO, &nonblock) == SOCKET_ERROR) {
                closesocket(s);
                return false;
            }

            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = htons(port);

            const int rc = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
            bool ok = false;
            if (rc == 0) {
                ok = true;
            } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
                WSAPOLLFD pfd{};
                pfd.fd = s;
                pfd.events = POLLWRNORM;
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(
                    deadline - std::chrono::steady_clock::now());
                const int pr = WSAPoll(&pfd, 1, static_cast<int>(std::clamp<int64_t>(remaining.count(), 1, 80)));
                if (pr > 0 && (pfd.revents & POLLWRNORM) && !(pfd.revents & (POLLERR | POLLHUP))) {
                    int so_err = 0;
                    int so_len = sizeof(so_err);
                    if (getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &so_len) == 0 &&
                        so_err == 0) {
                        ok = true;
                    }
                }
            }
            closesocket(s);
            if (ok) return true;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return false;
        std::this_thread::sleep_until(std::min(deadline, now + std::chrono::milliseconds(25)));
    }
}

std::expected<bool, std::string> has_proxy_clients(
    uint32_t pid, std::span<const uint16_t> listener_ports) {
    // Match accepted sockets, including idle keep-alives and clients still
    // negotiating CONNECT. Mihomo's /connections only lists routed streams.
    std::vector<unsigned char> buffer(16 * 1024);
    const auto active = [&]<class Table>(ULONG family) -> std::expected<bool, std::string> {
        DWORD bytes = static_cast<DWORD>(buffer.size());
        const auto read_table = [&] {
            return GetExtendedTcpTable(buffer.data(), &bytes, FALSE, family, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
        };
        auto status = read_table();
        if (status == ERROR_INSUFFICIENT_BUFFER) {
            buffer.resize(bytes);
            status = read_table();
        }
        if (status != NO_ERROR) {
            return std::unexpected(std::format("Read active TCP clients failed (Win32 error {})", status));
        }
        const auto* table = reinterpret_cast<const Table*>(buffer.data());
        for (DWORD i = 0; i < table->dwNumEntries; ++i) {
            const auto& row = table->table[i];
            if (row.dwOwningPid != pid || row.dwState == MIB_TCP_STATE_CLOSED ||
                row.dwState == MIB_TCP_STATE_TIME_WAIT || row.dwState == MIB_TCP_STATE_DELETE_TCB) continue;
            if (std::ranges::contains(listener_ports, ntohs(static_cast<uint16_t>(row.dwLocalPort)))) return true;
        }
        return false;
    };
    auto ipv4 = active.operator()<MIB_TCPTABLE_OWNER_PID>(AF_INET);
    if (!ipv4 || *ipv4) return ipv4;
    return active.operator()<MIB_TCP6TABLE_OWNER_PID>(AF_INET6);
}

bool is_process_elevated() {
    return cbase::is_process_elevated();
}

SystemProxyController::~SystemProxyController() {
    if (is_active()) (void)disable_and_restore_for_port(active_port_);
}

uint16_t SystemProxyController::owned_port() {
    const auto saved = read_proxy_snapshot();
    if (!saved || !*saved) return 0;
    const auto live = get_live_system_proxy();
    if (!live || !live->enabled) return 0;
    const auto port = loopback_proxy_port(live->server);
    return (**saved).contains(port) ? port : 0;
}

std::expected<void, std::string> SystemProxyController::enable(uint16_t port, std::string_view bypass) {
    return apply(0, port, bypass);
}

std::expected<void, std::string> SystemProxyController::reassert(
    uint16_t previous_port, uint16_t port, std::string_view bypass) {
    return apply(previous_port, port, bypass);
}

std::expected<void, std::string> SystemProxyController::apply(
    uint16_t previous_port, uint16_t port, std::string_view bypass) {
    if (!port) return std::unexpected("Invalid mixed proxy port: 0");
    auto guard = RuntimeLock::acquire();
    if (!guard) return std::unexpected(guard.error());
    auto live = get_live_system_proxy();
    if (!live) return std::unexpected(live.error());
    auto saved = read_proxy_snapshot();
    if (!saved) return std::unexpected(saved.error());
    const auto& lease = *saved;
    const auto current = live->enabled ? loopback_proxy_port(live->server) : uint16_t{0};
    const bool ours = lease && lease->contains(current);
    if (previous_port && (!lease || !lease->contains(previous_port) || (ours && previous_port != current))) {
        return std::unexpected("System proxy control was released");
    }
    if (lease && ((live->enabled && !ours) || uses_automatic_proxy(*live))) {
        if (!ours) {
            discard_proxy_snapshot();
            disarm();
        }
        return std::unexpected("Another proxy is active. Its settings were left unchanged.");
    }

    if (!ours || current != port) {
        ProxyLease next{ours ? current : uint16_t{0}, port, lease ? lease->original : *live};
        if (is_loopback_proxy_server(next.original.server, port)) remove_manual_proxy(next.original);
        if (auto written = save_proxy_snapshot(next); !written) return written;
    }

    const SystemProxySnapshot target{
        true, std::format("127.0.0.1:{}", port), std::string(bypass), {}, PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY};
    if (auto written = write_system_proxy(target); !written) {
        if (!lease) discard_proxy_snapshot();
        return written;
    }
    active_port_ = port;
    return {};
}

std::expected<void, std::string> SystemProxyController::disable_and_restore_for_port(uint16_t port_hint) {
    const auto result = restore_proxy(port_hint, false);
    if (!result) return std::unexpected(result.error());
    disarm();
    return {};
}

// ============================================================================
// cclashTunService SCM & Authenticated Loopback HTTP IPC
// ============================================================================

std::filesystem::path service_token_path() {
    // Keep the credential in the installing user's profile even for portable installations.
    auto identity = cclash_app_identity();
    identity.portable_marker.clear();
    return cbase::resolve_app_data_dir(identity) / L"service.token";
}

std::expected<void, std::string> run_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> stop_flag,
    ServiceCoreCallbacks callbacks) {
    const auto owner = cbase::registry_read_string(cbase::RegistryHive::LocalMachine, kServiceParameters, "Owner");
    if (!owner) return std::unexpected("Missing service registration");
    const auto config = json::parse(*owner);
    if (!config) return std::unexpected(config.error());
    const auto token = cbase::path_from_utf8(config->at_or_null("token").as_string());
    const auto home = cbase::path_from_utf8(config->at_or_null("data").as_string());
    const auto core = current_executable_path().parent_path() / L"resources" / L"core" / L"mihomo.exe";
    if (!home.is_absolute() || !token.is_absolute()) return std::unexpected("Invalid service registration");
    auto start = std::move(callbacks.start_core);
    callbacks.start_core = [core, home, start = std::move(start)](
        const auto& exe, const auto& dir, auto&&... args) -> std::expected<domain::KernelRunningInfo, std::string> {
        if (exe != core || dir != home) {
            return std::unexpected("The TUN service requires the installed core and its registered data directory");
        }
        return start(core, home, std::forward<decltype(args)>(args)...);
    };
    return run_service_ipc_server_on(kServiceIpcAddr, token, std::move(stop_flag), std::move(callbacks));
}

std::expected<void, std::string> run_service_ipc_server_on(
    std::string_view bind_addr,
    const std::filesystem::path& token_path,
    std::shared_ptr<std::atomic<bool>> stop_flag,
    ServiceCoreCallbacks callbacks) {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return std::unexpected("Initialize Winsock failed");
    struct WinsockGuard {
        ~WinsockGuard() { WSACleanup(); }
    } guard;
    const auto token = generate_service_token();
    if (!token) return std::unexpected(token.error());

    const auto colon = bind_addr.rfind(':');
    if (colon == std::string_view::npos || bind_addr.substr(0, colon) != "127.0.0.1") {
        return std::unexpected("Invalid service IPC bind address");
    }
    uint16_t port = 0;
    const auto number = bind_addr.substr(colon + 1);
    const auto end = number.data() + number.size();
    const auto parsed = std::from_chars(number.data(), end, port);
    if (!port || parsed.ec != std::errc{} || parsed.ptr != end) {
        return std::unexpected("Invalid service IPC port");
    }

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_sock == INVALID_SOCKET) {
        return std::unexpected("Create service IPC socket failed");
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    const int exclusive = 1;
    if (setsockopt(listen_sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) != 0 ||
        bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
        listen(listen_sock, SOMAXCONN) != 0) {
        const int err = WSAGetLastError();
        closesocket(listen_sock);
        return std::unexpected(std::format("Bind/listen service IPC failed (WSA {})", err));
    }
    if (auto wr = write_atomic_string(token_path, *token); !wr) {
        closesocket(listen_sock);
        return std::unexpected(std::format("Write service token: {}", wr.error()));
    }

    std::optional<domain::KernelRunningInfo> running_info;
    ProcessHandle owner;

    for (;;) {
        WSAPOLLFD pfd{};
        pfd.fd = listen_sock;
        pfd.events = POLLRDNORM;
        const int pr = WSAPoll(&pfd, 1, 60);
        if (pr == SOCKET_ERROR || (stop_flag && stop_flag->load(std::memory_order_acquire))) break;
        // Reap a departed owner before answering a new desktop's first
        // health or start request, even if it arrived during WSAPoll.
        if (owner && WaitForSingleObject(owner.get(), 0) == WAIT_OBJECT_0) {
            if (callbacks.stop_core) callbacks.stop_core();
            running_info.reset();
            owner.reset();
        }
        if (pr > 0 && (pfd.revents & POLLRDNORM)) {
            SOCKET client = accept(listen_sock, nullptr, nullptr);
            if (client != INVALID_SOCKET) {
                handle_ipc_connection(client, *token, callbacks, running_info, owner);
                closesocket(client);
            }
        }
    }

    if (callbacks.stop_core) callbacks.stop_core();
    std::error_code ec;
    std::filesystem::remove(token_path, ec);
    closesocket(listen_sock);
    return {};
}

std::optional<ServiceHealth> client_probe_service() {
    return client_probe_service_on(kServiceIpcAddr, service_token_path());
}

std::optional<ServiceHealth> client_probe_service_on(
    std::string_view addr,
    const std::filesystem::path& token_path) {
    auto token = read_service_token(token_path);
    if (!token) return std::nullopt;

    HttpRequest req;
    req.method = "GET";
    req.url = std::format("http://{}/health", addr);
    req.proxy_kind = HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = 500;
    req.headers.emplace_back("Authorization", std::format("Bearer {}", *token));

    auto resp = http_request(req);
    if (!resp || resp->status_code != 200) return std::nullopt;
    auto parsed = json::parse(resp->body);
    if (!parsed || !parsed->at_or_null("ok").as_bool(false)) return std::nullopt;
    const auto& data = parsed->at_or_null("data");
    if (!data.is_object()) return std::nullopt;
    ServiceHealth h;
    h.running = data.at_or_null("running").as_bool(false);
    h.info = json::kernel_running_info_from_json(data.at_or_null("info"));
    return h;
}

std::expected<domain::KernelRunningInfo, std::string> client_service_start_core(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const domain::SubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    return client_service_start_core_on(
        kServiceIpcAddr,
        service_token_path(),
        core_exe,
        data_dir,
        profile_yaml,
        settings,
        extra_sources,
        primary_health_unusable);
}

std::expected<domain::KernelRunningInfo, std::string> client_service_start_core_on(
    std::string_view addr,
    const std::filesystem::path& token_path,
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const domain::SubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    auto token = read_service_token(token_path);
    if (!token) return std::unexpected("TUN service token not found");

    json::Value extra_arr = json::Value::array();
    for (const auto& src : extra_sources) {
        extra_arr.push_back(json::to_json(src));
    }

    domain::AppSettings core_settings;
    static_cast<domain::KernelSettings&>(core_settings) = settings;
    const json::Value body = json::Value::object({
        {"owner_pid", GetCurrentProcessId()},
        {"core_exe", wide_to_utf8(core_exe.wstring())},
        {"data_dir", wide_to_utf8(data_dir.wstring())},
        {"profile_yaml", std::string(profile_yaml)},
        {"settings", json::to_json(core_settings)},
        {"extra_sources", std::move(extra_arr)},
        {"primary_health_unusable", primary_health_unusable},
    });

    HttpRequest req;
    req.method = "POST";
    req.url = std::format("http://{}/start", addr);
    req.proxy_kind = HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = 15000;
    req.body = body.dump();
    req.headers.emplace_back("Authorization", std::format("Bearer {}", *token));
    req.headers.emplace_back("Content-Type", "application/json");

    auto resp = http_request(req);
    if (!resp) return std::unexpected(std::format("Service IPC /start failed: {}", resp.error().message));
    auto parsed = json::parse(resp->body);
    if (!parsed) return std::unexpected(std::format("Parse service IPC response: {}", parsed.error()));
    if (resp->status_code == 200 && parsed->at_or_null("ok").as_bool(false)) {
        if (auto info = json::kernel_running_info_from_json(parsed->at_or_null("data"))) {
            return *info;
        }
    }
    return std::unexpected(parsed->at_or_null("error").as_string("Service failed to start core"));
}

std::expected<void, std::string> client_service_stop_core(uint32_t expected_pid) {
    return client_service_stop_core_on(kServiceIpcAddr, service_token_path(), expected_pid);
}

std::expected<void, std::string> client_service_stop_core_on(
    std::string_view addr,
    const std::filesystem::path& token_path,
    uint32_t expected_pid) {
    auto token = read_service_token(token_path);
    if (!token) return std::unexpected("TUN service token not found");

    HttpRequest req;
    req.method = "POST";
    req.url = std::format("http://{}/stop", addr);
    req.proxy_kind = HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = 2500;
    req.body = json::Value::object({{"expected_pid", expected_pid}}).dump();
    req.headers.emplace_back("Content-Type", "application/json");
    req.headers.emplace_back("Authorization", std::format("Bearer {}", *token));

    auto resp = http_request(req);
    if (!resp) return std::unexpected(std::format("Service IPC /stop failed: {}", resp.error().message));
    auto parsed = json::parse(resp->body);
    if (!parsed) return std::unexpected(std::format("Parse service IPC response: {}", parsed.error()));
    if (resp->status_code != 200 || !parsed->at_or_null("ok").as_bool(false)) {
        return std::unexpected(parsed->at_or_null("error").as_string("Service failed to stop core"));
    }
    return {};
}

domain::TunServiceStatus query_tun_service_status() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return domain::TunServiceStatus::NotInstalled;
    const std::wstring name = utf8_to_wide(kTunServiceName);
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return domain::TunServiceStatus::NotInstalled;
    }
    SERVICE_STATUS st{};
    domain::TunServiceStatus out = domain::TunServiceStatus::Stopped;
    if (QueryServiceStatus(svc, &st) &&
        (st.dwCurrentState == SERVICE_RUNNING || st.dwCurrentState == SERVICE_START_PENDING)) {
        out = domain::TunServiceStatus::Running;
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return out;
}

std::expected<void, std::string> install_and_start_tun_service(const std::filesystem::path& exe_path) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS | SC_MANAGER_CREATE_SERVICE);
    if (!scm) {
        return std::unexpected(std::format("OpenSCManagerW failed (Win32 error {})", GetLastError()));
    }
    const std::wstring name = utf8_to_wide(kTunServiceName);
    const std::wstring display = L"cclash TUN Core Service";
    const std::wstring bin_cmd = L"\"" + exe_path.wstring() + L"\" --run-service";

    SC_HANDLE svc = OpenServiceW(scm, name.c_str(),
                                 SERVICE_ALL_ACCESS | SERVICE_CHANGE_CONFIG | SERVICE_START | SERVICE_QUERY_STATUS);
    if (svc) {
        // Replacing registration while the previous owner is still online
        // would make SCM's next launch use a different directory and token.
        SERVICE_STATUS running{};
        if (!QueryServiceStatus(svc, &running) || running.dwCurrentState != SERVICE_STOPPED) {
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return std::unexpected("The existing TUN service must stop before changing registration");
        }
        if (!ChangeServiceConfigW(svc, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                                  bin_cmd.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr, display.c_str())) {
            const auto error = GetLastError();
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return std::unexpected(std::format("ChangeServiceConfigW failed (Win32 error {})", error));
        }
    } else {
        svc = CreateServiceW(scm, name.c_str(), display.c_str(), SERVICE_ALL_ACCESS,
                             SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                             bin_cmd.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    if (!svc) {
        const DWORD err = GetLastError();
        CloseServiceHandle(scm);
        return std::unexpected(std::format("CreateServiceW failed (Win32 error {})", err));
    }

    const auto owner = json::Value::object({
        {"token", cbase::path_to_utf8(service_token_path())},
        {"data", cbase::path_to_utf8(default_data_dir())},
    }).dump();
    if (auto bound = cbase::registry_write_string(cbase::RegistryHive::LocalMachine,
                                                  kServiceParameters, "Owner", owner); !bound) {
        CloseServiceHandle(svc);
        CloseServiceHandle(scm);
        return bound;
    }
    SERVICE_STATUS st{};
    QueryServiceStatus(svc, &st);
    if (st.dwCurrentState != SERVICE_RUNNING) {
        if (!StartServiceW(svc, 0, nullptr)) {
            const DWORD err = GetLastError();
            if (err != ERROR_SERVICE_ALREADY_RUNNING) {
                CloseServiceHandle(svc);
                CloseServiceHandle(scm);
                return std::unexpected(std::format("StartServiceW failed (Win32 error {})", err));
            }
        }
        for (int i = 0; i < 30; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(120));
            if (QueryServiceStatus(svc, &st) && st.dwCurrentState == SERVICE_RUNNING) break;
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return {};
}

std::expected<void, std::string> stop_and_uninstall_tun_service() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
    if (!scm) {
        return std::unexpected(std::format("OpenSCManagerW failed (Win32 error {})", GetLastError()));
    }
    const std::wstring name = utf8_to_wide(kTunServiceName);
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS | DELETE);
    if (!svc) {
        CloseServiceHandle(scm);
        return {};
    }
    SERVICE_STATUS st{};
    ControlService(svc, SERVICE_CONTROL_STOP, &st);
    for (int i = 0; i < 25; ++i) {
        if (QueryServiceStatus(svc, &st) && st.dwCurrentState == SERVICE_STOPPED) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    if (!DeleteService(svc)) {
        const DWORD err = GetLastError();
        if (err != ERROR_SERVICE_MARKED_FOR_DELETE) {
            CloseServiceHandle(svc);
            CloseServiceHandle(scm);
            return std::unexpected(std::format("DeleteService failed (Win32 error {})", err));
        }
    }
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return {};
}

std::expected<void, std::string> run_windows_service_dispatcher(
    void (*worker)(std::shared_ptr<std::atomic<bool>>)) {
    {
        std::lock_guard<std::mutex> lock(g_scm_mtx);
        g_svc_worker = worker;
    }
    std::wstring name = utf8_to_wide(kTunServiceName);
    SERVICE_TABLE_ENTRYW table[2] = {
        {name.data(), service_main},
        {nullptr, nullptr},
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        return std::unexpected(std::format("StartServiceCtrlDispatcherW failed (Win32 error {})", GetLastError()));
    }
    return {};
}

ElevationOutcome request_elevated_service_command_ex(
    const std::filesystem::path& exe_path,
    std::string_view arguments,
    void* parent_hwnd) {
    const std::wstring exe_w = exe_path.wstring();
    const std::wstring args_w = utf8_to_wide(arguments);
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.hwnd = static_cast<HWND>(parent_hwnd);
    sei.lpVerb = L"runas";
    sei.lpFile = exe_w.c_str();
    sei.lpParameters = args_w.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei)) {
        const DWORD err = GetLastError();
        if (err == ERROR_CANCELLED) {
            return ElevationOutcome{domain::ElevationStatus::Canceled, "UAC canceled"};
        }
        return ElevationOutcome{
            domain::ElevationStatus::Failed,
            std::format("UAC elevation failed (Win32 error {})", err),
        };
    }
    if (sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 30000);
        DWORD code = 1;
        GetExitCodeProcess(sei.hProcess, &code);
        CloseHandle(sei.hProcess);
        if (code != 0) {
            return ElevationOutcome{
                domain::ElevationStatus::Failed,
                std::format("Elevated command exited with code {}", code),
            };
        }
    }
    return ElevationOutcome{domain::ElevationStatus::Ok, {}};
}

ElevationOutcome ensure_tun_service_ready_with_uac(void* parent_hwnd) {
    if (query_tun_service_status() == domain::TunServiceStatus::Running &&
        client_probe_service().has_value()) {
        return ElevationOutcome{domain::ElevationStatus::Ok, {}};
    }

    const auto elev = request_elevated_service_command_ex(
        current_executable_path(), "--install-service", parent_hwnd);
    if (!elev.ok()) {
        return elev;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(6000);
    while (std::chrono::steady_clock::now() < deadline) {
        if (client_probe_service().has_value()) {
            return ElevationOutcome{domain::ElevationStatus::Ok, {}};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }
    return ElevationOutcome{
        domain::ElevationStatus::Failed,
        "TUN service started but IPC did not respond within 6s",
    };
}

std::expected<void, std::string> request_elevated_service_command(
    const std::filesystem::path& exe_path,
    std::string_view arguments) {
    const auto out = request_elevated_service_command_ex(exe_path, arguments, nullptr);
    if (out.ok()) return {};
    return std::unexpected(out.error);
}

// ============================================================================
// Registry & OS Helpers (delegated to cbase)
// ============================================================================

bool is_autostart_enabled() {
    return cbase::is_autostart_enabled("cclash");
}

std::expected<void, std::string> set_autostart_enabled(
    bool enabled,
    const std::filesystem::path& exe_path,
    bool silent_start) {
    return cbase::set_autostart_enabled("cclash", enabled, exe_path, silent_start ? "--silent" : "");
}

bool is_clash_scheme_registered() {
    return cbase::is_uri_scheme_registered("clash");
}

std::expected<void, std::string> set_clash_scheme_registered(
    bool enabled,
    const std::filesystem::path& exe_path) {
    auto r1 = cbase::set_uri_scheme_registered("clash", "cclash URL", enabled, exe_path);
    auto r2 = cbase::set_uri_scheme_registered("mihomo", "cclash Mihomo URL", enabled, exe_path);
    if (!r1) return r1;
    return r2;
}

bool is_system_ui_language_zh() {
    return cbase::is_system_locale_zh();
}

bool open_in_explorer(const std::filesystem::path& path) {
    return cbase::open_in_explorer(path);
}

std::vector<std::string> list_running_user_processes() {
    static constexpr std::array<std::string_view, 27> kIgnored = {
        "system",
        "registry",
        "idle",
        "[system process]",
        "memory compression",
        "svchost.exe",
        "csrss.exe",
        "smss.exe",
        "lsass.exe",
        "services.exe",
        "wininit.exe",
        "winlogon.exe",
        "dwm.exe",
        "conhost.exe",
        "fontdrvhost.exe",
        "sihost.exe",
        "taskhostw.exe",
        "runtimebroker.exe",
        "dllhost.exe",
        "wmiprvse.exe",
        "ctfmon.exe",
        "searchhost.exe",
        "startmenuexperiencehost.exe",
        "shellexperiencehost.exe",
        "textinputhost.exe",
        "audiodg.exe",
        "spoolsv.exe",
    };

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return {};
    }

    std::vector<std::string> procs;
    ankerl::unordered_dense::set<std::string> seen_lower;
    seen_lower.reserve(128);

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            std::string name = wide_to_utf8(pe.szExeFile);
            std::string lc = domain::to_lower_ascii(name);
            if (name.empty() || lc.empty()) continue;
            bool skip = false;
            for (auto ig : kIgnored) {
                if (lc == ig) {
                    skip = true;
                    break;
                }
            }
            if (skip) continue;
            if (seen_lower.insert(std::move(lc)).second) {
                procs.push_back(std::move(name));
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);

    std::sort(procs.begin(), procs.end(), [](const std::string& a, const std::string& b) {
        return domain::to_lower_ascii(a) < domain::to_lower_ascii(b);
    });
    return procs;
}

// ============================================================================
// Named-Pipe SingleInstanceServer & DPAPI (delegated to cbase)
// ============================================================================

struct SingleInstanceServer::Impl {
    cbase::SingleInstanceHost host;
};

SingleInstanceServer::SingleInstanceServer() : impl_(std::make_unique<Impl>()) {}
SingleInstanceServer::~SingleInstanceServer() { stop(); }

std::expected<void, std::string> SingleInstanceServer::start(
    ArgsCallback on_args,
    std::string_view pipe_name) {
    return impl_->host.start(pipe_name, [cb = std::move(on_args)](std::vector<std::string> args) {
        if (cb) cb(args);
    });
}

void SingleInstanceServer::stop() {
    if (impl_) impl_->host.stop();
}

bool try_forward_to_running(const std::vector<std::string>& args, std::string_view pipe_name) {
    return cbase::try_forward_to_running_instance(pipe_name, args);
}

std::string current_computer_name() {
    return cbase::current_device_name();
}

std::expected<std::string, std::string> dpapi_protect_to_base64(std::string_view plaintext) {
    return cbase::dpapi_protect_to_base64(plaintext);
}

std::expected<std::string, std::string> dpapi_unprotect_from_base64(std::string_view b64_cipher) {
    return cbase::dpapi_unprotect_from_base64(b64_cipher);
}

} // namespace cclash::infra
