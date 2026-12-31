#include "session_impl.hpp"

#include <algorithm>
#include <format>
#include <iterator>

#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/clash_importer.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/yaml_engine.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::ui;

namespace {

bool looks_like_url_or_deeplink(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    return istarts_with(s, "http://") || istarts_with(s, "https://") ||
           istarts_with(s, "clash://") || istarts_with(s, "mihomo://");
}

} // namespace

std::string SessionController::Impl::format_external_profile_meta(const DiscoveredExternalProfile& item, bool already_exists) {
    if (already_exists) {
        return std::string(tr("已存在", "Already exists"));
    }
    if (item.is_expired) {
        return std::format("{} {} · {}", item.node_count, tr("节点", "nodes"), tr("已过期", "Expired"));
    }
    if (item.is_exhausted) {
        return std::format("{} {} · {}", item.node_count, tr("节点", "nodes"), tr("流量已用尽", "Exhausted"));
    }
    return std::format("{} {}", item.node_count, tr("节点", "nodes"));
}

void SessionController::Impl::project_external_profiles_locked() {
    vm.external_profiles.clear();
    vm.external_profiles.reserve(discovered_external_cache.size());
    const auto defaults = compute_default_external_selection(discovered_external_cache);
    for (std::size_t i = 0; i < discovered_external_cache.size(); ++i) {
        const auto& item = discovered_external_cache[i];
        UiExternalProfileItem row;
        row.id = std::to_string(i);
        row.source_app = item.source_app;
        row.name = item.name;
        row.already_exists = item.already_exists;
        row.selected = (i < defaults.size()) ? defaults[i] : false;
        row.meta_text = format_external_profile_meta(item, item.already_exists);
        vm.external_profiles.push_back(std::move(row));
    }
}

void SessionController::Impl::refresh_external_profile_labels_locked() {
    for (std::size_t i = 0; i < vm.external_profiles.size() && i < discovered_external_cache.size(); ++i) {
        auto& row = vm.external_profiles[i];
        const auto& item = discovered_external_cache[i];
        row.meta_text = format_external_profile_meta(item, row.already_exists);
    }
}

bool SessionController::Impl::modify_profiles(std::function<bool(ProfileChange&)> edit) {
    AppSettings current;
    {
        std::lock_guard lk(mu);
        current = settings;
    }
    auto change = ProfileStore(data_dir).snapshot(current);
    if (!change) {
        show_toast(change.error(), true);
        return false;
    }
    const auto previous = change->profiles;
    if (!edit(*change)) return false;
    if (!apply_profile_change(std::move(*change), previous, current)) return false;
    if (current.webdav.enabled && current.webdav.auto_sync) monitors.notify_config_mutated();
    return true;
}

void SessionController::Impl::import_profiles_async(std::vector<ProfileDraft> drafts, std::size_t preferred) {
    core_tasks.post([this, alive_tok = alive, drafts = std::move(drafts), preferred]() mutable {
        if (!alive_tok->load()) return;
        const auto name = drafts[preferred].entry.name;
        const auto id = drafts[preferred].entry.id;
        bool activate = false;
        const auto committed = modify_profiles([&](ProfileChange& change) {
            activate = !change.settings.active_profile_id;
            if (activate) change.settings.active_profile_id = id;
            if (host->target_platform() == TargetPlatform::Windows) change.settings.onboarding_completed = true;
            for (auto& draft : drafts) change.append(std::move(draft));
            return true;
        });
        if (!committed) return;
        {
            std::lock_guard lk(mu);
            onboarding_imported_name = name;
            if (host->target_platform() == TargetPlatform::Windows) onboarding_step = 0;
            if (vm.modal.kind == UiModalKind::ImportProfile) vm.modal = {};
            for (auto& item : discovered_external_cache) {
                if (item.already_exists) continue;
                item.already_exists = std::ranges::any_of(profiles, [&](const ProfileEntry& p) {
                    return item.url ? p.url == item.url : !p.url && p.name == item.name;
                });
            }
            project_external_profiles_locked();
            rebuild_vm_static_locked();
        }
        show_toast(drafts.size() == 1 ? std::format("{}{}", tr("已导入订阅：", "Imported profile: "), name)
                                     : std::format("{}{}", tr("已导入订阅数：", "Imported profiles: "), drafts.size()));
        if (activate && runtime.exited()) start_core();
    });
}

void SessionController::Impl::import_profile_async(std::string_view input, const std::string& name_override) {
    auto trimmed = trim_copy(input);
    if (trimmed.empty()) return;
    {
        std::lock_guard lk(mu);
        if (!pending_imports.insert(trimmed).second) return;
    }
    pool.post([this, alive_tok = alive, trimmed = std::move(trimmed), name_override]() mutable {
        if (!alive_tok->load()) return;
        import_profile(trimmed, name_override);
        core_tasks.post([this, alive_tok, key = std::move(trimmed)] {
            if (!alive_tok->load()) return;
            std::lock_guard lk(mu);
            pending_imports.erase(key);
        });
    });
}

void SessionController::Impl::import_profile(const std::string& trimmed, const std::string& name_override) {
    auto name = trim_copy(name_override);
    std::vector<ProfileDraft> drafts;
    if (looks_like_url_or_deeplink(trimmed)) {
        std::string url = trimmed;
        if (auto dl = parse_clash_deep_link(trimmed)) {
            url = std::move(dl->second);
            if (name.empty() && dl->first) name = trim_copy(*dl->first);
        }
        AppSettings current;
        std::optional<std::filesystem::path> exe;
        {
            std::lock_guard lk(mu);
            current = settings;
            exe = core_exe;
        }
        auto draft = fetch_remote_profile(url, data_dir, exe, current);
        if (!draft) {
            show_toast(draft.error(), true, 4500);
            return;
        }
        if (!name.empty()) draft->entry.name = std::move(name);
        drafts.push_back(std::move(*draft));
    } else {
        auto converted = try_convert_uri_subscription_to_yaml(trimmed);
        auto yaml = converted ? std::move(*converted) : trimmed;
        if (auto valid = validate_clash_yaml(yaml); !valid) {
            show_toast(valid.error(), true, 4500);
            return;
        }
        if (name.empty()) name = converted ? tr("节点订阅", "Imported Nodes") : tr("本地配置", "Local Profile");
        drafts.push_back(prepare_profile(std::move(name), std::nullopt, std::move(yaml)));
    }
    import_profiles_async(std::move(drafts));
}

void SessionController::Impl::update_profile_async(const std::string& id, bool silent_scheduled) {
    refresh_profiles_async({id}, silent_scheduled, false);
}

void SessionController::Impl::refresh_profiles_async(std::vector<std::string> ids, bool scheduled, bool batch) {
    std::vector<ProfileEntry> targets;
    AppSettings current;
    std::optional<std::filesystem::path> exe;
    {
        std::lock_guard lk(mu);
        if ((batch && vm.refreshing_all_profiles) || (scheduled && !settings.auto_update_subscriptions)) return;
        for (const auto& p : profiles) {
            if (!p.url || (!batch && !std::ranges::contains(ids, p.id))) continue;
            if (scheduled && p.fusion_role == SubscriptionFusionRole::Excluded) continue;
            if (std::ranges::contains(vm.refreshing_profile_ids, p.id)) continue;
            targets.push_back(p);
            vm.refreshing_profile_ids.push_back(p.id);
            if (settings.active_profile_id == p.id) vm.refreshing_profile = true;
        }
        if (targets.empty()) return;
        if (batch) vm.refreshing_all_profiles = true;
        current = settings;
        exe = core_exe;
    }
    schedule_ui_sync();
    pool.post([this, alive_tok = alive, targets = std::move(targets), current = std::move(current), exe,
               scheduled, batch]() mutable {
        std::vector<std::pair<std::size_t, ProfileDraft>> results;
        std::string error;
        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (!alive_tok->load()) return;
            const auto& source = targets[i];
            auto fetched = fetch_remote_profile(*source.url, data_dir, exe, current, source.userinfo);
            if (fetched) results.emplace_back(i, std::move(*fetched));
            else error = fetched.error();
        }
        core_tasks.post([this, alive_tok, targets = std::move(targets), results = std::move(results),
                         error = std::move(error), scheduled, batch]() mutable {
            if (!alive_tok->load()) return;
            std::size_t count = 0;
            const auto committed = !results.empty() && modify_profiles([&](ProfileChange& change) {
                if (scheduled && !change.settings.auto_update_subscriptions) return false;
                for (auto& [index, draft] : results) {
                    const auto& source = targets[index];
                    if (change.replace(source, std::move(draft))) ++count;
                }
                return count > 0;
            });
            {
                std::lock_guard lk(mu);
                if (batch) vm.refreshing_all_profiles = false;
                for (const auto& p : targets) std::erase(vm.refreshing_profile_ids, p.id);
                vm.refreshing_profile = settings.active_profile_id &&
                    std::ranges::contains(vm.refreshing_profile_ids, *settings.active_profile_id);
            }
            schedule_ui_sync();
            if (scheduled) return;
            if (committed && batch) {
                show_toast(std::format("{}{}/{}", tr("已更新订阅：", "Updated profiles: "), count, targets.size()),
                           count != targets.size());
            } else if (committed) {
                show_toast(std::format("{}{}", tr("已更新订阅：", "Updated profile: "), targets.front().name));
            } else if (!error.empty()) {
                show_toast(std::move(error), true, 4500);
            }
        });
    });
}

void SessionController::Impl::activate_profile(std::string id) {
    monitors.reset_failover_history();
    hot_reload_core_async(ReloadMode::CheckOrStart, ProfileActivation{std::move(id), {}, {}});
}

bool SessionController::Impl::import_selected_external_profiles_async(bool silent_if_none) {
    std::vector<DiscoveredExternalProfile> selected;
    {
        std::lock_guard lk(mu);
        for (std::size_t i = 0; i < vm.external_profiles.size() && i < discovered_external_cache.size(); ++i) {
            auto& row = vm.external_profiles[i];
            if (!row.selected || row.already_exists) continue;
            row.selected = false;
            selected.push_back(discovered_external_cache[i]);
        }
    }
    if (selected.empty()) {
        if (!silent_if_none) show_toast(std::string(tr("请先选择要导入的订阅", "Select at least one profile to import")));
        return false;
    }
    pool.post([this, alive_tok = alive, selected = std::move(selected)]() mutable {
        if (!alive_tok->load()) return;
        std::vector<ProfileDraft> drafts;
        std::size_t preferred = 0;
        for (auto& item : selected) {
            if (item.is_active_in_source && !item.is_unusable()) preferred = drafts.size();
            drafts.push_back(prepare_profile(std::move(item.name), std::move(item.url), std::move(item.yaml_content),
                                             item.userinfo, item.update_interval_hours));
        }
        import_profiles_async(std::move(drafts), preferred);
    });
    return true;
}

void SessionController::Impl::finish_onboarding() {
    {
        std::lock_guard lk(mu);
        settings.onboarding_completed = true;
        onboarding_step = 0;
        persist_settings_locked(false);
        rebuild_vm_static_locked();
    }
    schedule_ui_sync();
}

void SessionController::Impl::bind_onboarding(WorkbenchCallbacks& cbs) {
    cbs.on_set_onboarding_step = [this](std::uint8_t step) {
        {
            std::lock_guard lk(mu);
            onboarding_step = std::min<std::uint8_t>(step, 2u);
            vm.onboarding_step = onboarding_step;
        }
        schedule_ui_sync();
    };

    cbs.on_onboarding_next_or_finish = [this]() {
        bool should_auto_import_ext = false;
        bool done = false;
        {
            std::lock_guard lk(mu);
            if (onboarding_step == 1u) {
                should_auto_import_ext = std::any_of(
                    vm.external_profiles.begin(),
                    vm.external_profiles.end(),
                    [](const UiExternalProfileItem& row) { return row.selected && !row.already_exists; });
            }
            if (onboarding_step < 2u) {
                ++onboarding_step;
                vm.onboarding_step = onboarding_step;
            } else {
                done = true;
            }
        }
        if (should_auto_import_ext) {
            (void)import_selected_external_profiles_async(true);
        }
        if (done) finish_onboarding();
        else schedule_ui_sync();
    };

    cbs.on_skip_onboarding_all = [this]() { finish_onboarding(); };

    cbs.on_reopen_onboarding = [this]() {
        {
            std::lock_guard lk(mu);
            settings.onboarding_completed = false;
            onboarding_step = 0;
            rebuild_vm_static_locked();
        }
        schedule_ui_sync();
    };
}

void SessionController::Impl::bind_profiles(WorkbenchCallbacks& cbs) {
    cbs.on_import_profile = [this](std::string url, std::string name) {
        if (!trim_sv(url).empty()) import_profile_async(url, name);
    };

    cbs.on_import_local_file = [this]() {
        if (!bridge.open_file_dialog) return;
        auto paths = bridge.open_file_dialog(
            tr("选择 Clash YAML 配置文件", "Select Clash YAML Profile"),
            "YAML (*.yaml;*.yml)",
            "*.yaml;*.yml");
        if (paths.empty()) return;
        std::filesystem::path src = cbase::path_from_utf8(paths.front());
        pool.post([this, alive_tok = alive, src]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto yaml = cbase::read_text_file(src);
            if (!yaml) {
                show_toast(yaml.error(), true, 4500);
                return;
            }
            on_local_yaml_imported(cbase::path_to_utf8(src.stem()), *yaml);
        });
    };

    cbs.on_set_import_tab = [this](std::uint8_t tab) {
        {
            std::lock_guard lk(mu);
            vm.import_tab = tab;
        }
        schedule_ui_sync();
    };

    cbs.on_consent_scan_external_clash = [this]() {
        std::vector<ProfileEntry> existing;
        {
            std::lock_guard lk(mu);
            vm.external_scan_consented = true;
            vm.external_scan_busy = true;
            existing = profiles;
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, existing = std::move(existing)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto found = scan_default_external_clash_clients(existing);
            {
                std::lock_guard lk(mu);
                discovered_external_cache = std::move(found);
                project_external_profiles_locked();
                vm.external_scan_busy = false;
            }
            schedule_ui_sync();
        });
    };

    cbs.on_pick_external_clash_dir = [this]() {
        if (!bridge.open_directory_dialog) {
            show_toast(std::string(tr("当前环境不支持目录选择器", "Directory picker is unavailable")), true);
            return;
        }
        auto chosen = bridge.open_directory_dialog(
            tr("选择 Clash 配置目录", "Select Clash Config Folder"));
        if (!chosen || trim_sv(*chosen).empty()) return;

        std::vector<ProfileEntry> existing;
        {
            std::lock_guard lk(mu);
            vm.external_scan_consented = true;
            vm.external_scan_busy = true;
            existing = profiles;
        }
        schedule_ui_sync();

        const std::filesystem::path dir = cbase::path_from_utf8(*chosen);
        pool.post([this, alive_tok = alive, dir, existing = std::move(existing)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto found = scan_external_clash_directory(dir, existing);
            {
                std::lock_guard lk(mu);
                discovered_external_cache = std::move(found);
                project_external_profiles_locked();
                vm.external_scan_busy = false;
            }
            schedule_ui_sync();
        });
    };

    cbs.on_toggle_external_profile_select = [this](std::string id, bool selected) {
        {
            std::lock_guard lk(mu);
            for (auto& row : vm.external_profiles) {
                if (row.id == id && !row.already_exists) {
                    row.selected = selected;
                    break;
                }
            }
        }
        schedule_ui_sync();
    };

    cbs.on_confirm_import_external_profiles = [this]() {
        (void)import_selected_external_profiles_async(false);
    };

    cbs.on_edit_profile = [this](std::string id, std::string url, std::string name) {
        name = trim_copy(name);
        url = trim_copy(url);
        if (name.empty()) {
            show_toast(std::string(tr("订阅名称不能为空", "Profile name cannot be empty")), true);
            return;
        }
        ProfileEntry source;
        AppSettings current;
        std::optional<std::filesystem::path> exe;
        {
            std::lock_guard lk(mu);
            const auto it = std::ranges::find(profiles, id, &ProfileEntry::id);
            if (it == profiles.end()) return;
            source = *it;
            current = settings;
            exe = core_exe;
        }
        pool.post([this, alive_tok = alive, source = std::move(source), name = std::move(name),
                   url = std::move(url), current = std::move(current), exe]() mutable {
            if (!alive_tok->load()) return;
            std::optional<ProfileDraft> draft;
            if (!url.empty() && (source.url != url || source.health.is_url_dead())) {
                auto fetched = fetch_remote_profile(url, data_dir, exe, current);
                if (!fetched) {
                    show_toast(fetched.error(), true, 4500);
                    return;
                }
                draft = std::move(*fetched);
            }
            core_tasks.post([this, alive_tok, source = std::move(source), name = std::move(name),
                             draft = std::move(draft)]() mutable {
                if (!alive_tok->load()) return;
                const bool changed = modify_profiles([&](ProfileChange& change) {
                    auto it = std::ranges::find(change.profiles, source.id, &ProfileEntry::id);
                    if (it == change.profiles.end() || it->url != source.url || it->name != source.name) return false;
                    if (draft) change.replace(*it, std::move(*draft));
                    it->name = std::move(name);
                    return true;
                });
                if (changed) monitors.reset_failover_history();
            });
        });
    };

    cbs.on_activate_profile = [this](std::string id) { activate_profile(std::move(id)); };
    cbs.on_update_profile = [this](std::string id) { update_profile_async(id, false); };
    cbs.on_update_all_profiles = [this] { refresh_profiles_async({}, false, true); };

    cbs.on_delete_profile = [this](std::string id) {
        core_tasks.post([this, alive_tok = alive, id = std::move(id)] {
            if (!alive_tok->load()) return;
            modify_profiles([&](ProfileChange& change) {
                const auto it = std::ranges::find(change.profiles, id, &ProfileEntry::id);
                if (it == change.profiles.end()) return false;
                change.erase(static_cast<std::size_t>(it - change.profiles.begin()));
                if (change.settings.active_profile_id == id) {
                    change.settings.active_profile_id = change.profiles.empty()
                        ? std::nullopt : std::optional(change.profiles.front().id);
                }
                return true;
            });
        });
    };

    cbs.on_reorder_profile = [this](std::string id, int delta) {
        core_tasks.post([this, alive_tok = alive, id = std::move(id), delta] {
            if (!alive_tok->load()) return;
            modify_profiles([&](ProfileChange& change) {
                const auto it = std::ranges::find(change.profiles, id, &ProfileEntry::id);
                if (it == change.profiles.end()) return false;
                const auto from = it - change.profiles.begin();
                const auto target = from + delta;
                if (target < 0 || target >= std::ssize(change.profiles)) return false;
                std::iter_swap(it, change.profiles.begin() + target);
                std::iter_swap(change.yaml.begin() + from, change.yaml.begin() + target);
                return true;
            });
        });
    };

    cbs.on_export_profile_yaml = [this](std::string id) {
        if (!bridge.save_file_dialog) return;
        std::string yaml;
        std::string default_name = "profile.yaml";
        std::optional<std::string> err;
        {
            std::lock_guard lk(mu);
            ProfileStore store(data_dir);
            auto y = store.read_yaml(id);
            if (!y) {
                err = y.error();
            } else {
                yaml = std::move(*y);
                for (const auto& p : profiles) {
                    if (p.id == id && !p.name.empty()) {
                        default_name = p.name + ".yaml";
                        break;
                    }
                }
            }
        }
        if (err) {
            show_toast(*err, true);
            return;
        }
        auto dest = bridge.save_file_dialog(
            tr("导出 YAML 配置", "Export YAML Profile"),
            default_name, "yaml", "YAML (*.yaml)", "*.yaml");
        if (!dest) return;
        if (auto w = cbase::write_text_file_atomic(cbase::path_from_utf8(*dest), yaml); !w) {
            show_toast(w.error(), true);
            return;
        }
        show_toast(std::string(tr("已导出 YAML", "Exported YAML")), false);
    };

    cbs.on_set_multi_sub_enabled = [this](bool enabled) {
        edit_config([enabled](KernelSettings& next) { next.multi_sub_fusion_enabled = enabled; },
                    ReloadMode::CheckIfRunning);
    };

    cbs.on_set_profile_fusion_role = [this](std::string id, SubscriptionFusionRole role) {
        core_tasks.post([this, alive_tok = alive, id = std::move(id), role] {
            if (!alive_tok->load()) return;
            modify_profiles([&](ProfileChange& change) {
                const auto it = std::ranges::find(change.profiles, id, &ProfileEntry::id);
                if (it == change.profiles.end() || it->fusion_role == role) return false;
                it->fusion_role = role;
                return true;
            });
        });
    };
}

void SessionController::Impl::on_local_yaml_imported(std::string_view name, std::string_view yaml_raw) {
    pool.post([this, alive_tok = alive, name = trim_copy(name), yaml = std::string(yaml_raw)]() mutable {
        if (!alive_tok->load()) return;
        if (auto converted = try_convert_uri_subscription_to_yaml(yaml)) yaml = std::move(*converted);
        if (auto valid = validate_clash_yaml(yaml); !valid) {
            show_toast(valid.error(), true, 4500);
            return;
        }
        if (name.empty()) name = tr("本地配置", "Local Profile");
        std::vector<ProfileDraft> drafts;
        drafts.push_back(prepare_profile(std::move(name), std::nullopt, std::move(yaml)));
        import_profiles_async(std::move(drafts));
    });
}

} // namespace cclash::app
