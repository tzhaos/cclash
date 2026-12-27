#pragma once

#include <cstdint>
#include <expected>
#include <initializer_list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>
#include <yyjson.h>

#include "cclash/domain/types.hpp"

namespace cclash::infra::json {

struct YyDocDeleter {
    void operator()(yyjson_doc* doc) const noexcept {
        if (doc) yyjson_doc_free(doc);
    }
};

struct YyMutDocDeleter {
    void operator()(yyjson_mut_doc* doc) const noexcept {
        if (doc) yyjson_mut_doc_free(doc);
    }
};

using YyDocPtr = std::unique_ptr<yyjson_doc, YyDocDeleter>;
using YyMutDocPtr = std::unique_ptr<yyjson_mut_doc, YyMutDocDeleter>;

class Value {
public:
    enum class Type : uint8_t {
        Null,
        Bool,
        Int64,
        Uint64,
        Double,
        String,
        Array,
        Object,
    };

    using Array = std::vector<Value>;
    using Object = std::vector<std::pair<std::string, Value>>;

    Value() noexcept : data_(std::monostate{}) {}
    Value(std::nullptr_t) noexcept : data_(std::monostate{}) {}
    Value(bool b) noexcept : data_(b) {}
    Value(int i) noexcept : data_(static_cast<int64_t>(i)) {}
    Value(unsigned int u) noexcept : data_(static_cast<uint64_t>(u)) {}
    Value(long l) noexcept : data_(static_cast<int64_t>(l)) {}
    Value(unsigned long ul) noexcept : data_(static_cast<uint64_t>(ul)) {}
    Value(long long ll) noexcept : data_(static_cast<int64_t>(ll)) {}
    Value(unsigned long long ull) noexcept : data_(static_cast<uint64_t>(ull)) {}
    Value(double d) noexcept : data_(d) {}
    Value(const char* s) : data_(s ? std::string(s) : std::string()) {}
    Value(std::string_view s) : data_(std::string(s)) {}
    Value(std::string s) noexcept : data_(std::move(s)) {}
    Value(Array a) noexcept : data_(std::move(a)) {}
    Value(Object o) noexcept : data_(std::move(o)) {}

    static Value array() { return Value(Array{}); }
    static Value array(std::initializer_list<Value> items) { return Value(Array(items)); }
    static Value object() { return Value(Object{}); }
    static Value object(std::initializer_list<std::pair<std::string, Value>> pairs) {
        Object obj;
        obj.reserve(pairs.size());
        for (const auto& [k, v] : pairs) {
            set_in_object(obj, k, v);
        }
        return Value(std::move(obj));
    }

    [[nodiscard]] Type type() const noexcept;
    [[nodiscard]] bool is_null() const noexcept { return type() == Type::Null; }
    [[nodiscard]] bool is_bool() const noexcept { return type() == Type::Bool; }
    [[nodiscard]] bool is_int() const noexcept { return type() == Type::Int64 || type() == Type::Uint64; }
    [[nodiscard]] bool is_number() const noexcept {
        return type() == Type::Int64 || type() == Type::Uint64 || type() == Type::Double;
    }
    [[nodiscard]] bool is_string() const noexcept { return type() == Type::String; }
    [[nodiscard]] bool is_array() const noexcept { return type() == Type::Array; }
    [[nodiscard]] bool is_object() const noexcept { return type() == Type::Object; }

    [[nodiscard]] bool as_bool(bool fallback = false) const noexcept;
    [[nodiscard]] int64_t as_i64(int64_t fallback = 0) const noexcept;
    [[nodiscard]] uint64_t as_u64(uint64_t fallback = 0) const noexcept;
    [[nodiscard]] double as_double(double fallback = 0.0) const noexcept;
    [[nodiscard]] std::string as_string(std::string_view fallback = {}) const;
    [[nodiscard]] const std::string* try_string() const noexcept;
    [[nodiscard]] const Array* try_array() const noexcept;
    [[nodiscard]] Array* try_array() noexcept;
    [[nodiscard]] const Object* try_object() const noexcept;
    [[nodiscard]] Object* try_object() noexcept;

    [[nodiscard]] size_t size() const noexcept;
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }

    void push_back(Value v);
    [[nodiscard]] bool contains(std::string_view key) const noexcept;
    [[nodiscard]] const Value* find(std::string_view key) const noexcept;
    [[nodiscard]] Value* find(std::string_view key) noexcept;
    Value& operator[](std::string_view key);
    const Value& at_or_null(std::string_view key) const noexcept;
    bool erase(std::string_view key);

    [[nodiscard]] std::string dump(int indent = -1) const;

    [[nodiscard]] bool operator==(const Value& other) const noexcept;

private:
    static void set_in_object(Object& obj, std::string_view key, Value val);

    std::variant<
        std::monostate,
        bool,
        int64_t,
        uint64_t,
        double,
        std::string,
        Array,
        Object>
        data_;
};

// Strict RFC 8259 parser & serializer backed 100% by yyjson.
[[nodiscard]] std::expected<Value, std::string> parse(std::string_view text);

// Zero-copy direct yyjson parsers for hot Mihomo payloads (no intermediate Value tree!).
[[nodiscard]] std::expected<domain::ConnectionsSnapshot, std::string> parse_connections_json(
    std::string_view raw);
[[nodiscard]] std::expected<domain::TrafficTick, std::string> parse_traffic_json(
    std::string_view raw);
[[nodiscard]] std::expected<domain::LogEntry, std::string> parse_log_json(
    std::string_view raw,
    int64_t timestamp_secs = 0);
[[nodiscard]] std::expected<domain::ProxiesSnapshot, std::string> parse_proxies_json(
    std::string_view raw);
[[nodiscard]] std::expected<std::vector<domain::RuleItem>, std::string> parse_rules_json(
    std::string_view raw);
[[nodiscard]] std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
parse_group_delay_json(std::string_view raw);

// Domain codecs
[[nodiscard]] Value to_json(const domain::CustomRule& rule);
[[nodiscard]] domain::CustomRule custom_rule_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::RulePackConfig& pack);
[[nodiscard]] domain::RulePackConfig rule_pack_config_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::TunScopeEntry& entry);
[[nodiscard]] domain::TunScopeEntry tun_scope_entry_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::DnsUpstreamEntry& entry);
[[nodiscard]] domain::DnsUpstreamEntry dns_upstream_entry_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::DnsConfig& cfg);
[[nodiscard]] domain::DnsConfig dns_config_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::SubscriptionSource& src);
[[nodiscard]] domain::SubscriptionSource subscription_source_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::WebDavConfig& cfg);
[[nodiscard]] domain::WebDavConfig webdav_config_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::ProfileHealthStatus& health);
[[nodiscard]] domain::ProfileHealthStatus profile_health_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::AppSettings& settings);
[[nodiscard]] domain::AppSettings app_settings_from_json(
    const Value& v, domain::TargetPlatform platform = domain::default_target_platform());
[[nodiscard]] Value to_json(const domain::SubscriptionUserInfo& info);
[[nodiscard]] std::optional<domain::SubscriptionUserInfo> subscription_userinfo_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::ProfileEntry& entry);
[[nodiscard]] domain::ProfileEntry profile_entry_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::KernelRuntimeState& state);
[[nodiscard]] domain::KernelRuntimeState runtime_state_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::KernelRunningInfo& info);
[[nodiscard]] std::optional<domain::KernelRunningInfo> kernel_running_info_from_json(const Value& v);
[[nodiscard]] Value to_json(const domain::RepairAction& action);
[[nodiscard]] Value to_json(const domain::DiagnosisCheck& chk);
[[nodiscard]] Value to_json(const domain::DiagnosisReport& report);

} // namespace cclash::infra::json
