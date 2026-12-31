#include "session_impl.hpp"

#include <algorithm>
#include <format>

#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

namespace {

std::string history_error(std::string_view problem) {
    return std::format("{} · {}", tr("操作已完成，未能保存本机快照", "Operation completed, but local snapshot failed"), problem);
}

bool same_webdav_version(const WebDavConfig& a, const WebDavConfig& b) {
    return a.enabled == b.enabled && a.url == b.url && a.username == b.username &&
           a.password_encrypted == b.password_encrypted && a.sync_profiles == b.sync_profiles &&
           a.sync_rules == b.sync_rules && a.sync_dns == b.sync_dns && a.sync_local_settings == b.sync_local_settings &&
           a.last_synced_unix == b.last_synced_unix && a.last_synced_sha256 == b.last_synced_sha256 &&
           a.last_synced_etag == b.last_synced_etag && a.last_local_sha256 == b.last_local_sha256;
}

std::expected<ProfileChange, std::string> read_sync_source(const MonitorSnapshot& before, bool include_profiles = true) {
    if (!include_profiles) return ProfileChange{before.settings, {}, {}};
    auto source = ProfileStore(before.data_dir).snapshot(before.settings);
    if (!source) return std::unexpected(source.error());
    if (source->profiles != before.profiles) {
        return std::unexpected(std::string(tr("订阅已更改，请重新同步", "Profiles changed. Sync again.")));
    }
    return source;
}

} // namespace

std::optional<MonitorSnapshot> SessionController::Impl::begin_sync() {
    std::lock_guard lk(mu);
    if (vm.sync_page.busy || shutting_down.load()) return std::nullopt;
    vm.sync_page.busy = true;
    return monitor_snapshot_locked();
}

void SessionController::Impl::finish_sync(std::string message, bool error) {
    {
        std::lock_guard lk(mu);
        vm.sync_page.busy = false;
        refresh_sync_snapshots_locked();
        project_sync_page(vm, settings.webdav, sync_snapshots_cache);
    }
    schedule_ui_sync();
    if (!message.empty()) show_toast(std::move(message), error);
}

void SessionController::Impl::restore_archive_async(
    std::vector<std::uint8_t> bytes, bool manual_backup,
    std::optional<WebDavRemoteMeta> remote, MonitorSnapshot before, std::string message) {
    pool.post([this, alive_tok = alive, bytes = std::move(bytes), manual_backup, remote = std::move(remote),
               before = std::move(before), message = std::move(message)]() mutable {
        if (!alive_tok->load()) return;
        const auto scope = manual_backup ? ArchiveScope::Manual : ArchiveScope::Selective;
        auto change = prepare_profile_archive(before.data_dir, bytes, before.settings, scope);
        if (!change) return finish_sync(change.error(), true);
        std::vector<uint8_t> snapshot;
        if (remote) {
            auto digest = webdav_local_sha256(*change);
            if (!digest) return finish_sync(digest.error(), true);
            remote->set_baseline(change->settings.webdav, std::move(*digest));
            if (!remote->includes_selected_items) {
                message = tr("已拉取云端已有内容，其余内容请手动上传",
                             "Pulled available items. Upload manually to include missing items.");
            }
            // Only retain the selected settings and profiles. A downloaded ZIP may contain private fields.
            auto sanitized = build_webdav_snapshot(*change, *remote, bytes);
            if (!sanitized) return finish_sync(sanitized.error(), true);
            snapshot = std::move(*sanitized);
        }
        const auto backup = before.data_dir / "backups" / "pre-webdav-pull.zip";
        if (auto saved = export_backup_zip(before.data_dir, backup); !saved) return finish_sync(saved.error(), true);
        core_tasks.post([this, alive_tok, before = std::move(before), change = std::move(*change),
                         remote = std::move(remote), snapshot = std::move(snapshot), message = std::move(message)]() mutable {
            if (!alive_tok->load()) return;
            const auto restored = change.settings;
            if (!apply_profile_change(std::move(change), before.profiles, before.settings)) return finish_sync();
            monitors.reset_failover_history();
            if (bridge.apply_theme && bridge.post_to_ui &&
                (restored.theme_preset != before.settings.theme_preset ||
                 restored.appearance_mode != before.settings.appearance_mode)) {
                bridge.post_to_ui([this, alive_tok] {
                    if (!alive_tok->load()) return;
                    std::unique_lock lk(mu);
                    const auto preset = effective_theme_preset_locked();
                    const auto mode = settings.appearance_mode;
                    lk.unlock();
                    bridge.apply_theme(preset, mode);
                });
            }
            if (remote) {
                auto recorded = record_sync_snapshot(data_dir, remote->device_name.empty() ? "WebDAV" : remote->device_name,
                                                     true, restored, remote->profile_count, snapshot, is_zh());
                if (!recorded) return finish_sync(history_error(recorded.error()), true);
            }
            finish_sync(std::move(message));
        });
    });
}

void SessionController::Impl::sync_webdav_async(WebDavOperation operation, bool automatic) {
    auto snapshot = begin_sync();
    if (!snapshot) {
        if (automatic && operation == WebDavOperation::Push) monitors.notify_config_mutated();
        return;
    }
    if (automatic) {
        const auto& cfg = snapshot->settings.webdav;
        if (snapshot->isolated || !cfg.enabled ||
            !(operation == WebDavOperation::Scheduled ? cfg.scheduled_sync : cfg.auto_sync)) return finish_sync();
    }
    schedule_ui_sync();
    pool.post([this, alive_tok = alive, operation, automatic, before = std::move(*snapshot)]() mutable {
        if (!alive_tok->load()) return;
        const auto& cfg = before.settings.webdav;
        if (!cfg.sync_profiles && !cfg.sync_rules && !cfg.sync_dns && !cfg.sync_local_settings) {
            return finish_sync(automatic ? std::string{} :
                std::string(tr("请先选择同步内容", "Choose what to sync first.")), true);
        }
        const auto port = before.core_running ? std::optional(before.active_port) : std::nullopt;
        const auto pull = [&](std::optional<WebDavArchive>& remote) {
            if (!remote) return finish_sync(std::string(tr("云端没有备份", "No WebDAV backup found")), true);
            restore_archive_async(std::move(remote->bytes), false, std::move(remote->meta), std::move(before),
                automatic ? std::string{} : std::string(tr("已从 WebDAV 同步配置", "Synced config from WebDAV")));
        };
        if (operation == WebDavOperation::Pull) {
            auto result = download_webdav_archive(cfg, port);
            if (!result) return finish_sync(result.error(), true);
            return pull(*result);
        }

        auto source = read_sync_source(before, cfg.sync_profiles);
        if (!source) return finish_sync(source.error(), true);
        auto local = webdav_local_sha256(*source);
        if (!local) return finish_sync(local.error(), true);
        const bool local_changed = *local != cfg.last_local_sha256;
        // A scoped upload must retain the unselected entries from the exact version it will replace.
        auto result = download_webdav_archive(cfg, port, automatic && !local_changed);
        if (!result) return finish_sync(automatic ? std::string{} : result.error(), true);
        auto& remote = *result;
        if (automatic) {
            if (!remote && !cfg.last_synced_sha256.empty()) {
                return finish_sync(std::string(tr("云端备份已删除，如需恢复请手动上传",
                                                 "Cloud backup deleted. Upload manually to restore it.")), true);
            }
            if (remote && cfg.last_local_sha256.empty()) {
                return finish_sync(std::string(tr("云端已有备份，请手动选择拉取或上传",
                                                 "Cloud backup found. Choose Pull or Upload.")), true);
            }
            if (!remote && operation == WebDavOperation::Check) return finish_sync();
        }

        if (automatic && remote && !iequals(remote->meta.bundle_sha256, cfg.last_synced_sha256)) {
            if (local_changed) {
                return finish_sync(std::string(tr("云端和本机配置均有更改，请手动同步",
                                                 "Cloud and local settings both changed. Sync manually.")), true);
            }
            return pull(remote);
        }

        // A manual upload explicitly chooses this device. Automatic uploads need an unchanged cloud version.
        const bool upload = !automatic || !remote || local_changed;
        if (!upload && operation != WebDavOperation::Scheduled && remote->meta.etag == cfg.last_synced_etag) {
            return finish_sync();
        }
        WebDavRemoteMeta confirmed;
        if (upload) {
            {
                std::unique_lock lk(mu);
                if (shutting_down.load() || settings != before.settings || profiles != before.profiles) {
                    lk.unlock();
                    return finish_sync(std::string(tr("配置已更改，请重新上传", "Settings changed. Upload again.")), true);
                }
            }
            auto pushed = upload_webdav_archive(*source, remote, port);
            if (!pushed) return finish_sync(pushed.error(), true);
            confirmed = std::move(*pushed);
        } else {
            confirmed = std::move(remote->meta);
        }

        auto save_baseline = [&]() -> std::expected<void, std::string> {
            auto runtime_lock = infra::RuntimeLock::acquire();
            if (!runtime_lock) return std::unexpected(runtime_lock.error());
            std::lock_guard lk(mu);
            const auto stale = tr("同步账号或范围已更改，请手动同步",
                                  "The sync account or selection changed. Sync manually.");
            if (!same_webdav_version(settings.webdav, cfg)) return std::unexpected(std::string(stale));
            // Acknowledge the exact upload. Later local edits remain different from this digest.
            auto acknowledged = settings.webdav;
            confirmed.set_baseline(acknowledged, std::move(*local));
            if (!before.isolated) {
                const auto guard = ProfileStore::lock();
                auto disk = load_local_state(before.data_dir);
                if (!disk) return std::unexpected(disk.error());
                if (!same_webdav_version(disk->settings.webdav, cfg)) return std::unexpected(std::string(stale));
                disk->settings.webdav = acknowledged;
                if (auto saved = save_settings(before.data_dir, disk->settings); !saved) return saved;
            }
            settings.webdav = std::move(acknowledged);
            return {};
        };
        if (auto saved = save_baseline(); !saved) return finish_sync(saved.error(), true);
        if (upload) {
            auto bytes = build_webdav_snapshot(*source, confirmed);
            if (!bytes) return finish_sync(history_error(bytes.error()), true);
            auto recorded = record_sync_snapshot(before.data_dir, confirmed.device_name, true, before.settings,
                                                 confirmed.profile_count, *bytes, is_zh());
            if (!recorded) return finish_sync(history_error(recorded.error()), true);
        }
        finish_sync(automatic ? std::string{} : std::string(tr("配置已上传至 WebDAV", "Uploaded config to WebDAV")));
    });
}

void SessionController::Impl::stop_lan_qr_transfer() {
    lan_qr_seq.fetch_add(1, std::memory_order_acq_rel);
    std::unique_ptr<LanQrTransferServer> old_server;
    {
        std::lock_guard lk(mu);
        old_server = std::move(lan_qr_server);
        vm.lan_qr.active = false;
        vm.lan_qr.remaining_secs = 0;
    }
    if (old_server) old_server->stop();
    schedule_ui_sync();
}

void SessionController::Impl::schedule_lan_qr_tick(std::uint64_t seq) {
    if (!bridge.post_to_ui || !bridge.schedule_ui_timer) return;
    bridge.post_to_ui([this, alive_tok = alive, seq]() {
        if (!alive_tok->load(std::memory_order_acquire) ||
            shutting_down.load(std::memory_order_acquire) ||
            lan_qr_seq.load(std::memory_order_acquire) != seq) {
            return;
        }
        bridge.schedule_ui_timer(1000u, [this, alive_tok, seq]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire) ||
                lan_qr_seq.load(std::memory_order_acquire) != seq) {
                return;
            }
            bool keep_ticking = false;
            std::unique_ptr<LanQrTransferServer> to_stop;
            {
                std::lock_guard lk(mu);
                if (!lan_qr_server || vm.modal.kind != UiModalKind::LanQrTransfer) {
                    to_stop = std::move(lan_qr_server);
                    vm.lan_qr.active = false;
                    vm.lan_qr.remaining_secs = 0;
                } else {
                    const bool done = lan_qr_server->consumed();
                    const int rem = lan_qr_server->remaining_secs();
                    vm.lan_qr.consumed = done;
                    vm.lan_qr.remaining_secs = rem;
                    if (done || rem <= 0) {
                        to_stop = std::move(lan_qr_server);
                        vm.lan_qr.active = false;
                    } else {
                        keep_ticking = true;
                    }
                }
            }
            if (to_stop) to_stop->stop();
            schedule_ui_sync();
            if (keep_ticking) {
                schedule_lan_qr_tick(seq);
            }
        });
    });
}

void SessionController::Impl::start_lan_qr_transfer_async() {
    const std::uint64_t seq = lan_qr_seq.fetch_add(1, std::memory_order_acq_rel) + 1u;
    std::unique_ptr<LanQrTransferServer> prev_server;
    MonitorSnapshot before;
    {
        std::lock_guard lk(mu);
        prev_server = std::move(lan_qr_server);
        before = monitor_snapshot_locked();
        vm.lan_qr = UiLanQrState{};
        vm.modal = UiModalState{UiModalKind::LanQrTransfer};
    }
    if (prev_server) prev_server->stop();
    schedule_ui_sync();

    pool.post([this, alive_tok = alive, seq, before = std::move(before)]() {
        if (!alive_tok->load(std::memory_order_acquire) ||
            lan_qr_seq.load(std::memory_order_acquire) != seq) {
            return;
        }
        auto fail = [&](std::string msg) {
            if (lan_qr_seq.load(std::memory_order_acquire) == seq) {
                {
                    std::lock_guard lk(mu);
                    vm.lan_qr.active = false;
                    vm.lan_qr.error_text = msg;
                }
                schedule_ui_sync();
                show_toast(std::move(msg), true, 4500);
            }
        };

        auto source = read_sync_source(before);
        if (!source) { fail(source.error()); return; }
        auto zip = build_profile_archive(*source, false);
        if (!zip) { fail(zip.error()); return; }
        auto key = random_transfer_key();
        if (!key) { fail(key.error()); return; }
        auto encrypted = encrypt_aes256_gcm(*zip, *key);
        if (!encrypted) { fail(encrypted.error()); return; }

        auto server = std::make_unique<LanQrTransferServer>();
        if (auto started = server->start(std::move(*encrypted), *key); !started) {
            fail(started.error());
            return;
        }
        auto qr = encode_qr_matrix(server->uri());
        if (!qr) {
            server->stop();
            fail(qr.error());
            return;
        }

        if (!alive_tok->load(std::memory_order_acquire) ||
            shutting_down.load(std::memory_order_acquire) ||
            lan_qr_seq.load(std::memory_order_acquire) != seq) {
            server->stop();
            return;
        }

        bool attached = false;
        {
            std::lock_guard lk(mu);
            if (lan_qr_seq.load(std::memory_order_acquire) == seq &&
                vm.modal.kind == UiModalKind::LanQrTransfer) {
                vm.lan_qr.active = true;
                vm.lan_qr.uri = std::string(server->uri());
                vm.lan_qr.host_label = std::string(server->host_label());
                vm.lan_qr.remaining_secs = server->remaining_secs();
                vm.lan_qr.qr_size = qr->size;
                vm.lan_qr.qr_modules = std::move(qr->modules);
                vm.lan_qr.consumed = false;
                vm.lan_qr.error_text.clear();
                lan_qr_server = std::move(server);
                attached = true;
            }
        }
        if (!attached) {
            server->stop();
            return;
        }
        schedule_ui_sync();
        schedule_lan_qr_tick(seq);
    });
}

void SessionController::Impl::import_lan_qr_zip_bytes_async(std::vector<std::uint8_t> zip_bytes) {
    if (zip_bytes.empty()) {
        show_toast(std::string(tr("同步数据为空", "Sync payload is empty")), true);
        return;
    }
    auto before = begin_sync();
    if (!before) return;
    schedule_ui_sync();
    restore_archive_async(std::move(zip_bytes), false, std::nullopt, std::move(*before),
        std::string(tr("已通过局域网扫码导入配置", "Imported config via LAN QR transfer")));
}

void SessionController::Impl::bind_sync(WorkbenchCallbacks& cbs) {
    cbs.on_export_backup = [this] {
        if (!bridge.save_file_dialog) return;
        auto dest = bridge.save_file_dialog(tr("导出配置备份", "Export Backup ZIP"),
            "cclash-backup.zip", "zip", "ZIP (*.zip)", "*.zip");
        if (!dest) return;
        auto before = begin_sync();
        if (!before) return;
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, before = std::move(*before), path = cbase::path_from_utf8(*dest)] {
            if (!alive_tok->load()) return;
            auto source = read_sync_source(before);
            if (!source) return finish_sync(source.error(), true);
            auto bytes = build_profile_archive(*source, true);
            if (!bytes) return finish_sync(bytes.error(), true);
            if (auto saved = cbase::write_binary_file_atomic(path, *bytes); !saved) return finish_sync(saved.error(), true);
            auto recorded = record_sync_snapshot(before.data_dir, cbase::path_to_utf8(path.filename()), false,
                source->settings, static_cast<uint32_t>(source->profiles.size()), *bytes, is_zh());
            if (!recorded) return finish_sync(history_error(recorded.error()), true);
            finish_sync(std::string(tr("备份导出成功", "Backup exported")));
        });
    };

    cbs.on_restore_backup = [this] {
        if (!bridge.open_file_dialog) return;
        auto paths = bridge.open_file_dialog(tr("选择备份文件", "Select Backup ZIP"), "ZIP (*.zip)", "*.zip");
        if (!paths.empty()) import_backup_zip_path(cbase::path_from_utf8(paths.front()));
    };


    cbs.on_sync_set_scheduled = [this](bool enabled) {
        {
            std::lock_guard lk(mu);
            settings.webdav.scheduled_sync = enabled;
            persist_settings_locked(false);
            sync_background_jobs_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
    };

    cbs.on_sync_set_interval_hours = [this](std::uint32_t hours) {
        const uint32_t clamped = std::clamp(hours, 1u, 720u);
        {
            std::lock_guard lk(mu);
            settings.webdav.sync_interval_hours = clamped;
            persist_settings_locked(false);
            sync_background_jobs_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
    };

    cbs.on_sync_set_on_change = [this](bool enabled) {
        {
            std::lock_guard lk(mu);
            settings.webdav.auto_sync = enabled;
            persist_settings_locked(false);
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
    };

    cbs.on_sync_toggle_scope = [this](std::string scope, bool enabled) {
        {
            std::lock_guard lk(mu);
            if (scope == "profiles") settings.webdav.sync_profiles = enabled;
            else if (scope == "rules") settings.webdav.sync_rules = enabled;
            else if (scope == "dns") settings.webdav.sync_dns = enabled;
            else if (scope == "local") settings.webdav.sync_local_settings = enabled;
            settings.webdav.last_local_sha256.clear();
            persist_settings_locked(false);
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
    };

    cbs.on_sync_restore_snapshot = [this](std::string id) {
        auto before = begin_sync();
        if (!before) return;
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, before = std::move(*before), id = std::move(id)]() mutable {
            if (!alive_tok->load()) return;
            auto snapshot = read_sync_snapshot(before.data_dir, id);
            if (!snapshot) return finish_sync(snapshot.error(), true);
            restore_archive_async(std::move(snapshot->bytes), snapshot->scope == ArchiveScope::Manual,
                std::nullopt, std::move(before),
                std::string(tr("已恢复快照配置", "Snapshot restored")));
        });
    };

    cbs.on_sync_export_snapshot = [this](std::string id) {
        if (!bridge.save_file_dialog) return;
        std::filesystem::path dir;
        std::string default_name = "cclash-snapshot.zip";
        {
            std::lock_guard lk(mu);
            dir = data_dir;
            for (const auto& s : sync_snapshots_cache) {
                if (s.id == id && !s.title.empty()) {
                    default_name = s.title;
                    if (!iends_with(default_name, ".zip") && !iends_with(default_name, ".cclash")) {
                        default_name += ".zip";
                    }
                    break;
                }
            }
        }
        auto dest = bridge.save_file_dialog(
            tr("导出配置快照", "Export Config Snapshot"),
            default_name, "zip", "ZIP (*.zip;*.cclash)", "*.zip;*.cclash");
        if (!dest) return;
        auto r = export_sync_snapshot_to_file(dir, id, cbase::path_from_utf8(*dest));
        if (!r) show_toast(r.error(), true);
        else show_toast(std::string(tr("快照导出成功", "Snapshot exported")), false);
    };

    cbs.on_sync_delete_snapshot = [this](std::string id) {
        std::filesystem::path dir;
        {
            std::lock_guard lk(mu);
            dir = data_dir;
        }
        auto r = delete_sync_snapshot(dir, id);
        if (!r) {
            show_toast(r.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            refresh_sync_snapshots_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
        show_toast(std::string(tr("已删除快照", "Snapshot deleted")), false);
    };
}

void SessionController::Impl::bind_webdav(WorkbenchCallbacks& cbs) {
    cbs.on_test_webdav_config = [this](std::string url, std::string user, std::string pass) {
        WebDavConfig cfg;
        cfg.enabled = true;
        cfg.url = trim_copy(url);
        cfg.username = trim_copy(user);
        std::optional<std::uint16_t> port;
        {
            std::lock_guard lk(mu);
            if (vm.sync_page.busy) return;
            vm.sync_page.busy = true;
            if (vm.modal.kind == UiModalKind::EditWebDav) {
                vm.modal.busy = true;
                vm.modal.error_text.clear();
                vm.modal.info_text.clear();
            }
            if (vm.core_running) port = vm.mixed_port;
            if (pass.empty() && cfg.url == settings.webdav.url && cfg.username == settings.webdav.username) {
                cfg.password_encrypted = settings.webdav.password_encrypted;
            }
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, cfg = std::move(cfg), pass = std::move(pass), port] {
            if (!alive_tok->load()) return;
            auto result = [&]() -> std::expected<void, std::string> {
                if (cfg.password_encrypted.empty()) return webdav_test_connection(cfg, pass, port);
                auto saved = cbase::unprotect_secret_from_base64(cfg.password_encrypted);
                if (!saved) return std::unexpected(saved.error());
                return webdav_test_connection(cfg, *saved, port);
            }();
            const auto message = result
                ? std::string(tr("WebDAV 连接成功", "WebDAV connection succeeded")) : result.error();
            {
                std::lock_guard lk(mu);
                vm.sync_page.busy = false;
                if (vm.modal.kind == UiModalKind::EditWebDav && vm.modal.busy) {
                    vm.modal.busy = false;
                    if (result) vm.modal.info_text = message;
                    else vm.modal.error_text = message;
                }
            }
            if (host->target_platform() == TargetPlatform::Android) show_toast(message, !result);
            else schedule_ui_sync();
        });
    };

    cbs.on_save_webdav_config = [this](std::string url, std::string user, std::string pass) {
        const std::string clean_url = trim_copy(url);
        const std::string clean_user = trim_copy(user);
        if (!clean_url.empty() && !is_https_or_private_lan_url(clean_url)) {
            show_toast(std::string(tr("公网 WebDAV 地址需要 HTTPS", "Public WebDAV endpoints require HTTPS")), true);
            return;
        }
        std::optional<std::string> encrypted_pw;
        if (!pass.empty()) {
            auto enc = cbase::protect_secret_to_base64(pass);
            if (!enc) {
                show_toast(enc.error(), true);
                return;
            }
            encrypted_pw = std::move(*enc);
        }
        core_tasks.post([this, clean_url, clean_user, encrypted_pw = std::move(encrypted_pw)]() mutable {
            auto lock = infra::RuntimeLock::acquire();
            if (!lock) {
                show_toast(lock.error(), true);
                return;
            }
            std::expected<void, std::string> saved;
            {
                std::lock_guard lk(mu);
                auto& cfg = settings.webdav;
                const auto previous = cfg;
                if (cfg.url != clean_url || cfg.username != clean_user) {
                    cfg.password_encrypted.clear();
                    cfg.last_synced_unix = 0;
                    cfg.last_synced_sha256.clear();
                    cfg.last_synced_etag.clear();
                    cfg.last_local_sha256.clear();
                    cfg.auto_sync = false;
                    cfg.scheduled_sync = false;
                }
                cfg.url = clean_url;
                cfg.username = clean_user;
                cfg.enabled = !clean_url.empty();
                if (cfg.enabled && encrypted_pw) cfg.password_encrypted = std::move(*encrypted_pw);
                saved = write_preferences_locked();
                if (!saved) {
                    cfg = previous;
                } else {
                    if (vm.modal.kind == UiModalKind::EditWebDav) vm.modal = {};
                    sync_background_jobs_locked();
                    rebuild_vm_static_locked();
                }
            }
            if (!saved) show_toast(saved.error(), true);
            else show_toast(std::string(tr("WebDAV 配置已保存", "WebDAV settings saved")));
        });
    };

    cbs.on_webdav_push = [this] { sync_webdav_async(WebDavOperation::Push, false); };
    cbs.on_webdav_pull = [this] { sync_webdav_async(WebDavOperation::Pull, false); };
}

void SessionController::Impl::import_backup_zip_path(const std::filesystem::path& zip_path) {
    auto before = begin_sync();
    if (!before) return;
    schedule_ui_sync();
    pool.post([this, alive_tok = alive, before = std::move(*before), zip_path]() mutable {
        if (!alive_tok->load()) return;
        auto bytes = cbase::read_binary_file(zip_path);
        if (!bytes) return finish_sync(bytes.error(), true);
        restore_archive_async(std::move(*bytes), true, std::nullopt, std::move(before),
            std::string(tr("备份已恢复", "Backup restored")));
    });
}

} // namespace cclash::app
