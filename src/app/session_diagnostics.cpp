#include "session_impl.hpp"
#include "cclash/infra/os.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/favicon_cache.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/infra/net.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

void SessionController::Impl::ensure_websites_initialized_locked() {
    const auto targets = default_mainstream_websites();
    const bool zh = is_zh();
    if (vm.diag.websites.empty()) {
        vm.diag.websites.reserve(targets.size());
        for (const auto& t : targets) {
            vm.diag.websites.push_back(UiWebsiteProbeCard{
                t.id,
                zh ? t.name_zh : t.name_en,
                t.host,
                t.category,
                t.overseas,
                WebsiteProbeStatus::Untested,
                0u,
                0u,
            });
        }
        return;
    }
    for (auto& card : vm.diag.websites) {
        for (const auto& t : targets) {
            if (card.id == t.id) {
                card.name = zh ? t.name_zh : t.name_en;
                card.host = t.host;
                card.category = t.category;
                card.overseas = t.overseas;
                break;
            }
        }
    }
}

void SessionController::Impl::run_diagnostics_async() {
    std::uint64_t revision;
    {
        std::lock_guard lk(mu);
        if (vm.diag.running) return;
        revision = routing_revision;
        vm.diag.running = true;
        vm.diag.elapsed_ms = 0;
        vm.diag.overall_status = UiCheckStatus::Running;
        vm.diag.headline = std::string(tr("正在分层检测本机配置、网络与节点...", "Running layered network diagnostics..."));
        vm.diag.hops = {
            {std::string(tr("本机配置", "Local Config")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
            {std::string(tr("当前网络", "Network")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
            {std::string(tr("代理节点", "Proxy Nodes")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
        };
        vm.diag.repairs.clear();
        vm.diag.groups = {
            {std::string(tr("本机配置", "Local Config")), "...", false, {}},
            {std::string(tr("当前网络", "Network")), "...", false, {}},
            {std::string(tr("代理节点", "Proxy Nodes")), "...", false, {}},
        };
        last_repairs.clear();
        last_diag_report.reset();
    }
    schedule_ui_sync();

    pool.post([this, alive_tok = alive, revision]() {
        if (!alive_tok->load(std::memory_order_acquire)) return;
        DiagnosisInput input;
        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
            input.settings = settings;
            input.settings.mixed_port = vm.mixed_port;
            input.settings.mode = vm.proxy_mode;
            input.skip_os_proxy = options.isolated;
            if (host->target_platform() == TargetPlatform::Android) {
                input.tun_verified = vm.core_running && vm.tun_enabled;
            }
            input.zh = is_zh();
            if (const auto* info = running_info_locked()) {
                input.controller_addr = info->controller_addr;
                input.controller_secret = info->secret;
            }
            if (!vm.selected_group.empty()) input.primary_group = vm.selected_group;
            if (settings.active_profile_id) {
                for (const auto& p : profiles) {
                    if (p.id == *settings.active_profile_id) {
                        input.active_profile = p;
                        ProfileStore store(data_dir);
                        input.profile_yaml_path = store.profile_yaml_path(p.file_name);
                        break;
                    }
                }
            }
        }

        auto append_check_to_vm = [this, revision](const DiagnosisCheck& chk) {
            std::size_t gidx = 0;
            if (chk.layer == "network") gidx = 1;
            else if (chk.layer == "subscription") gidx = 2;

            UiDiagnosticCheck u;
            u.label = diag_check_label(chk.id, chk.title_key);
            u.detail = chk.detail;
            u.detail_mono = (chk.id == "core" || chk.id == "core_process" || chk.id == "mixed_port" ||
                             chk.id == "clock_skew" || chk.id == "dns" || chk.id == "dns_resolve" ||
                             chk.id == "direct_https");
            u.status = to_ui_check_status(chk.status);
            if (chk.status == CheckStatus::Fail) {
                u.badge_text = (chk.id == "current_node" && !chk.latency_ms)
                                   ? std::string(tr("超时", "Timeout"))
                                   : std::string(tr("异常", "Fail"));
            } else if (chk.status == CheckStatus::Warning) {
                u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                              : std::string(tr("警告", "Warn"));
            } else if (chk.status == CheckStatus::Skipped) {
                u.badge_text = "--";
            } else {
                u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                              : std::string(tr("正常", "OK"));
            }
            if (chk.id == "current_node") {
                u.region_code = classify_region(chk.detail);
            }

            {
                std::lock_guard lk(mu);
                if (revision != routing_revision) return;
                if (vm.diag.groups.size() == 3) {
                    vm.diag.groups[gidx].checks.push_back(std::move(u));
                    if (chk.status == CheckStatus::Fail) vm.diag.groups[gidx].is_error = true;
                }
            }
            schedule_ui_sync();
        };

        DiagnosisReport report = run_network_diagnosis_with_progress(input, append_check_to_vm);

        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
            project_diagnosis_report(vm.diag, report);
            last_repairs = report.repairs;
            last_diag_report = std::move(report);
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::hydrate_cached_favicons_locked() {
    if (options.isolated) return;
    const auto cache_dir = data_dir / "favicons";
    for (auto& card : vm.diag.websites) {
        if (card.favicon.valid()) continue;
        if (auto cached = load_cached_favicon(cache_dir, card.id)) {
            card.favicon = UiFaviconBitmap{
                cached->width,
                cached->height,
                cached->cache_hash,
                cached->dark_glyph,
                std::move(cached->bgra),
            };
        }
    }
}

void SessionController::Impl::ensure_website_favicons_async() {
    std::vector<WebsiteProbeTarget> missing;
    std::optional<uint16_t> proxy_port;
    const std::filesystem::path cache_dir = data_dir / "favicons";
    const bool persist = !options.isolated;
    {
        std::lock_guard lk(mu);
        ensure_websites_initialized_locked();
        hydrate_cached_favicons_locked();
        if (favicons_fetching) return;
        const auto all_targets = default_mainstream_websites();
        for (const auto& t : all_targets) {
            bool has_icon = false;
            for (const auto& card : vm.diag.websites) {
                if (card.id == t.id) {
                    has_icon = card.favicon.valid();
                    break;
                }
            }
            if (!has_icon) missing.push_back(t);
        }
        if (missing.empty()) return;
        favicons_fetching = true;
        if (running_info_locked() != nullptr) {
            proxy_port = vm.mixed_port;
        }
    }
    schedule_ui_sync();

    pool.post([this, alive_tok = alive, targets = std::move(missing), cache_dir, proxy_port, persist]() {
        if (!alive_tok->load(std::memory_order_acquire)) return;
        auto on_each = [this, alive_tok](const std::string& id, DecodedFavicon icon) {
            if (!alive_tok->load(std::memory_order_acquire) || !icon.valid()) return;
            {
                std::lock_guard lk(mu);
                for (auto& card : vm.diag.websites) {
                    if (card.id == id) {
                        card.favicon = UiFaviconBitmap{
                            icon.width,
                            icon.height,
                            icon.cache_hash,
                            icon.dark_glyph,
                            std::move(icon.bgra),
                        };
                        break;
                    }
                }
            }
            schedule_ui_sync();
        };
        fetch_favicons_batch(targets, cache_dir, proxy_port, persist, on_each, 4000u, 6u);
        if (!alive_tok->load(std::memory_order_acquire)) return;
        {
            std::lock_guard lk(mu);
            favicons_fetching = false;
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::probe_all_websites_async() {
    ensure_website_favicons_async();
    std::optional<uint16_t> proxy_port;
    std::uint64_t revision;
    std::vector<WebsiteProbeTarget> batch_targets;
    {
        std::lock_guard lk(mu);
        if (vm.diag.websites_running) return;
        revision = routing_revision;
        ensure_websites_initialized_locked();

        const auto all_targets = default_mainstream_websites();
        const auto cat = vm.diag.site_category;
        const std::string q = trim_copy(vm.diag.site_search);
        ankerl::unordered_dense::set<std::string> selected_ids;
        for (const auto& t : all_targets) {
            if (cat != WebsiteCategory::All && t.category != cat) continue;
            if (!q.empty()) {
                const bool hit = icontains(t.id, q) || icontains(t.name_zh, q) ||
                                 icontains(t.name_en, q) || icontains(t.host, q) ||
                                 icontains(website_category_label(t.category, true), q) ||
                                 icontains(website_category_label(t.category, false), q);
                if (!hit) continue;
            }
            batch_targets.push_back(t);
            selected_ids.insert(t.id);
        }
        if (batch_targets.empty()) return;

        vm.diag.websites_running = true;
        for (auto& card : vm.diag.websites) {
            if (!selected_ids.contains(card.id)) continue;
            card.status = WebsiteProbeStatus::Probing;
            card.latency_ms = 0;
            card.http_status = 0;
        }
        if (running_info_locked() != nullptr) {
            proxy_port = vm.mixed_port;
        }
    }
    schedule_ui_sync();

    pool.post([this, alive_tok = alive, revision, proxy_port, targets = std::move(batch_targets)]() {
        if (!alive_tok->load(std::memory_order_acquire)) return;
        auto on_each = [this, alive_tok, revision](const WebsiteProbeResult& res) {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            {
                std::lock_guard lk(mu);
                if (revision != routing_revision) return;
                for (auto& card : vm.diag.websites) {
                    if (card.id == res.id) {
                        card.status = res.status;
                        card.latency_ms = res.latency_ms;
                        card.http_status = res.http_status;
                        break;
                    }
                }
            }
            schedule_ui_sync();
        };
        (void)probe_websites_batch(targets, proxy_port, on_each, 4000u, 8u);
        if (!alive_tok->load(std::memory_order_acquire)) return;
        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
            vm.diag.websites_running = false;
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::probe_single_website_async(const std::string& id) {
    std::optional<WebsiteProbeTarget> found_target;
    for (const auto& t : default_mainstream_websites()) {
        if (t.id == id) {
            found_target = t;
            break;
        }
    }
    if (!found_target) return;

    std::optional<uint16_t> proxy_port;
    std::uint64_t revision;
    {
        std::lock_guard lk(mu);
        revision = routing_revision;
        ensure_websites_initialized_locked();
        for (auto& card : vm.diag.websites) {
            if (card.id == id) {
                if (card.status == WebsiteProbeStatus::Probing) return;
                card.status = WebsiteProbeStatus::Probing;
                card.latency_ms = 0;
                card.http_status = 0;
                break;
            }
        }
        if (running_info_locked() != nullptr) {
            proxy_port = vm.mixed_port;
        }
    }
    schedule_ui_sync();

    pool.post([this, alive_tok = alive, target = std::move(*found_target), proxy_port, revision]() {
        if (!alive_tok->load(std::memory_order_acquire)) return;
        const auto res = probe_single_website(target, proxy_port, 4000u);
        if (!alive_tok->load(std::memory_order_acquire)) return;
        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
            for (auto& card : vm.diag.websites) {
                if (card.id == res.id) {
                    card.status = res.status;
                    card.latency_ms = res.latency_ms;
                    card.http_status = res.http_status;
                    break;
                }
            }
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::run_repair_by_id(const std::string& id) {
    std::optional<RepairAction> action;
    {
        std::lock_guard lk(mu);
        try {
            const std::size_t idx = std::stoull(id);
            if (idx < last_repairs.size()) action = last_repairs[idx];
        } catch (...) {
        }
    }
    if (!action) return;

    switch (action->kind) {
        case RepairActionKind::StartCore:
            start_core_async();
            break;
        case RepairActionKind::RepairSystemProxy:
            core_tasks.post([this, alive_tok = alive] {
                if (!alive_tok->load() || options.isolated || !host->supports_system_proxy()) return;
                auto runtime_lock = lock_current_runtime();
                if (!runtime_lock) {
                    show_toast(runtime_lock.error(), true);
                    return;
                }
                std::uint16_t port;
                std::string bypass;
                bool enabled;
                {
                    std::lock_guard lk(mu);
                    port = vm.mixed_port;
                    bypass = settings.system_proxy_bypass;
                    enabled = settings.system_proxy_enabled;
                }
                auto result = runtime.set_proxy(enabled, port, bypass);
                if (!result) {
                    show_toast(result.error(), true);
                    return;
                }
                {
                    std::lock_guard lk(mu);
                    vm.system_proxy = enabled;
                    save_runtime_state_locked();
                }
                schedule_ui_sync();
                run_diagnostics_async();
            });
            break;
        case RepairActionKind::SwitchModeRule:
            set_proxy_mode(ProxyMode::Rule);
            break;
        case RepairActionKind::SwitchFastestNode:
            select_node(action->group, action->node);
            break;
        case RepairActionKind::UpdateActiveSubscription:
            update_profile_async(action->profile_id, false);
            break;
        case RepairActionKind::DisableProxyTemporarily:
            toggle_system_proxy(false);
            break;
    }
}

void SessionController::Impl::bind_diagnostics(WorkbenchCallbacks& cbs) {
    cbs.on_run_diagnostics = [this]() { run_diagnostics_async(); };
    cbs.on_run_repair = [this](std::string id) { run_repair_by_id(id); };
    cbs.on_diag_set_tab = [this](DiagnosticsTab tab) {
        bool auto_probe_sites = false;
        bool auto_run_link = false;
        bool ensure_icons = false;
        {
            std::lock_guard lk(mu);
            vm.diag.active_tab = tab;
            ensure_websites_initialized_locked();
            if (tab == DiagnosticsTab::Websites) {
                hydrate_cached_favicons_locked();
                ensure_icons = true;
                if (!vm.diag.websites_running) {
                    const bool all_untested = std::all_of(
                        vm.diag.websites.begin(), vm.diag.websites.end(),
                        [](const UiWebsiteProbeCard& c) {
                            return c.status == WebsiteProbeStatus::Untested;
                        });
                    auto_probe_sites = all_untested;
                }
            } else if (tab == DiagnosticsTab::Link && vm.diag.groups.empty() && !vm.diag.running) {
                auto_run_link = true;
            }
        }
        schedule_ui_sync();
        if (ensure_icons) ensure_website_favicons_async();
        if (auto_probe_sites) probe_all_websites_async();
        if (auto_run_link) run_diagnostics_async();
    };
    cbs.on_diag_set_site_category = [this](WebsiteCategory cat) {
        {
            std::lock_guard lk(mu);
            vm.diag.site_category = cat;
        }
        schedule_ui_sync();
    };
    cbs.on_diag_set_site_view_mode = [this](WebsiteViewMode mode) {
        {
            std::lock_guard lk(mu);
            vm.diag.site_view_mode = mode;
        }
        schedule_ui_sync();
    };
    cbs.on_diag_site_search_changed = [this](std::string query) {
        {
            std::lock_guard lk(mu);
            vm.diag.site_search = std::move(query);
        }
        schedule_ui_sync();
    };
    cbs.on_diag_probe_websites = [this]() { probe_all_websites_async(); };
    cbs.on_diag_probe_single_website = [this](std::string id) { probe_single_website_async(id); };
}

} // namespace cclash::app
