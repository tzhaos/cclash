#include "session_impl.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

namespace {

std::string infer_dns_protocol_tag(std::string_view addr, std::string_view explicit_tag) {
    const auto trimmed_tag = trim_sv(explicit_tag);
    if (!trimmed_tag.empty()) return std::string(trimmed_tag);
    const auto s = trim_sv(addr);
    if (istarts_with(s, "https://")) return "DoH";
    if (istarts_with(s, "tls://")) return "DoT";
    if (istarts_with(s, "quic://")) return "DoQ";
    return "UDP";
}

} // namespace

void SessionController::Impl::bind_dns(WorkbenchCallbacks& cbs) {
    cbs.on_dns_set_takeover = [this](bool enabled) {
        edit_config([enabled](KernelSettings& next) { next.dns.takeover_enabled = enabled; });
    };
    cbs.on_dns_set_enhanced_mode = [this](DnsEnhancedMode mode) {
        edit_config([mode](KernelSettings& next) { next.dns.enhanced_mode = mode; });
    };
    cbs.on_dns_set_respect_rules = [this](bool enabled) {
        edit_config([enabled](KernelSettings& next) { next.dns.respect_rules = enabled; });
    };
    cbs.on_dns_set_strategy = [this](DnsRoutingStrategy strategy) {
        edit_config([this, strategy](KernelSettings& next) {
            next.dns.strategy = strategy;
            std::vector<DnsProbeResult> cached;
            {
                std::lock_guard lk(mu);
                cached.reserve(dns_probe_cache.size());
                for (const auto& item : dns_probe_cache) cached.push_back(item.second);
            }
            if (!cached.empty()) apply_dns_strategy_selection(next.dns, cached);
        });
    };

    cbs.on_dns_run_probe = [this]() {
        std::vector<DnsUpstreamEntry> dom;
        std::vector<DnsUpstreamEntry> ov;
        std::optional<uint16_t> proxy_port;
        std::uint64_t revision;
        {
            std::lock_guard lk(mu);
            if (vm.dns_page.probing_all) return;
            vm.dns_page.probing_all = true;
            revision = routing_revision;
            for (auto& r : vm.dns_page.domestic) r.probing = true;
            for (auto& r : vm.dns_page.overseas) r.probing = true;
            dom = settings.dns.domestic_upstreams;
            ov = settings.dns.overseas_upstreams;
            if (vm.core_running && vm.mixed_port > 0) {
                proxy_port = vm.mixed_port;
            }
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, dom = std::move(dom), ov = std::move(ov), proxy_port, revision]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto dom_res = probe_dns_upstreams(dom, proxy_port);
            auto ov_res = probe_dns_upstreams(ov, proxy_port);

            std::vector<DnsProbeResult> all_res;
            all_res.reserve(dom_res.size() + ov_res.size());
            uint32_t best_dom_ms = 0;
            uint32_t best_ov_ms = 0;

            for (const auto& r : dom_res) {
                if (r.reachable && !r.polluted && (best_dom_ms == 0 || r.latency_ms < best_dom_ms)) {
                    best_dom_ms = r.latency_ms;
                }
                all_res.push_back(r);
            }
            for (const auto& r : ov_res) {
                if (r.reachable && !r.polluted && (best_ov_ms == 0 || r.latency_ms < best_ov_ms)) {
                    best_ov_ms = r.latency_ms;
                }
                all_res.push_back(r);
            }

            core_tasks.post([this, revision, results = std::move(all_res), best_dom_ms, best_ov_ms] {
                {
                    std::lock_guard lk(mu);
                    if (revision != routing_revision) return;
                    dns_probe_cache.clear();
                    for (const auto& result : results) dns_probe_cache.emplace(result.id, result);
                    vm.dns_page.probing_all = false;
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
                schedule_ui_sync();
                if (!best_dom_ms && !best_ov_ms) {
                    show_toast(std::string(tr("没有可用的 DNS 测速结果", "No successful DNS probes")), true);
                    return;
                }
                apply_edit([&](KernelSettings& next) { apply_dns_strategy_selection(next.dns, results); });
            });
        });
    };

    cbs.on_dns_toggle_upstream = [this](std::string id, bool enabled) {
        edit_config([id = std::move(id), enabled](KernelSettings& next) {
            auto& dns = next.dns;
            for (auto* entries : {&dns.domestic_upstreams, &dns.overseas_upstreams}) {
                const auto it = std::ranges::find(*entries, id, &DnsUpstreamEntry::id);
                if (it == entries->end()) continue;
                it->enabled = enabled;
                dns.strategy = DnsRoutingStrategy::Manual;
                return;
            }
        });
    };

    cbs.on_dns_add_upstream = [this](bool domestic, std::string name, std::string address, std::string protocol) {
        const auto clean = trim_copy(address);
        if (clean.empty()) return;
        const auto id = std::format("custom-{}-{}", domestic ? "cn" : "ov",
                                    std::chrono::steady_clock::now().time_since_epoch().count());
        const auto tag = infer_dns_protocol_tag(clean, protocol);
        edit_config([domestic, name = trim_copy(name), clean, tag, id](KernelSettings& next) {
            auto& entries = domestic ? next.dns.domestic_upstreams : next.dns.overseas_upstreams;
            if (std::ranges::any_of(entries, [&](const auto& entry) { return iequals(entry.address, clean); })) return;
            entries.push_back({id, name.empty() ? clean : name, clean, tag, domestic, true, false});
        });
    };
    cbs.on_dns_remove_upstream = [this](std::string id) {
        edit_config([id = std::move(id)](KernelSettings& next) {
            for (auto* entries : {&next.dns.domestic_upstreams, &next.dns.overseas_upstreams}) {
                std::erase_if(*entries, [&](const auto& entry) { return entry.id == id && !entry.builtin; });
            }
        });
    };
    cbs.on_dns_add_fakeip_filter = [this](std::string pattern) {
        edit_config([clean = trim_copy(pattern)](KernelSettings& next) {
            auto& filters = next.dns.fake_ip_filter;
            if (clean.empty() || std::ranges::any_of(filters, [&](const auto& item) { return iequals(item, clean); })) return;
            filters.push_back(clean);
        });
    };
    cbs.on_dns_remove_fakeip_filter = [this](std::string pattern) {
        edit_config([pattern = std::move(pattern)](KernelSettings& next) { std::erase(next.dns.fake_ip_filter, pattern); });
    };
    cbs.on_dns_reset_fakeip_filter = [this] {
        edit_config([](KernelSettings& next) { next.dns.fake_ip_filter = default_fake_ip_filters(); });
    };
}

} // namespace cclash::app
