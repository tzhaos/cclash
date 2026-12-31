module;

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/clash_importer.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/dns_prober.hpp"
#include "cclash/engine/favicon_cache.hpp"
#include "cclash/engine/kernel_engine.hpp"
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/traffic_stats.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

export module cclash.core;

import std;
export import cbase;

export namespace cclash::domain {

// Core enums & platform selector
using ::cclash::domain::TargetPlatform;
using ::cclash::domain::default_target_platform;
using ::cclash::domain::TrayMode;
using ::cclash::domain::ElevationStatus;
using ::cclash::domain::ProxyMode;
using ::cclash::domain::TunScopeMode;
using ::cclash::domain::TunStack;
using ::cclash::domain::kClientFingerprints;
using ::cclash::domain::RulePackMode;
using ::cclash::domain::RulePackCategory;
using ::cclash::domain::BuiltinViewMode;
using ::cclash::domain::BuiltinDetailLevel;
using ::cclash::domain::ProfileHealthKind;
using ::cclash::domain::SubscriptionFusionRole;
using ::cclash::domain::StickyGuardMode;
using ::cclash::domain::Language;
using ::cclash::domain::AppearanceMode;
using ::cclash::domain::SidebarMode;
using ::cclash::domain::FindProcessMode;
using ::cclash::domain::DnsEnhancedMode;
using ::cclash::domain::DnsRoutingStrategy;
using ::cclash::domain::SortMode;
using ::cclash::domain::RulesTab;
using ::cclash::domain::LogLevel;
using ::cclash::domain::CheckStatus;
using ::cclash::domain::TunServiceStatus;
using ::cclash::domain::TunScopeEntryKind;
using ::cclash::domain::ProxyGroupTypeKind;
using ::cclash::domain::DiagnosisCategory;
using ::cclash::domain::DiagnosisConfidence;
using ::cclash::domain::RepairActionKind;
using ::cclash::domain::RegionLockScope;
using ::cclash::domain::RegionLockSwitchMode;
using ::cclash::domain::RegionLockExhaustedPolicy;
using ::cclash::domain::StatsTimeRange;
using ::cclash::domain::StatsTrafficScope;
using ::cclash::domain::StatsDimension;
using ::cclash::domain::StatsSortBy;
using ::cclash::domain::StatsRouteKind;
using ::cclash::domain::DiagnosticsTab;
using ::cclash::domain::WebsiteCategory;
using ::cclash::domain::WebsiteViewMode;
using ::cclash::domain::WebsiteProbeStatus;
using ::cclash::domain::website_category_label;

// Enum conversions
using ::cclash::domain::to_api_str;
using ::cclash::domain::parse_proxy_mode;
using ::cclash::domain::parse_tun_scope_mode;
using ::cclash::domain::parse_tun_stack;
using ::cclash::domain::parse_rule_pack_mode;
using ::cclash::domain::category_label;
using ::cclash::domain::parse_builtin_view_mode;
using ::cclash::domain::parse_builtin_detail_level;
using ::cclash::domain::parse_profile_health_kind;
using ::cclash::domain::parse_subscription_fusion_role;
using ::cclash::domain::parse_sticky_guard_mode;
using ::cclash::domain::parse_region_lock_scope;
using ::cclash::domain::parse_region_lock_switch;
using ::cclash::domain::parse_region_lock_exhausted;
using ::cclash::domain::parse_language;
using ::cclash::domain::parse_appearance_mode;
using ::cclash::domain::parse_sidebar_mode;
using ::cclash::domain::parse_find_process_mode;
using ::cclash::domain::parse_dns_enhanced_mode;
using ::cclash::domain::parse_dns_routing_strategy;
using ::cclash::domain::parse_tun_scope_entry_kind;
using ::cclash::domain::parse_log_level;
using ::cclash::domain::log_level_label;
using ::cclash::domain::label_key;

// Value types & state machines
using ::cclash::domain::CustomRule;
using ::cclash::domain::RulePackConfig;
using ::cclash::domain::TunScopeEntry;
using ::cclash::domain::DnsUpstreamEntry;
using ::cclash::domain::default_domestic_dns_upstreams;
using ::cclash::domain::default_overseas_dns_upstreams;
using ::cclash::domain::default_fake_ip_filters;
using ::cclash::domain::DnsConfig;
using ::cclash::domain::WebDavConfig;
using ::cclash::domain::SubscriptionSource;
using ::cclash::domain::ProfileHealthStatus;
using ::cclash::domain::default_windows_proxy_bypass;
using ::cclash::domain::KernelSettings;
using ::cclash::domain::AppSettings;
using ::cclash::domain::SubscriptionUserInfo;
using ::cclash::domain::ProfileEntry;
using ::cclash::domain::ProxyGroupType;
using ::cclash::domain::ProxyGroup;
using ::cclash::domain::ProxyNode;
using ::cclash::domain::ProxiesSnapshot;
using ::cclash::domain::ActiveConnection;
using ::cclash::domain::ConnectionsSnapshot;
using ::cclash::domain::RuleItem;
using ::cclash::domain::LogEntry;
using ::cclash::domain::TrafficTick;
using ::cclash::domain::KernelRunningInfo;
using ::cclash::domain::KernelLifecycle;
using ::cclash::domain::ReleaseUpdateInfo;
using ::cclash::domain::UpdateCheckResult;
using ::cclash::domain::UpdateLifecycle;
using ::cclash::domain::ExitIpInfo;
using ::cclash::domain::RepairAction;
using ::cclash::domain::DiagnosisCheck;
using ::cclash::domain::DiagnosisReport;
using ::cclash::domain::KernelRuntimeState;
using ::cclash::domain::SanitizedName;
using ::cclash::domain::ParsedNodeEndpoint;
using ::cclash::domain::StatsTrendBar;
using ::cclash::domain::StatsRow;
using ::cclash::domain::StatsSnapshot;
using ::cclash::domain::WebsiteProbeTarget;
using ::cclash::domain::WebsiteProbeResult;

// Builtin 28 rule packs & dual-platform rule emitter
using ::cclash::domain::BuiltinRulePackMeta;
using ::cclash::domain::BuiltinRuleEntry;
using ::cclash::domain::builtin_rule_packs;
using ::cclash::domain::find_builtin_rule_pack;
using ::cclash::domain::builtin_pack_entries;
using ::cclash::domain::builtin_pack_android_packages;
using ::cclash::domain::emit_builtin_pack_clash_lines;
using ::cclash::domain::format_builtin_pack_detail_lines;
using ::cclash::domain::default_rule_pack_configs;
using ::cclash::domain::normalize_rule_pack_configs;
using ::cclash::domain::parse_tun_scope_entry;

// Bijective display terminology
using ::cclash::domain::display_rule_type;
using ::cclash::domain::display_policy_name;
using ::cclash::domain::display_rule_payload;
using ::cclash::domain::display_group_name;
using ::cclash::domain::matches_bilingual_term;

// Domain text & formatting utilities
using ::cclash::domain::trim_sv;
using ::cclash::domain::strip_utf8_bom;
using ::cclash::domain::iequals;
using ::cclash::domain::istarts_with;
using ::cclash::domain::iends_with;
using ::cclash::domain::icontains;
using ::cclash::domain::to_lower_ascii;
using ::cclash::domain::to_upper_ascii;
using ::cclash::domain::trim_copy;
using ::cclash::domain::parse_ipv4;
using ::cclash::domain::parse_ipv6;
using ::cclash::domain::is_loopback_host;
using ::cclash::domain::format_bytes;
using ::cclash::domain::format_speed;
using ::cclash::domain::format_quota;
using ::cclash::domain::format_relative_time;
using ::cclash::domain::truncate_utf8;
using ::cclash::domain::classify_region;
using ::cclash::domain::region_display_name;
using ::cclash::domain::normalize_china_display_name;
using ::cclash::domain::sanitize_display_name;
using ::cclash::domain::is_junk_info_node_name;
using ::cclash::domain::extract_root_domain;
using ::cclash::domain::validate_latency_test_url;
using ::cclash::domain::expected_status_for_delay_url;
using ::cclash::domain::parse_subscription_userinfo;

} // namespace cclash::domain

export namespace cclash::infra {

using ::cclash::infra::sha256_bytes;
using ::cclash::infra::sha256_hex;
using ::cclash::infra::compute_file_sha256;
using ::cclash::infra::HttpProxyKind;
using ::cclash::infra::HttpRequest;
using ::cclash::infra::HttpResponse;
using ::cclash::infra::HttpError;
using ::cclash::infra::http_request;
using ::cclash::infra::HttpDownloadResult;
using ::cclash::infra::http_download_file;
using ::cclash::infra::WsStreamConfig;
using ::cclash::infra::stream_ws_text_frames;
using ::cclash::infra::base64_encode;
using ::cclash::infra::base64_decode;
using ::cclash::infra::make_basic_auth_header;
using ::cclash::infra::is_https_or_private_lan_url;
using ::cclash::infra::is_domestic_or_private_host;

using ::cclash::infra::local_time_safe;
using ::cclash::infra::default_data_dir;
using ::cclash::infra::write_atomic_bytes;
using ::cclash::infra::write_atomic_string;
using ::cclash::infra::read_binary_file;
using ::cclash::infra::read_text_file;
using ::cclash::infra::is_loopback_proxy_server;
using ::cclash::infra::wait_for_local_port;
using ::cclash::infra::is_system_ui_language_zh;
using ::cclash::infra::current_computer_name;
using ::cclash::infra::dpapi_protect_to_base64;
using ::cclash::infra::dpapi_unprotect_from_base64;

namespace json {
using ::cclash::infra::json::Value;
using ::cclash::infra::json::parse;
using ::cclash::infra::json::parse_connections_json;
using ::cclash::infra::json::parse_traffic_json;
using ::cclash::infra::json::parse_log_json;
using ::cclash::infra::json::parse_proxies_json;
using ::cclash::infra::json::parse_rules_json;
using ::cclash::infra::json::parse_group_delay_json;
using ::cclash::infra::json::to_json;
using ::cclash::infra::json::custom_rule_from_json;
using ::cclash::infra::json::rule_pack_config_from_json;
using ::cclash::infra::json::tun_scope_entry_from_json;
using ::cclash::infra::json::dns_upstream_entry_from_json;
using ::cclash::infra::json::dns_config_from_json;
using ::cclash::infra::json::subscription_source_from_json;
using ::cclash::infra::json::webdav_config_from_json;
using ::cclash::infra::json::profile_health_from_json;
using ::cclash::infra::json::app_settings_from_json;
using ::cclash::infra::json::subscription_userinfo_from_json;
using ::cclash::infra::json::profile_entry_from_json;
using ::cclash::infra::json::runtime_state_from_json;
using ::cclash::infra::json::kernel_running_info_from_json;
} // namespace json

} // namespace cclash::infra

export namespace cclash::engine {

// YAML AST synthesis, URI subscription decoding, multi-sub fusion & fixed-region groups
using ::cclash::engine::SubscriptionSource;
using ::cclash::engine::generate_minimal_fallback_yaml;
using ::cclash::engine::validate_clash_yaml;
using ::cclash::engine::try_convert_uri_subscription_to_yaml;
using ::cclash::engine::count_yaml_proxies;
using ::cclash::engine::extract_yaml_proxy_groups;
using ::cclash::engine::extract_yaml_node_endpoints;
using ::cclash::engine::extract_subscription_native_rules;
using ::cclash::engine::resolve_rule_pack_target_policy;
using ::cclash::engine::synthesize_runtime_yaml;
using ::cclash::engine::parse_clash_deep_link;
using ::cclash::engine::extract_profile_name;
using ::cclash::engine::percent_decode_utf8;

// Runtime configuration and the Android VPN application filter
using ::cclash::engine::KernelConfigSummary;
using ::cclash::engine::AndroidTunScope;
using ::cclash::engine::android_tun_scope;

// Kernel REST RPC client
using ::cclash::engine::percent_encode_path_segment;
using ::cclash::engine::percent_encode_query_value;
using ::cclash::engine::KernelRpcClient;

// Profile store, settings persistence & backups
using ::cclash::engine::ProfileHealthUpdate;
using ::cclash::engine::ProfileStore;
using ::cclash::engine::ProfilePublication;
using ::cclash::engine::ControlUpdate;
using ::cclash::engine::LocalState;
using ::cclash::engine::SessionUpdate;
using ::cclash::engine::VpnRevision;
using ::cclash::engine::load_local_state;
using ::cclash::engine::load_settings;
using ::cclash::engine::save_settings;
using ::cclash::engine::load_runtime_state;
using ::cclash::engine::save_runtime_state;
using ::cclash::engine::clear_runtime_state;
using ::cclash::engine::export_backup_zip;
using ::cclash::engine::import_backup_zip;
using ::cclash::engine::import_remote_profile;
using ::cclash::engine::update_remote_profile;
using ::cclash::engine::ProfileChange;
using ::cclash::engine::ProfileDraft;
using ::cclash::engine::prepare_profile;
using ::cclash::engine::fetch_remote_profile;
using ::cclash::engine::parse_exit_ip_json;
using ::cclash::engine::probe_exit_ip;
using ::cclash::engine::has_local_geodata;
using ::cclash::engine::update_geodata_files;
using ::cclash::engine::parse_semver;
using ::cclash::engine::is_newer_version;
using ::cclash::engine::is_allowed_release_url;
using ::cclash::engine::parse_sha256_for_asset;
using ::cclash::engine::check_github_release;
using ::cclash::engine::find_verified_cached_installer;
using ::cclash::engine::download_verified_installer;

// Quota & health monitor
using ::cclash::engine::evaluate_profile_health;
using ::cclash::engine::extract_expiry_unix_from_yaml_nodes;
using ::cclash::engine::RemoteQuotaRefreshResult;
using ::cclash::engine::refresh_profile_quota_authoritative;
using ::cclash::engine::recommended_quota_poll_interval;
using ::cclash::engine::select_healthy_backup_profile_id;

// WebDAV sync & portable snapshots
using ::cclash::engine::SyncSnapshotEntry;
using ::cclash::engine::QrMatrix;
using ::cclash::engine::encode_qr_matrix;
using ::cclash::engine::base64url_encode;
using ::cclash::engine::base64url_decode;
using ::cclash::engine::random_transfer_key;
using ::cclash::engine::random_transfer_token;
using ::cclash::engine::encrypt_aes256_gcm;
using ::cclash::engine::decrypt_aes256_gcm;
using ::cclash::engine::LanQrTransferServer;

using ::cclash::engine::merge_selective_sync_settings;
using ::cclash::engine::build_portable_sync_zip_bytes;
using ::cclash::engine::apply_sync_zip_bytes;
using ::cclash::engine::list_sync_snapshots;
using ::cclash::engine::record_sync_snapshot;
using ::cclash::engine::restore_sync_snapshot;
using ::cclash::engine::export_sync_snapshot_to_file;
using ::cclash::engine::delete_sync_snapshot;
using ::cclash::engine::WebDavRemoteMeta;
using ::cclash::engine::WebDavPullResult;
using ::cclash::engine::webdav_test_connection;
using ::cclash::engine::webdav_push;
using ::cclash::engine::webdav_peek_remote_meta;
using ::cclash::engine::webdav_pull;

// DNS prober & diagnostics
using ::cclash::engine::DnsProbeResult;
using ::cclash::engine::ParsedDnsAResponse;
using ::cclash::engine::build_dns_a_query_packet;
using ::cclash::engine::parse_dns_a_response_packet;
using ::cclash::engine::is_polluted_overseas_ipv4;
using ::cclash::engine::probe_dns_upstreams;
using ::cclash::engine::apply_dns_strategy_selection;
using ::cclash::engine::DiagnosisInput;
using ::cclash::engine::run_network_diagnosis;
using ::cclash::engine::run_network_diagnosis_with_progress;
using ::cclash::engine::parse_http_date_unix;
using ::cclash::engine::default_mainstream_websites;
using ::cclash::engine::classify_website_http_status;
using ::cclash::engine::probe_single_website;
using ::cclash::engine::probe_websites_batch;
using ::cclash::engine::probe_mainstream_websites;
#ifdef __ANDROID__
using ::cclash::engine::set_android_image_decoder;
#endif
using ::cclash::engine::DecodedFavicon;
using ::cclash::engine::decode_favicon_bytes;
using ::cclash::engine::encode_bgra_to_png;
using ::cclash::engine::load_cached_favicon;
using ::cclash::engine::fetch_and_cache_favicon;
using ::cclash::engine::fetch_favicons_batch;
using ::cclash::engine::TrafficStatsEngine;

// Mihomo supervised engine binding
using ::cclash::engine::KernelStartRequest;
using ::cclash::engine::KernelEngine;

// Kernel supervisor & Android VPN hooks
#ifdef _WIN32
using ::cclash::engine::KernelProbeResult;
using ::cclash::engine::KernelSupervisor;
#elif defined(__ANDROID__)
using ::cclash::engine::AndroidVpnKernelHooks;
using ::cclash::engine::set_android_vpn_kernel_hooks;
using ::cclash::engine::reset_android_vpn_kernel_hooks;
#endif
using ::cclash::engine::CanaryContext;
using ::cclash::engine::CanaryProbeReport;
using ::cclash::engine::run_shadow_canary_probe;
using ::cclash::engine::allocate_free_loopback_port;
using ::cclash::engine::generate_controller_secret;
using ::cclash::engine::last_known_good_yaml_path;
using ::cclash::engine::save_last_known_good_yaml;
using ::cclash::engine::load_last_known_good_yaml;

// External importer types
using ::cclash::engine::DiscoveredExternalProfile;
using ::cclash::engine::compute_default_external_selection;
using ::cclash::engine::scan_default_external_clash_clients;
using ::cclash::engine::scan_external_clash_directory;

// Control operations & MCP server
using ::cclash::engine::kAppVersion;
using ::cclash::engine::kMcpProtocolVersion;
using ::cclash::engine::get_status;
using ::cclash::engine::set_mode;
using ::cclash::engine::list_profiles;
using ::cclash::engine::list_rules;
using ::cclash::engine::add_rule;
using ::cclash::engine::delete_rule;
using ::cclash::engine::set_rule_pack;
using ::cclash::engine::set_tun_scope;
using ::cclash::engine::mcp_tool_definitions;
using ::cclash::engine::handle_mcp_request;

} // namespace cclash::engine

export namespace cclash::i18n {

using ::cclash::i18n::set_ui_lang;
using ::cclash::i18n::ui_lang;
using ::cclash::i18n::set_system_language_zh;
using ::cclash::i18n::system_language_is_zh;
using ::cclash::i18n::is_zh;
using ::cclash::i18n::tr;

} // namespace cclash::i18n
