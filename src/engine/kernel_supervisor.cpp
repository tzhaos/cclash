#include "cclash/engine/kernel_supervisor.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <future>
#include <sstream>
#include <type_traits>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

constexpr std::array<const wchar_t*, 4> kBundledGeodataFiles = {
    L"geoip.metadb", L"geosite.dat", L"country.mmdb", L"geoip.dat",
};

bool same_path_ci(const std::filesystem::path& a, const std::filesystem::path& b) {
    return _wcsicmp(a.wstring().c_str(), b.wstring().c_str()) == 0;
}

bool probe_http_204_ok(std::string_view url, uint16_t port) {
    infra::HttpRequest req;
    req.method = "GET";
    req.url = std::string(url);
    req.proxy_kind = infra::HttpProxyKind::NamedProxy;
    req.proxy_host_port = std::format("127.0.0.1:{}", port);
    req.timeout_ms = 2200;
    req.max_redirects = 0;
    req.headers.emplace_back("User-Agent", "cclash/0.2.5");
    auto resp = infra::http_request(req);
    return resp && resp->status_code == 204;
}

struct HandleCloser {
    void operator()(HANDLE handle) const noexcept {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

std::unexpected<std::string> win32_error(std::string_view operation, DWORD code = GetLastError()) {
    return std::unexpected(std::format("{} (Win32 error {})", operation, code));
}

// Only inherit this launch's output handle, even when other probes are running.
std::expected<UniqueHandle, std::string> spawn_mihomo(
    const std::filesystem::path& exe, std::wstring cmd, HANDLE output, HANDLE job = nullptr) {
    SIZE_T size = 0;
    const DWORD attribute_count = job ? 2u : 1u;
    InitializeProcThreadAttributeList(nullptr, attribute_count, 0, &size);
    if (!size) return win32_error("Size process attribute list");
    std::vector<unsigned char> storage(size);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = output;
    si.StartupInfo.hStdError = output;
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, attribute_count, 0, &size)) {
        return win32_error("Initialize process attribute list");
    }
    const std::unique_ptr<std::remove_pointer_t<LPPROC_THREAD_ATTRIBUTE_LIST>, decltype(&DeleteProcThreadAttributeList)>
        attributes(si.lpAttributeList, &DeleteProcThreadAttributeList);
    if (!UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   &output, sizeof(output), nullptr, nullptr)) {
        return win32_error("Set inherited Mihomo handles");
    }

    // Create the process inside the job. A crash between process creation
    // and a later AssignProcessToJobObject would strand a suspended child.
    if (job && !UpdateProcThreadAttribute(attributes.get(), 0, PROC_THREAD_ATTRIBUTE_JOB_LIST,
                                          &job, sizeof(job), nullptr, nullptr)) {
        return win32_error("Attach Mihomo to job");
    }
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT;
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, flags,
                        nullptr, nullptr, &si.StartupInfo, &pi)) {
        return win32_error("Launch Mihomo");
    }
    CloseHandle(pi.hThread);
    return UniqueHandle(pi.hProcess);
}

struct CaptureResult {
    DWORD exit_code = 1;
    std::string output;
};

std::expected<CaptureResult, std::string> run_process_capture(
    const std::filesystem::path& exe, const std::wstring& cmd, DWORD timeout_ms) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE reader = nullptr;
    HANDLE writer = nullptr;
    if (!CreatePipe(&reader, &writer, &sa, 0)) return win32_error("Create Mihomo pipe");
    UniqueHandle input(reader);
    UniqueHandle output(writer);
    auto process = spawn_mihomo(exe, cmd, output.get());
    output.reset();
    if (!process) return std::unexpected(process.error());

    CaptureResult result;
    std::array<char, 4096> buffer{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    // A blocking ReadFile before the timed wait would hang on a silent child.
    bool exited = false;
    while (std::chrono::steady_clock::now() < deadline) {
        DWORD available = 0;
        if (PeekNamedPipe(input.get(), nullptr, 0, nullptr, &available, nullptr) && available) {
            DWORD n = 0;
            const DWORD count = std::min(available, static_cast<DWORD>(buffer.size()));
            if (ReadFile(input.get(), buffer.data(), count, &n, nullptr) && n) {
                result.output.append(buffer.data(), n);
                if (result.output.size() > 512 * 1024) result.output.erase(0, 256 * 1024);
                continue;
            }
        }
        if (exited) {
            if (!GetExitCodeProcess(process->get(), &result.exit_code)) return win32_error("Read Mihomo exit code");
            return result;
        }
        exited = WaitForSingleObject(process->get(), 10) == WAIT_OBJECT_0;
    }
    TerminateProcess(process->get(), 1);
    WaitForSingleObject(process->get(), 2000);
    return std::unexpected(std::format("Mihomo command timed out after {} ms", timeout_ms));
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

std::string normalize_mihomo_version(std::string_view version) {
    if (version.starts_with('v')) return std::format("Mihomo {}", version);
    return std::string(version);
}

std::optional<std::string> parse_mihomo_version_output(std::string_view raw) {
    std::istringstream output{std::string(raw)};
    std::string line;
    while (std::getline(output, line)) {
        std::istringstream fields(line);
        std::string name, version;
        if (!(fields >> name >> version)) continue;
        if (domain::iequals(name, "Mihomo") || domain::iequals(name, "Clash")) {
            if (domain::iequals(version, "Meta")) {
                if (!(fields >> version)) continue;
            } else if (domain::iequals(name, "Clash")) {
                continue;
            }
        } else if (!domain::iequals(name, "Clash.Meta")) {
            continue;
        }
        if (version.size() > 1 && version.front() == 'v' && version[1] >= '0' && version[1] <= '9') {
            return normalize_mihomo_version(version);
        }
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
        auto parent = dir;
        for (int level = 0; level < 4 && parent.has_relative_path(); ++level) {
            parent = parent.parent_path();
            out.push_back(parent / L"assets" / L"core" / L"mihomo.exe");
        }
    }
    return out;
}

std::expected<KernelProbeResult, std::string> probe_core_binary(const std::filesystem::path& exe_path) {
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
    const auto bundled = bundled_core_candidates();
    const bool is_bundled = std::any_of(bundled.begin(), bundled.end(), [&](const auto& path) {
        return same_path_ci(path, exe_path);
    });
    return KernelProbeResult{exe_path, std::move(*ver), is_bundled};
}

std::optional<KernelProbeResult> discover_existing_core(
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

// A concurrent Mihomo process must own its cache.db. Share only the managed
// geodata, never the main process's writable working directory.
std::expected<void, std::string> prepare_core_home(
    const std::filesystem::path& data_dir, const std::filesystem::path& home) {
    std::error_code ec;
    std::filesystem::create_directories(home, ec);
    if (ec) return std::unexpected(ec.message());
    for (const auto* name : kBundledGeodataFiles) {
        const auto source = data_dir / name;
        if (!std::filesystem::is_regular_file(source, ec)) continue;
        std::filesystem::copy_file(source, home / name, std::filesystem::copy_options::update_existing, ec);
        if (ec) return std::unexpected(ec.message());
    }
    return {};
}

void ensure_bundled_geodata_seeded(
    const std::filesystem::path& core_exe, const std::filesystem::path& data_dir) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
    std::vector<std::filesystem::path> search_dirs;
    auto push_dir = [&](const std::filesystem::path& d) {
        if (!d.empty() && std::filesystem::is_directory(d, ec) &&
            std::none_of(search_dirs.begin(), search_dirs.end(), [&](const auto& x) { return same_path_ci(x, d); })) {
            search_dirs.push_back(d);
        }
    };
    push_dir(core_exe.parent_path());
    for (const auto& cand : bundled_core_candidates()) push_dir(cand.parent_path());

    for (const wchar_t* file_name : kBundledGeodataFiles) {
        const auto dest = data_dir / file_name;
        if (std::filesystem::is_regular_file(dest, ec) && std::filesystem::file_size(dest, ec) > 64) continue;
        for (const auto& dir : search_dirs) {
            const auto src = dir / file_name;
            if (std::filesystem::is_regular_file(src, ec) && std::filesystem::file_size(src, ec) > 64) {
                const auto tmp = data_dir / std::format(L"{}.tmp.{}.{}", file_name, GetCurrentProcessId(), GetCurrentThreadId());
                if (std::filesystem::copy_file(src, tmp, std::filesystem::copy_options::overwrite_existing, ec) &&
                    MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING)) break;
                std::filesystem::remove(tmp, ec);
            }
        }
    }
}

std::expected<uint16_t, std::string> allocate_free_loopback_port() {
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return std::unexpected("Initialize Winsock failed");
    struct WinsockGuard {
        ~WinsockGuard() { WSACleanup(); }
    } guard;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return std::unexpected("Allocate loopback port: socket failed");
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
    std::array<unsigned char, 16> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0) {
        return {};
    }
    constexpr char hex[] = "0123456789abcdef";
    std::string secret;
    secret.reserve(32);
    for (const auto byte : bytes) {
        secret.push_back(hex[byte >> 4]);
        secret.push_back(hex[byte & 0xf]);
    }
    return secret;
}

namespace {

struct MihomoProcess {
    UniqueHandle job;
    UniqueHandle process;

    void stop() {
        if (process) {
            TerminateProcess(process.get(), 0);
            WaitForSingleObject(process.get(), 2000);
            process.reset();
        }
        job.reset();
    }

    ~MihomoProcess() { stop(); }

    std::expected<std::string, std::string> launch(
        const std::filesystem::path& core_exe, const std::filesystem::path& data_dir,
        const std::filesystem::path& yaml_path, const std::filesystem::path& log_path,
        const KernelRpcClient& api, const domain::AppSettings& settings, std::chrono::milliseconds timeout) {
        UniqueHandle new_job(CreateJobObjectW(nullptr, nullptr));
        if (!new_job) return win32_error("Create Mihomo job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!SetInformationJobObject(new_job.get(), JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
            return win32_error("Set Mihomo job limits");
        }
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        UniqueHandle log(CreateFileW(log_path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (log.get() == INVALID_HANDLE_VALUE) return win32_error("Open Mihomo log");
        auto cmd = std::format(L"\"{}\" -d \"{}\" -f \"{}\"", core_exe.native(), data_dir.native(), yaml_path.native());
        auto child = spawn_mihomo(core_exe, std::move(cmd), log.get(), new_job.get());
        log.reset();
        if (!child) return std::unexpected(child.error());

        const auto deadline = std::chrono::steady_clock::now() + timeout;
        std::string last_error;
        while (std::chrono::steady_clock::now() < deadline) {
            if (WaitForSingleObject(child->get(), 0) != WAIT_TIMEOUT) {
                DWORD code = 1;
                GetExitCodeProcess(child->get(), &code);
                auto detail = extract_mihomo_error_summary(cbase::read_text_file(log_path).value_or(""));
                return std::unexpected(detail.value_or(std::format("Mihomo exited early (code {})", code)));
            }
            if (auto version = api.get_version()) {
                const auto config = api.get_configs_summary(500u);
                if (!config) {
                    last_error = config.error();
                } else if (*config != KernelConfigSummary::from_settings(settings)) {
                    last_error = "Mihomo did not apply the requested proxy or TUN configuration";
                } else if (!config->listeners_ready(std::chrono::milliseconds(80))) {
                    last_error = "The configured proxy ports are not listening";
                } else if (WaitForSingleObject(child->get(), 0) == WAIT_TIMEOUT) {
                    process = std::move(*child);
                    job = std::move(new_job);
                    return normalize_mihomo_version(*version);
                }
            } else {
                last_error = version.error();
            }
            WaitForSingleObject(child->get(), 80);
        }
        // Stop the child before reading its log or removing a canary configuration.
        TerminateProcess(child->get(), 1);
        WaitForSingleObject(child->get(), 2000);
        auto detail = extract_mihomo_error_summary(cbase::read_text_file(log_path).value_or(""));
        return std::unexpected(std::format("Mihomo did not become ready within {} ms ({})",
                                           timeout.count(), detail.value_or(last_error)));
    }
};

} // namespace

struct KernelSupervisor::Impl {
    MihomoProcess child;
    std::optional<domain::KernelRunningInfo> running;
};

KernelSupervisor::KernelSupervisor() : impl_(std::make_unique<Impl>()) {}
KernelSupervisor::~KernelSupervisor() = default;
KernelSupervisor::KernelSupervisor(KernelSupervisor&&) noexcept = default;
KernelSupervisor& KernelSupervisor::operator=(KernelSupervisor&&) noexcept = default;

const std::optional<domain::KernelRunningInfo>& KernelSupervisor::running_info() const noexcept {
    return impl_->running;
}

bool KernelSupervisor::is_running() {
    if (!impl_ || !impl_->child.process) return false;
    if (WaitForSingleObject(impl_->child.process.get(), 0) == WAIT_TIMEOUT) return true;
    stop();
    return false;
}

std::expected<void, std::string> KernelSupervisor::test_config(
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

std::expected<domain::KernelRunningInfo, std::string> KernelSupervisor::start(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    // The desktop command owns RuntimeLock across the IPC request. The service
    // dispatches one request at a time and must never wait on its caller's lock.
    if (is_running()) return std::unexpected("A core is already running");
    std::error_code ec;
    if (!std::filesystem::is_regular_file(core_exe, ec)) {
        return std::unexpected(std::format("mihomo core not found: {}", infra::wide_to_utf8(core_exe.wstring())));
    }
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create cclash data dir: {}", ec.message()));
    ensure_bundled_geodata_seeded(core_exe, data_dir);

    auto port = allocate_free_loopback_port();
    if (!port) return std::unexpected(port.error());
    for (auto listener : KernelConfigSummary::from_settings(settings).ports()) {
        if (listener && (listener == *port || infra::wait_for_local_port(listener, std::chrono::milliseconds(50)))) {
            return std::unexpected(std::format("Proxy port {} is already in use", listener));
        }
    }
    const std::string controller_addr = std::format("127.0.0.1:{}", *port);
    const std::string secret = generate_controller_secret();
    if (secret.empty()) return std::unexpected("Failed to generate Mihomo controller secret");

    const std::string runtime_yaml = synthesize_runtime_yaml(
        profile_yaml, settings, controller_addr, secret, extra_sources, primary_health_unusable);
    const auto runtime_yaml_path = data_dir / L"runtime.yaml";
    if (auto wr = cbase::write_text_file_atomic(runtime_yaml_path, runtime_yaml); !wr) {
        return std::unexpected(std::format("Write runtime.yaml: {}", wr.error()));
    }

    const auto log_path = data_dir / L"mihomo.log";
    auto api = KernelRpcClient::create(controller_addr, secret);
    if (!api) return std::unexpected(api.error());
    auto version = impl_->child.launch(
        core_exe, data_dir, runtime_yaml_path, log_path, *api, settings, std::chrono::seconds(8));
    if (!version) return std::unexpected(version.error());
    impl_->running = domain::KernelRunningInfo{
        *version, controller_addr, secret, GetProcessId(impl_->child.process.get()), runtime_yaml_path};
    return *impl_->running;
}

void KernelSupervisor::stop() {
    if (!impl_) return;
    impl_->child.stop();
    impl_->running.reset();
}

namespace {

std::atomic<uint64_t> g_canary_seq{1};

struct CanaryFiles {
    std::filesystem::path yaml_path;
    std::filesystem::path log_path;

    ~CanaryFiles() {
        std::error_code ec;
        std::filesystem::remove(yaml_path, ec);
        std::filesystem::remove(log_path, ec);
    }
};

} // namespace

CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path& requested_exe,
    const std::filesystem::path& data_dir,
    std::string_view primary_yaml,
    const domain::AppSettings& settings,
    CanaryContext context,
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

    auto core_exe = requested_exe;
    if (core_exe.empty()) {
        auto core = discover_existing_core(data_dir);
        if (!core) {
            report.failure_reason = "Cannot run preflight: mihomo.exe was not found or is invalid";
            return finish();
        }
        core_exe = core->path;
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

    const auto home = run_network_probes ? data_dir / "preflight" : data_dir;
    if (run_network_probes) {
        if (auto prepared = prepare_core_home(data_dir, home); !prepared) {
            report.failure_reason = prepared.error();
            return finish();
        }
    }
    const uint64_t seq = g_canary_seq.fetch_add(1, std::memory_order_relaxed);
    CanaryFiles guard;
    guard.yaml_path = home / std::format(L"canary_{}_{}.yaml", GetCurrentProcessId(), seq);
    guard.log_path = home / std::format(L"canary_{}_{}.log", GetCurrentProcessId(), seq);

    // Step 1: Full syntax check via mihomo -t on the exact target settings
    const std::string check_yaml = synthesize_runtime_yaml(
        primary_yaml, settings, "127.0.0.1:0", "canary-syntax", context.extra, context.primary_health_unusable);
    if (auto wr = cbase::write_text_file_atomic(guard.yaml_path, check_yaml); !wr) {
        report.failure_reason = std::format("Write canary YAML: {}", wr.error());
        return finish();
    }
    if (auto chk = KernelSupervisor::test_config(core_exe, home, guard.yaml_path); !chk) {
        report.failure_reason = chk.error();
        return finish();
    }
    report.syntax_ok = true;

    if (!run_network_probes) return finish();

    // Step 2: Allocate two isolated ephemeral loopback ports for shadow live probing
    auto mixed_port = allocate_free_loopback_port();
    auto ctrl_port = allocate_free_loopback_port();
    if (!mixed_port || !ctrl_port || *mixed_port == *ctrl_port) {
        report.failure_reason = "Failed to allocate isolated loopback ports for shadow canary";
        return finish();
    }

    domain::AppSettings shadow_settings = settings;
    shadow_settings.mixed_port = *mixed_port;
    shadow_settings.tun_enabled = false;
    shadow_settings.allow_lan = false;
    shadow_settings.socks_port_enabled = false;
    shadow_settings.http_port_enabled = false;

    const std::string shadow_ctrl = std::format("127.0.0.1:{}", *ctrl_port);
    const std::string shadow_secret = generate_controller_secret();
    if (shadow_secret.empty()) {
        report.failure_reason = "Failed to generate shadow controller secret";
        return finish();
    }
    const std::string shadow_yaml = synthesize_runtime_yaml(
        primary_yaml, shadow_settings, shadow_ctrl, shadow_secret, context.extra, context.primary_health_unusable);
    if (auto wr = cbase::write_text_file_atomic(guard.yaml_path, shadow_yaml); !wr) {
        report.failure_reason = std::format("Write shadow YAML: {}", wr.error());
        return finish();
    }

    auto api = KernelRpcClient::create(shadow_ctrl, shadow_secret);
    if (!api) {
        report.failure_reason = api.error();
        return finish();
    }
    MihomoProcess shadow;
    if (auto ready = shadow.launch(core_exe, home, guard.yaml_path, guard.log_path, *api, shadow_settings,
                                   std::chrono::milliseconds(2500)); !ready) {
        report.failure_reason = ready.error();
        return finish();
    }

    // Only the candidate's own routing decisions count. If a target set is
    // unreachable, compare against the same URLs on the current listener.
    enum class Reachability { Confirmed, Lost, Unknown };
    const auto compare = [&](std::array<std::string_view, 2> urls) {
        const auto reachable = [&](uint16_t port) {
            return std::ranges::any_of(urls, [&](auto url) { return probe_http_204_ok(url, port); });
        };
        if (reachable(*mixed_port)) return Reachability::Confirmed;
        if (context.current_port && reachable(*context.current_port)) return Reachability::Lost;
        return Reachability::Unknown;
    };
    auto remote = std::async(std::launch::async, compare, std::array<std::string_view, 2>{
        "https://cp.cloudflare.com/generate_204", "https://www.gstatic.com/generate_204"});
    const auto local = compare({"http://connect.rom.miui.com/generate_204", "http://wifi.vivo.com.cn/generate_204"});
    const auto external = remote.get();
    report.direct_ok = local == Reachability::Confirmed;
    report.proxy_ok = external == Reachability::Confirmed;
    if (local == Reachability::Lost || external == Reachability::Lost) {
        report.failure_reason = i18n::tr("新配置无法访问当前可用的检测地址，已保留原配置",
                                         "The new configuration lost access to a reachable check endpoint. Kept the current configuration.");
    } else if ((!report.direct_ok && !report.proxy_ok) ||
               (!context.current_port && settings.mode != domain::ProxyMode::Direct && !report.proxy_ok)) {
        report.failure_reason = i18n::tr("未能确认新配置的网络连接", "Could not confirm connectivity with the new configuration.");
    }
    return finish();
}

namespace {

infra::ServiceCoreCallbacks service_callbacks(KernelSupervisor& core_mgr) {
    infra::ServiceCoreCallbacks cbs;
    cbs.start_core = [&](const std::filesystem::path& exe, const std::filesystem::path& dir, std::string_view yaml,
                         const domain::AppSettings& st, std::span<const domain::SubscriptionSource> extra,
                         bool pri_bad) -> std::expected<domain::KernelRunningInfo, std::string> {
        if (auto valid = validate_service_profile(yaml, st.yaml_override); !valid) {
            return std::unexpected(valid.error());
        }
        return core_mgr.start(exe, runtime_config_path(dir, true).parent_path(), yaml, st, extra, pri_bad);
    };
    cbs.stop_core = [&]() { core_mgr.stop(); };
    cbs.is_core_running = [&]() { return core_mgr.is_running(); };
    return cbs;
}

} // namespace

std::expected<void, std::string> run_tun_service_ipc_server(std::shared_ptr<std::atomic<bool>> stop_flag) {
    KernelSupervisor core;
    return infra::run_service_ipc_server(std::move(stop_flag), service_callbacks(core));
}

std::expected<void, std::string> run_tun_service_ipc_server_on(
    std::string_view bind_addr, const std::filesystem::path& token_path, std::shared_ptr<std::atomic<bool>> stop_flag) {
    KernelSupervisor core;
    return infra::run_service_ipc_server_on(bind_addr, token_path, std::move(stop_flag), service_callbacks(core));
}

} // namespace cclash::engine
