#include "cclash/engine/kernel_supervisor.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <future>
#include <sstream>
#include <thread>

#include "cclash/domain/text.hpp"
#include "cclash/engine/mihomo_client.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/win_os.hpp"

namespace cclash::engine {

namespace {

constexpr std::array<const wchar_t*, 4> kBundledGeodataFiles = {
    L"geoip.metadb",
    L"geosite.dat",
    L"country.mmdb",
    L"geoip.dat",
};

std::atomic<uint64_t> g_secret_counter{1};

bool same_path_ci(const std::filesystem::path& a, const std::filesystem::path& b) {
    return _wcsicmp(a.wstring().c_str(), b.wstring().c_str()) == 0;
}

struct CaptureResult {
    DWORD exit_code = 1;
    std::string output;
};

std::expected<CaptureResult, std::string> run_process_capture(
    const std::filesystem::path& exe,
    const std::wstring& cmdline,
    DWORD timeout_ms = 15000) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
        return std::unexpected("CreatePipe failed");
    }
    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;
    si.hStdInput = nullptr;

    PROCESS_INFORMATION pi{};
    std::wstring cmd = cmdline;
    const std::wstring exe_w = exe.wstring();

    const BOOL ok = CreateProcessW(
        exe_w.c_str(),
        cmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);
    CloseHandle(write_pipe);
    if (!ok) {
        const DWORD err = GetLastError();
        CloseHandle(read_pipe);
        return std::unexpected(std::format("Failed to launch process (Win32 error {})", err));
    }

    std::string out;
    std::array<char, 4096> buf{};
    DWORD nread = 0;
    while (ReadFile(read_pipe, buf.data(), static_cast<DWORD>(buf.size()), &nread, nullptr) && nread > 0) {
        out.append(buf.data(), nread);
        if (out.size() > 512 * 1024) break;
    }
    CloseHandle(read_pipe);

    const DWORD wait_res = WaitForSingleObject(pi.hProcess, timeout_ms);
    DWORD code = 1;
    if (wait_res == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1);
    } else {
        GetExitCodeProcess(pi.hProcess, &code);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return CaptureResult{code, std::move(out)};
}

std::optional<std::string> extract_mihomo_error_summary(std::string_view raw) {
    std::vector<std::string_view> lines;
    size_t pos = 0;
    while (pos <= raw.size()) {
        const size_t nl = raw.find('\n', pos);
        std::string_view line =
            (nl == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        lines.push_back(line);
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }

    for (std::string_view needle : {"level=fatal", "level=error"}) {
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
            if (it->find(needle) != std::string_view::npos) {
                if (const auto mp = it->find("msg=\""); mp != std::string_view::npos) {
                    std::string msg(it->substr(mp + 5));
                    if (!msg.empty() && msg.back() == '"') msg.pop_back();
                    std::string clean = domain::trim_copy(msg);
                    if (!clean.empty()) return clean;
                }
                return domain::trim_copy(*it);
            }
        }
    }

    for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
        std::string t = domain::trim_copy(*it);
        if (!t.empty()) return t;
    }
    return std::nullopt;
}

} // namespace

std::filesystem::path managed_core_path(const std::filesystem::path& data_dir) {
    return data_dir / L"core" / L"mihomo.exe";
}

std::vector<std::filesystem::path> bundled_core_candidates() {
    std::vector<std::filesystem::path> out;
    const auto cur_exe = infra::current_executable_path();
    if (!cur_exe.empty()) {
        const auto dir = cur_exe.parent_path();
        out.push_back(dir / L"mihomo.exe");
        out.push_back(dir / L"resources" / L"core" / L"mihomo.exe");
        out.push_back(dir / L"core" / L"mihomo.exe");
        const auto p1 = dir.parent_path();
        const auto p2 = p1.parent_path();
        if (!p2.empty()) {
            out.push_back(p2 / L"assets" / L"core" / L"mihomo.exe");
        }
        const auto p3 = p2.parent_path();
        if (!p3.empty()) {
            out.push_back(p3 / L"assets" / L"core" / L"mihomo.exe");
        }
    }
    return out;
}

bool is_bundled_core_path(const std::filesystem::path& exe_path) {
    for (const auto& cand : bundled_core_candidates()) {
        if (same_path_ci(cand, exe_path)) return true;
    }
    return false;
}

std::optional<std::string> parse_mihomo_version_output(std::string_view raw) {
    size_t pos = 0;
    while (pos <= raw.size()) {
        const size_t nl = raw.find('\n', pos);
        const std::string_view line =
            (nl == std::string_view::npos) ? raw.substr(pos) : raw.substr(pos, nl - pos);
        const std::string trimmed = domain::trim_copy(line);
        if (domain::icontains(trimmed, "mihomo") ||
            domain::icontains(trimmed, "clash meta") ||
            domain::icontains(trimmed, "clash.meta")) {
            std::istringstream iss(trimmed);
            std::string w;
            std::string short_ver;
            int count = 0;
            while (count < 3 && (iss >> w)) {
                if (!short_ver.empty()) short_ver.push_back(' ');
                short_ver += w;
                ++count;
            }
            return short_ver.empty() ? trimmed : short_ver;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return std::nullopt;
}

std::expected<CoreProbeResult, std::string> probe_core_binary(const std::filesystem::path& exe_path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(exe_path, ec)) {
        return std::unexpected(std::format("Core binary not found: {}", infra::wide_to_utf8(exe_path.wstring())));
    }
    const std::wstring cmd = L"\"" + exe_path.wstring() + L"\" -v";
    auto cap = run_process_capture(exe_path, cmd, 8000);
    if (!cap) return std::unexpected(cap.error());
    if (cap->exit_code != 0) {
        return std::unexpected(std::format("Binary exited with code {}", cap->exit_code));
    }
    auto ver = parse_mihomo_version_output(cap->output);
    if (!ver) {
        return std::unexpected("Selected executable is not a valid Mihomo / Clash Meta core");
    }
    return CoreProbeResult{exe_path, std::move(*ver), is_bundled_core_path(exe_path)};
}

std::optional<CoreProbeResult> discover_existing_core(
    const std::filesystem::path& data_dir,
    const std::optional<std::filesystem::path>& configured) {
    std::vector<std::filesystem::path> candidates;
    if (configured && !configured->empty()) {
        candidates.push_back(*configured);
    }
    auto bundled = bundled_core_candidates();
    candidates.insert(candidates.end(), bundled.begin(), bundled.end());
    candidates.push_back(managed_core_path(data_dir));

    std::error_code ec;
    for (const auto& cand : candidates) {
        if (std::filesystem::is_regular_file(cand, ec)) {
            if (auto probed = probe_core_binary(cand)) {
                return *probed;
            }
        }
    }
    return std::nullopt;
}

std::expected<CoreProbeResult, std::string> import_local_core(
    const std::filesystem::path& data_dir,
    const std::filesystem::path& src_exe) {
    auto probed = probe_core_binary(src_exe);
    if (!probed) return std::unexpected(probed.error());
    const auto dest = managed_core_path(data_dir);
    std::error_code ec;
    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec) return std::unexpected(std::format("Create core dir: {}", ec.message()));

    if (!same_path_ci(src_exe, dest)) {
        auto tmp = dest;
        tmp += L".tmp." + std::to_wstring(GetCurrentProcessId());
        std::filesystem::copy_file(src_exe, tmp, std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) return std::unexpected(std::format("Copy core binary: {}", ec.message()));
        if (!MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            const DWORD err = GetLastError();
            std::filesystem::remove(tmp, ec);
            return std::unexpected(std::format("Install core binary failed (Win32 error {})", err));
        }
    }
    return CoreProbeResult{dest, probed->version, false};
}

void ensure_bundled_geodata_seeded(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);

    std::vector<std::filesystem::path> search_dirs;
    if (!core_exe.parent_path().empty()) {
        search_dirs.push_back(core_exe.parent_path());
    }
    for (const auto& cand : bundled_core_candidates()) {
        const auto parent = cand.parent_path();
        if (!parent.empty() &&
            std::none_of(search_dirs.begin(), search_dirs.end(), [&](const auto& d) { return same_path_ci(d, parent); })) {
            search_dirs.push_back(parent);
        }
    }

    for (const wchar_t* file_name : kBundledGeodataFiles) {
        const auto dest = data_dir / file_name;
        if (std::filesystem::is_regular_file(dest, ec) && std::filesystem::file_size(dest, ec) > 64) {
            continue;
        }
        for (const auto& dir : search_dirs) {
            const auto src = dir / file_name;
            if (std::filesystem::is_regular_file(src, ec) && std::filesystem::file_size(src, ec) > 64) {
                const auto tmp = data_dir / (std::wstring(file_name) + L".tmp." + std::to_wstring(GetCurrentProcessId()));
                if (std::filesystem::copy_file(src, tmp, std::filesystem::copy_options::overwrite_existing, ec)) {
                    MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING);
                } else {
                    std::filesystem::remove(tmp, ec);
                }
                break;
            }
        }
    }
}

std::expected<uint16_t, std::string> allocate_free_loopback_port() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        return std::unexpected("Allocate loopback port: socket failed");
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return std::unexpected("Allocate loopback port: bind failed");
    }
    int len = sizeof(addr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        closesocket(s);
        return std::unexpected("Allocate loopback port: getsockname failed");
    }
    const uint16_t port = ntohs(addr.sin_port);
    closesocket(s);
    return port;
}

std::string generate_controller_secret() {
    const uint64_t seq = g_secret_counter.fetch_add(1, std::memory_order_relaxed);
    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string seed = std::format("cclash-secret-v1:{}:{}:{}", now_ns, GetCurrentProcessId(), seq);
    auto hex = infra::sha256_hex(seed);
    if (hex && hex->size() >= 32) {
        return hex->substr(0, 32);
    }
    return "cclashfallbacksecret000000000001";
}

struct ClashCoreManager::Impl {
    HANDLE process_handle = nullptr;
    HANDLE job_handle = nullptr;
    std::optional<domain::CoreRunningInfo> running;

    void close_handles() {
        if (process_handle) {
            TerminateProcess(process_handle, 0);
            WaitForSingleObject(process_handle, 3000);
            CloseHandle(process_handle);
            process_handle = nullptr;
        }
        if (job_handle) {
            CloseHandle(job_handle);
            job_handle = nullptr;
        }
        running = std::nullopt;
    }

    ~Impl() { close_handles(); }
};

ClashCoreManager::ClashCoreManager() : impl_(std::make_unique<Impl>()) {}
ClashCoreManager::~ClashCoreManager() = default;
ClashCoreManager::ClashCoreManager(ClashCoreManager&&) noexcept = default;
ClashCoreManager& ClashCoreManager::operator=(ClashCoreManager&&) noexcept = default;

const std::optional<domain::CoreRunningInfo>& ClashCoreManager::running_info() const noexcept {
    return impl_->running;
}

bool ClashCoreManager::is_running() {
    if (!impl_ || !impl_->process_handle) return false;
    const DWORD wait = WaitForSingleObject(impl_->process_handle, 0);
    if (wait == WAIT_TIMEOUT) {
        return true;
    }
    CloseHandle(impl_->process_handle);
    impl_->process_handle = nullptr;
    if (impl_->job_handle) {
        CloseHandle(impl_->job_handle);
        impl_->job_handle = nullptr;
    }
    impl_->running = std::nullopt;
    return false;
}

std::expected<void, std::string> ClashCoreManager::test_config(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    const std::filesystem::path& yaml_path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(core_exe, ec)) {
        return std::unexpected(std::format("mihomo core not found: {}", infra::wide_to_utf8(core_exe.wstring())));
    }
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create data dir: {}", ec.message()));
    ensure_bundled_geodata_seeded(core_exe, data_dir);

    const std::wstring cmd = L"\"" + core_exe.wstring() + L"\" -t -d \"" + data_dir.wstring() +
                             L"\" -f \"" + yaml_path.wstring() + L"\"";
    auto cap = run_process_capture(core_exe, cmd, 15000);
    if (!cap) return std::unexpected(std::format("Failed to launch mihomo -t: {}", cap.error()));
    if (cap->exit_code == 0) return {};

    auto summary = extract_mihomo_error_summary(cap->output);
    return std::unexpected(summary.value_or(std::format("mihomo -t exited with code {}", cap->exit_code)));
}

std::expected<domain::CoreRunningInfo, std::string> ClashCoreManager::start(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::ClashSettings& settings,
    std::span<const FusedSubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    stop();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(core_exe, ec)) {
        return std::unexpected(std::format("mihomo core not found: {}", infra::wide_to_utf8(core_exe.wstring())));
    }
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create cclash data dir: {}", ec.message()));
    ensure_bundled_geodata_seeded(core_exe, data_dir);

    auto port = allocate_free_loopback_port();
    if (!port) return std::unexpected(port.error());
    const std::string controller_addr = std::format("127.0.0.1:{}", *port);
    const std::string secret = generate_controller_secret();

    const std::string runtime_yaml = synthesize_runtime_yaml(
        profile_yaml, settings, controller_addr, secret, extra_sources, primary_health_unusable);
    const auto runtime_yaml_path = data_dir / L"runtime.yaml";
    if (auto wr = infra::write_atomic_string(runtime_yaml_path, runtime_yaml); !wr) {
        return std::unexpected(std::format("Write runtime.yaml: {}", wr.error()));
    }

    const auto log_path = data_dir / L"mihomo.log";
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE log_file = CreateFileW(
        log_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (log_file != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = log_file;
        si.hStdError = log_file;
        si.hStdInput = nullptr;
    }

    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    std::wstring cmd = L"\"" + core_exe.wstring() + L"\" -d \"" + data_dir.wstring() +
                       L"\" -f \"" + runtime_yaml_path.wstring() + L"\"";
    PROCESS_INFORMATION pi{};
    const std::wstring exe_w = core_exe.wstring();
    const BOOL spawned = CreateProcessW(
        exe_w.c_str(),
        cmd.data(),
        nullptr,
        nullptr,
        log_file != INVALID_HANDLE_VALUE ? TRUE : FALSE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &si,
        &pi);
    if (log_file != INVALID_HANDLE_VALUE) {
        CloseHandle(log_file);
    }
    if (!spawned) {
        const DWORD err = GetLastError();
        if (job) CloseHandle(job);
        return std::unexpected(std::format("Failed to spawn mihomo (Win32 error {})", err));
    }

    if (job) {
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    const uint32_t pid = pi.dwProcessId;
    auto client = ClashApiClient::create(controller_addr, secret);
    if (!client) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 2000);
        CloseHandle(pi.hProcess);
        if (job) CloseHandle(job);
        return std::unexpected(client.error());
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    std::string last_err;
    while (std::chrono::steady_clock::now() < deadline) {
        const DWORD wait = WaitForSingleObject(pi.hProcess, 0);
        if (wait == WAIT_OBJECT_0) {
            DWORD exit_code = 1;
            GetExitCodeProcess(pi.hProcess, &exit_code);
            CloseHandle(pi.hProcess);
            if (job) CloseHandle(job);
            const auto log_text = infra::read_text_file(log_path).value_or("");
            const auto detail = extract_mihomo_error_summary(log_text)
                                    .value_or(std::format("mihomo exited early (code {})", exit_code));
            return std::unexpected(detail);
        }
        auto ver = client->get_version();
        if (ver) {
            domain::CoreRunningInfo info{*ver, controller_addr, secret, pid, runtime_yaml_path};
            impl_->process_handle = pi.hProcess;
            impl_->job_handle = job;
            impl_->running = info;
            return info;
        }
        last_err = ver.error();
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
    }

    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 3000);
    CloseHandle(pi.hProcess);
    if (job) CloseHandle(job);
    const auto log_text = infra::read_text_file(log_path).value_or("");
    const auto reason = extract_mihomo_error_summary(log_text).value_or(last_err);
    return std::unexpected(std::format("mihomo did not become ready within 8s ({})", reason));
}

void ClashCoreManager::stop() {
    if (impl_) {
        impl_->close_handles();
    }
}

namespace {

std::atomic<uint64_t> g_canary_seq{1};

struct CanaryProcessGuard {
    HANDLE process = nullptr;
    HANDLE job = nullptr;
    std::filesystem::path yaml_path;
    std::filesystem::path log_path;

    ~CanaryProcessGuard() {
        if (process) {
            TerminateProcess(process, 0);
            WaitForSingleObject(process, 2000);
            CloseHandle(process);
        }
        if (job) {
            CloseHandle(job);
        }
        std::error_code ec;
        if (!yaml_path.empty()) std::filesystem::remove(yaml_path, ec);
        if (!log_path.empty()) std::filesystem::remove(log_path, ec);
    }
};

bool probe_http_204_ok(
    std::string_view url,
    infra::HttpProxyKind proxy_kind,
    std::string_view proxy_host_port,
    uint32_t timeout_ms) {
    infra::HttpRequest req;
    req.method = "GET";
    req.url = std::string(url);
    req.proxy_kind = proxy_kind;
    req.proxy_host_port = std::string(proxy_host_port);
    req.timeout_ms = timeout_ms;
    req.max_redirects = 1;
    req.headers.emplace_back("User-Agent", "cclash/0.1.1");
    auto resp = infra::http_request(req);
    return resp && resp->status_code >= 200 && resp->status_code < 400;
}

} // namespace

CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view primary_yaml,
    const domain::ClashSettings& settings,
    std::span<const FusedSubscriptionSource> extra_sources,
    bool run_network_probes) {
    const auto t0 = std::chrono::steady_clock::now();
    CanaryProbeReport report;
    auto finish = [&]() {
        report.elapsed_ms = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0)
                .count());
        return report;
    };

    if (auto valid = validate_clash_yaml(primary_yaml); !valid) {
        report.failure_reason = valid.error();
        return finish();
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(core_exe, ec)) {
        report.failure_reason = std::format("mihomo core not found: {}", infra::wide_to_utf8(core_exe.wstring()));
        return finish();
    }
    std::filesystem::create_directories(data_dir, ec);
    if (ec) {
        report.failure_reason = std::format("Create data dir failed: {}", ec.message());
        return finish();
    }
    ensure_bundled_geodata_seeded(core_exe, data_dir);

    const uint64_t seq = g_canary_seq.fetch_add(1, std::memory_order_relaxed);
    CanaryProcessGuard guard;
    guard.yaml_path = data_dir / std::format(L"canary_{}_{}.yaml", GetCurrentProcessId(), seq);
    guard.log_path = data_dir / std::format(L"canary_{}_{}.log", GetCurrentProcessId(), seq);

    // Step 1: Full syntax check via mihomo -t on the exact target settings
    const std::string check_yaml = synthesize_runtime_yaml(
        primary_yaml, settings, "127.0.0.1:0", "canary-syntax", extra_sources);
    if (auto wr = infra::write_atomic_string(guard.yaml_path, check_yaml); !wr) {
        report.failure_reason = std::format("Write canary YAML: {}", wr.error());
        return finish();
    }
    if (auto chk = ClashCoreManager::test_config(core_exe, data_dir, guard.yaml_path); !chk) {
        report.failure_reason = chk.error();
        return finish();
    }
    report.syntax_ok = true;

    if (!run_network_probes) {
        report.direct_ok = true;
        report.proxy_ok = true;
        return finish();
    }

    // Step 2: Allocate two isolated ephemeral loopback ports for shadow live probing
    auto mixed_port = allocate_free_loopback_port();
    auto ctrl_port = allocate_free_loopback_port();
    if (!mixed_port || !ctrl_port || *mixed_port == *ctrl_port) {
        report.failure_reason = "Failed to allocate isolated loopback ports for shadow canary";
        return finish();
    }

    domain::ClashSettings shadow_settings = settings;
    shadow_settings.mixed_port = *mixed_port;
    shadow_settings.tun_enabled = false;
    shadow_settings.allow_lan = false;

    const std::string shadow_ctrl = std::format("127.0.0.1:{}", *ctrl_port);
    const std::string shadow_secret = generate_controller_secret();
    const std::string shadow_yaml = synthesize_runtime_yaml(
        primary_yaml, shadow_settings, shadow_ctrl, shadow_secret, extra_sources);
    if (auto wr = infra::write_atomic_string(guard.yaml_path, shadow_yaml); !wr) {
        report.failure_reason = std::format("Write shadow YAML: {}", wr.error());
        return finish();
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE log_file = CreateFileW(
        guard.log_path.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        &sa,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (log_file != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = log_file;
        si.hStdError = log_file;
    }

    guard.job = CreateJobObjectW(nullptr, nullptr);
    if (guard.job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(guard.job, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    std::wstring cmd = L"\"" + core_exe.wstring() + L"\" -d \"" + data_dir.wstring() +
                       L"\" -f \"" + guard.yaml_path.wstring() + L"\"";
    PROCESS_INFORMATION pi{};
    const std::wstring exe_w = core_exe.wstring();
    const BOOL spawned = CreateProcessW(
        exe_w.c_str(),
        cmd.data(),
        nullptr,
        nullptr,
        log_file != INVALID_HANDLE_VALUE ? TRUE : FALSE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &si,
        &pi);
    if (log_file != INVALID_HANDLE_VALUE) CloseHandle(log_file);
    if (!spawned) {
        report.failure_reason = std::format("Failed spawning shadow canary (Win32 error {})", GetLastError());
        return finish();
    }
    guard.process = pi.hProcess;
    if (guard.job) AssignProcessToJobObject(guard.job, guard.process);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    auto api = ClashApiClient::create(shadow_ctrl, shadow_secret);
    if (!api) {
        report.failure_reason = api.error();
        return finish();
    }

    bool ready = false;
    const auto ready_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    while (std::chrono::steady_clock::now() < ready_deadline) {
        if (WaitForSingleObject(guard.process, 0) == WAIT_OBJECT_0) {
            const auto log_text = infra::read_text_file(guard.log_path).value_or("");
            report.failure_reason = extract_mihomo_error_summary(log_text).value_or("Shadow canary exited early");
            return finish();
        }
        if (api->get_version()) {
            ready = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    if (!ready) {
        report.failure_reason = "Shadow canary did not respond within 2.5s";
        return finish();
    }

    const std::string proxy_hp = std::format("127.0.0.1:{}", *mixed_port);
    const std::string delay_url = domain::validate_latency_test_url(settings.latency_test_url)
                                      .value_or("https://www.gstatic.com/generate_204");

    // Step 3: Concurrent direct-plane & proxy-plane verification
    auto fut_direct = std::async(std::launch::async, [&]() -> std::pair<bool, bool> {
        if (probe_http_204_ok("http://connect.rom.miui.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2000) ||
            probe_http_204_ok("http://wifi.vivo.com.cn/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2000)) {
            return {true, false};
        }
        const bool bypass_ok = probe_http_204_ok(
            "http://connect.rom.miui.com/generate_204", infra::HttpProxyKind::BypassProxy, "", 1200);
        return {false, !bypass_ok};
    });

    auto fut_proxy = std::async(std::launch::async, [&]() -> std::tuple<bool, std::optional<std::string>, std::optional<std::string>> {
        if (probe_http_204_ok("https://cp.cloudflare.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2200) ||
            probe_http_204_ok("https://www.gstatic.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2200)) {
            return {true, std::nullopt, std::nullopt};
        }
        if (auto snap = api->get_proxies()) {
            const domain::ProxyGroup* sel_grp = nullptr;
            for (const auto& g : snap->groups) {
                if (!g.hidden && g.group_type.is_selectable()) {
                    sel_grp = &g;
                    break;
                }
            }
            if (sel_grp) {
                size_t tested = 0;
                for (const auto& member : sel_grp->all) {
                    if (tested >= 4) break;
                    if (member == "DIRECT" || member == "REJECT" || member == "REJECT-DROP" ||
                        member == "PASS" || domain::is_junk_info_node_name(member)) {
                        continue;
                    }
                    if (const auto it = snap->nodes.find(member); it != snap->nodes.end()) {
                        const auto& t = it->second.node_type;
                        if (t == "Selector" || t == "URLTest" || t == "Fallback" || t == "LoadBalance") {
                            continue;
                        }
                    }
                    ++tested;
                    if (auto d = api->test_node_delay(member, delay_url, 1500); d && *d > 0) {
                        (void)api->select_proxy(sel_grp->name, member);
                        return {true, sel_grp->name, member};
                    }
                }
            }
        }
        return {false, std::nullopt, std::nullopt};
    });

    const auto [direct_ok, host_offline] = fut_direct.get();
    auto [proxy_ok, sug_grp, sug_node] = fut_proxy.get();
    report.direct_ok = direct_ok;
    report.host_offline = host_offline;
    report.proxy_ok = proxy_ok;
    report.suggested_group = std::move(sug_grp);
    report.suggested_node = std::move(sug_node);
    if (!direct_ok && !host_offline) {
        report.failure_reason = "Shadow canary direct plane failed while host network is online (possible DNS/routing blackout)";
    } else if (!proxy_ok && !host_offline) {
        report.failure_reason = "Shadow canary proxy plane timed out on all tested nodes";
    }
    return finish();
}

std::filesystem::path last_known_good_yaml_path(const std::filesystem::path& data_dir) {
    return data_dir / L"last_known_good.yaml";
}

std::expected<void, std::string> save_last_known_good_yaml(
    const std::filesystem::path& data_dir,
    std::string_view runtime_yaml) {
    return infra::write_atomic_string(last_known_good_yaml_path(data_dir), runtime_yaml);
}

std::optional<std::string> load_last_known_good_yaml(const std::filesystem::path& data_dir) {
    auto raw = infra::read_text_file(last_known_good_yaml_path(data_dir));
    if (!raw || domain::trim_sv(*raw).empty()) return std::nullopt;
    return *raw;
}

std::expected<void, std::string> run_tun_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> stop_flag) {
    return run_tun_service_ipc_server_on(
        infra::SERVICE_IPC_ADDR, infra::service_token_path(), std::move(stop_flag));
}

std::expected<void, std::string> run_tun_service_ipc_server_on(
    std::string_view bind_addr,
    const std::filesystem::path& token_path,
    std::shared_ptr<std::atomic<bool>> stop_flag) {
    ClashCoreManager core_mgr;
    infra::ServiceCoreCallbacks cbs;
    cbs.start_core = [&](const std::filesystem::path& core_exe,
                         const std::filesystem::path& data_dir,
                         std::string_view profile_yaml,
                         const domain::ClashSettings& settings,
                         std::span<const domain::FusedSubscriptionSource> extra_sources,
                         bool primary_health_unusable) {
        return core_mgr.start(
            core_exe, data_dir, profile_yaml, settings, extra_sources, primary_health_unusable);
    };
    cbs.stop_core = [&]() { core_mgr.stop(); };
    cbs.is_core_running = [&]() { return core_mgr.is_running(); };
    return infra::run_service_ipc_server_on(bind_addr, token_path, std::move(stop_flag), std::move(cbs));
}

} // namespace cclash::engine
