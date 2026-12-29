#include "cclash/ui/tray_host.hpp"
#include "cclash/domain/text.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <utility>

#include "cbase/tray.hpp"

namespace cclash::ui {

namespace {

constexpr uint32_t kCmdOpen = 1001;
constexpr uint32_t kCmdSysProxy = 1002;
constexpr uint32_t kCmdTun = 1003;
constexpr uint32_t kCmdModeRule = 1010;
constexpr uint32_t kCmdModeGlobal = 1011;
constexpr uint32_t kCmdModeDirect = 1012;
constexpr uint32_t kCmdQuit = 1099;
constexpr uint32_t kCmdQuickNodeBase = 2000;
constexpr uint32_t kRadioGroupMode = 1;
constexpr std::size_t kMaxQuickNodes = 20;

constexpr std::array<cbase::TrayIconSlot, 4> kTrayIconSlots = {{
    {static_cast<uint32_t>(domain::TrayMode::Idle), 2},
    {static_cast<uint32_t>(domain::TrayMode::SystemProxy), 3},
    {static_cast<uint32_t>(domain::TrayMode::Tun), 4},
    {static_cast<uint32_t>(domain::TrayMode::Dual), 5},
}};

std::vector<cbase::TrayMenuItem> build_tray_menu(const TrayStateSnapshot& snap) {
    using Item = cbase::TrayMenuItem;
    const bool zh = snap.is_zh;
    std::vector<Item> items;
    items.reserve(12);

    items.push_back(Item::action(kCmdOpen, zh ? "打开 cclash" : "Open cclash", true));
    items.push_back(Item::separator());
    items.push_back(Item::check(kCmdSysProxy, zh ? "系统代理" : "System Proxy", snap.system_proxy));
    items.push_back(Item::check(kCmdTun, "TUN", snap.tun_enabled));
    items.push_back(Item::separator());
    items.push_back(Item::radio(
        kCmdModeRule, zh ? "规则" : "Rule", kRadioGroupMode, snap.proxy_mode == domain::ProxyMode::Rule));
    items.push_back(Item::radio(
        kCmdModeGlobal, zh ? "全局" : "Global", kRadioGroupMode, snap.proxy_mode == domain::ProxyMode::Global));
    items.push_back(Item::radio(
        kCmdModeDirect, zh ? "直连" : "Direct", kRadioGroupMode, snap.proxy_mode == domain::ProxyMode::Direct));

    std::vector<Item> node_items;
    const std::size_t count = std::min(snap.quick_nodes.size(), kMaxQuickNodes);
    if (count == 0) {
        node_items.push_back(Item::action(0, zh ? "暂无节点" : "No Nodes", false, false));
    } else {
        node_items.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& n = snap.quick_nodes[i];
            const std::string raw_label = n.label.empty() ? n.node_name : n.label;
            node_items.push_back(Item::check(
                kCmdQuickNodeBase + static_cast<uint32_t>(i),
                domain::normalize_china_display_name(raw_label),
                n.active));
        }
    }
    items.push_back(Item::separator());
    items.push_back(Item::submenu(zh ? "快捷节点" : "Quick Nodes", std::move(node_items)));
    items.push_back(Item::separator());
    items.push_back(Item::action(kCmdQuit, zh ? "退出" : "Quit"));
    return items;
}

} // namespace

void hide_hwnd(void* hwnd) noexcept {
    cbase::hide_native_window(hwnd);
}

void show_and_focus_hwnd(void* hwnd) noexcept {
    cbase::show_and_focus_native_window(hwnd);
}

struct TrayHost::Impl {
    cbase::TrayHost host;
    void* main_hwnd = nullptr;
    std::mutex mu;
    TrayCallbacks callbacks;
    TrayStateSnapshot state;
};

TrayHost::TrayHost() : impl_(std::make_unique<Impl>()) {}
TrayHost::~TrayHost() { stop(); }
TrayHost::TrayHost(TrayHost&&) noexcept = default;
TrayHost& TrayHost::operator=(TrayHost&&) noexcept = default;

bool TrayHost::start(void* main_hwnd, TrayCallbacks callbacks, TrayStateSnapshot initial_state) {
    if (!impl_) impl_ = std::make_unique<Impl>();
    impl_->main_hwnd = main_hwnd;
    {
        std::lock_guard lock(impl_->mu);
        impl_->callbacks = std::move(callbacks);
        impl_->state = initial_state;
    }

    cbase::TrayCallbacks c_cbs;
    c_cbs.on_activate = [self = impl_.get()]() {
        std::function<void()> cb;
        void* hwnd = self->main_hwnd;
        {
            std::lock_guard lock(self->mu);
            cb = self->callbacks.on_show_main_window;
        }
        if (cb) cb();
        else cbase::show_and_focus_native_window(hwnd);
    };
    c_cbs.on_system_resume = [self = impl_.get()]() {
        std::function<void()> cb;
        {
            std::lock_guard lock(self->mu);
            cb = self->callbacks.on_system_resume;
        }
        if (cb) cb();
    };
    c_cbs.on_command = [self = impl_.get()](uint32_t cmd) {
        TrayCallbacks cbs;
        TrayStateSnapshot snap;
        void* hwnd = self->main_hwnd;
        {
            std::lock_guard lock(self->mu);
            cbs = self->callbacks;
            snap = self->state;
        }
        if (cmd == kCmdOpen) {
            if (cbs.on_show_main_window) cbs.on_show_main_window();
            else cbase::show_and_focus_native_window(hwnd);
        } else if (cmd == kCmdSysProxy && cbs.on_toggle_system_proxy) {
            cbs.on_toggle_system_proxy(!snap.system_proxy);
        } else if (cmd == kCmdTun && cbs.on_toggle_tun) {
            cbs.on_toggle_tun(!snap.tun_enabled);
        } else if (cmd == kCmdModeRule && cbs.on_set_proxy_mode) {
            cbs.on_set_proxy_mode(domain::ProxyMode::Rule);
        } else if (cmd == kCmdModeGlobal && cbs.on_set_proxy_mode) {
            cbs.on_set_proxy_mode(domain::ProxyMode::Global);
        } else if (cmd == kCmdModeDirect && cbs.on_set_proxy_mode) {
            cbs.on_set_proxy_mode(domain::ProxyMode::Direct);
        } else if (cmd == kCmdQuit && cbs.on_quit) {
            cbs.on_quit();
        } else if (cmd >= kCmdQuickNodeBase) {
            const std::size_t idx = cmd - kCmdQuickNodeBase;
            if (idx < snap.quick_nodes.size() && cbs.on_select_quick_node) {
                cbs.on_select_quick_node(snap.quick_nodes[idx].group_name, snap.quick_nodes[idx].node_name);
            }
        }
    };

    return impl_->host.start(
        main_hwnd,
        kTrayIconSlots,
        std::move(c_cbs),
        static_cast<uint32_t>(initial_state.mode),
        initial_state.tooltip.empty() ? std::string("cclash") : initial_state.tooltip,
        build_tray_menu(initial_state));
}

void TrayHost::update_state(TrayStateSnapshot state) {
    if (!impl_) return;
    std::vector<cbase::TrayMenuItem> menu = build_tray_menu(state);
    std::string tip = state.tooltip.empty() ? std::string("cclash") : state.tooltip;
    const uint32_t slot = static_cast<uint32_t>(state.mode);
    {
        std::lock_guard lock(impl_->mu);
        impl_->state = std::move(state);
    }
    impl_->host.update(slot, std::move(tip), std::move(menu));
}

void TrayHost::notify_alert(std::string_view title, std::string_view message, bool is_error) {
    if (!impl_) return;
    impl_->host.notify_balloon(
        title.empty() ? std::string_view{"cclash"} : title,
        message,
        is_error ? cbase::TrayBalloonLevel::Error : cbase::TrayBalloonLevel::Warning);
}

void TrayHost::stop() {
    if (impl_) impl_->host.stop();
}

bool TrayHost::is_running() const noexcept {
    return impl_ && impl_->host.is_running();
}

} // namespace cclash::ui
