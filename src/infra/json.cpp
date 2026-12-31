#include "cclash/infra/json.hpp"

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <memory>

#include "cbase/os.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::infra::json {

namespace {

using YyDocPtr = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;

std::expected<YyDocPtr, std::string> parse_yyjson_doc(std::string_view raw) {
    yyjson_read_err err{};
    yyjson_doc* doc = yyjson_read_opts(
        const_cast<char*>(raw.data()),
        raw.size(),
        YYJSON_READ_NOFLAG,
        nullptr,
        &err);
    if (!doc) {
        return std::unexpected(std::format("JSON parse error at offset {}: {}",
                                           err.pos, err.msg ? err.msg : "invalid JSON"));
    }
    return YyDocPtr(doc, &yyjson_doc_free);
}

Value from_yyjson_val(yyjson_val* v) {
    if (!v) return Value(nullptr);
    switch (yyjson_get_type(v)) {
        case YYJSON_TYPE_NULL:
            return Value(nullptr);
        case YYJSON_TYPE_BOOL:
            return Value(yyjson_get_bool(v));
        case YYJSON_TYPE_NUM: {
            const yyjson_subtype sub = yyjson_get_subtype(v);
            if (sub == YYJSON_SUBTYPE_UINT) {
                return Value(static_cast<uint64_t>(yyjson_get_uint(v)));
            }
            if (sub == YYJSON_SUBTYPE_SINT) {
                return Value(static_cast<int64_t>(yyjson_get_sint(v)));
            }
            return Value(yyjson_get_real(v));
        }
        case YYJSON_TYPE_STR: {
            const char* s = yyjson_get_str(v);
            const size_t len = yyjson_get_len(v);
            return Value(std::string(s ? s : "", len));
        }
        case YYJSON_TYPE_ARR: {
            Value::Array arr;
            arr.reserve(yyjson_arr_size(v));
            size_t idx = 0;
            size_t max = 0;
            yyjson_val* elem = nullptr;
            yyjson_arr_foreach(v, idx, max, elem) {
                arr.push_back(from_yyjson_val(elem));
            }
            return Value(std::move(arr));
        }
        case YYJSON_TYPE_OBJ: {
            Value::Object obj;
            obj.reserve(yyjson_obj_size(v));
            size_t idx = 0;
            size_t max = 0;
            yyjson_val* k = nullptr;
            yyjson_val* val = nullptr;
            yyjson_obj_foreach(v, idx, max, k, val) {
                const char* ks = yyjson_get_str(k);
                const size_t klen = yyjson_get_len(k);
                obj.emplace_back(std::string(ks ? ks : "", klen), from_yyjson_val(val));
            }
            return Value(std::move(obj));
        }
        default:
            return Value(nullptr);
    }
}

yyjson_mut_val* to_yyjson_mut(yyjson_mut_doc* doc, const Value& v) {
    switch (v.type()) {
        case Value::Type::Null:
            return yyjson_mut_null(doc);
        case Value::Type::Bool:
            return yyjson_mut_bool(doc, v.as_bool());
        case Value::Type::Int64:
            return yyjson_mut_sint(doc, v.as_i64());
        case Value::Type::Uint64:
            return yyjson_mut_uint(doc, v.as_u64());
        case Value::Type::Double: {
            const double d = v.as_double();
            return std::isfinite(d) ? yyjson_mut_real(doc, d) : yyjson_mut_null(doc);
        }
        case Value::Type::String: {
            const std::string* s = v.try_string();
            return yyjson_mut_strncpy(doc, s ? s->data() : "", s ? s->size() : 0);
        }
        case Value::Type::Array: {
            yyjson_mut_val* arr = yyjson_mut_arr(doc);
            if (const auto* items = v.try_array()) {
                for (const auto& item : *items) {
                    yyjson_mut_arr_append(arr, to_yyjson_mut(doc, item));
                }
            }
            return arr;
        }
        case Value::Type::Object: {
            yyjson_mut_val* obj = yyjson_mut_obj(doc);
            if (const auto* pairs = v.try_object()) {
                for (const auto& [k, val] : *pairs) {
                    yyjson_mut_val* mk = yyjson_mut_strncpy(doc, k.data(), k.size());
                    yyjson_mut_val* mv = to_yyjson_mut(doc, val);
                    yyjson_mut_obj_add(obj, mk, mv);
                }
            }
            return obj;
        }
    }
    return yyjson_mut_null(doc);
}

std::string_view yy_str_sv(yyjson_val* v) noexcept {
    if (!v || !yyjson_is_str(v)) return {};
    const char* s = yyjson_get_str(v);
    return s ? std::string_view(s, yyjson_get_len(v)) : std::string_view{};
}

std::string yy_str(yyjson_val* v) {
    return std::string(yy_str_sv(v));
}

uint64_t yy_u64(yyjson_val* v, uint64_t fallback = 0) noexcept {
    if (!v) return fallback;
    if (yyjson_is_uint(v)) return yyjson_get_uint(v);
    if (yyjson_is_sint(v)) {
        const int64_t s = yyjson_get_sint(v);
        return s >= 0 ? static_cast<uint64_t>(s) : fallback;
    }
    if (yyjson_is_real(v)) {
        const double d = yyjson_get_real(v);
        return d >= 0.0 ? static_cast<uint64_t>(d) : fallback;
    }
    return fallback;
}

bool yy_bool(yyjson_val* v, bool fallback = false) noexcept {
    if (!v || !yyjson_is_bool(v)) return fallback;
    return yyjson_get_bool(v);
}

std::optional<uint32_t> yy_last_history_delay(yyjson_val* proxy_obj) noexcept {
    yyjson_val* hist = yyjson_obj_get(proxy_obj, "history");
    if (!hist || !yyjson_is_arr(hist)) return std::nullopt;
    yyjson_val* last = yyjson_arr_get_last(hist);
    if (!last || !yyjson_is_obj(last)) return std::nullopt;
    yyjson_val* d = yyjson_obj_get(last, "delay");
    if (!d || !yyjson_is_num(d)) return std::nullopt;
    const uint64_t val = yy_u64(d, 0);
    if (val == 0 || val > 0xFFFFFFFFULL) return std::nullopt;
    return static_cast<uint32_t>(val);
}

std::pair<uint8_t, size_t> group_sort_rank(
    std::string_view name,
    const std::vector<std::string>& global_order) noexcept {
    if (name == "GLOBAL") {
        return {static_cast<uint8_t>(2), std::numeric_limits<size_t>::max()};
    }
    for (size_t i = 0; i < global_order.size(); ++i) {
        if (global_order[i] == name) {
            return {static_cast<uint8_t>(0), i};
        }
    }
    return {static_cast<uint8_t>(1), std::numeric_limits<size_t>::max()};
}

} // namespace

Value::Type Value::type() const noexcept {
    return static_cast<Type>(data_.index());
}

bool Value::as_bool(bool fallback) const noexcept {
    if (const auto* b = std::get_if<bool>(&data_)) return *b;
    return fallback;
}

int64_t Value::as_i64(int64_t fallback) const noexcept {
    if (const auto* i = std::get_if<int64_t>(&data_)) return *i;
    if (const auto* u = std::get_if<uint64_t>(&data_)) {
        if (*u <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
            return static_cast<int64_t>(*u);
        }
    }
    if (const auto* d = std::get_if<double>(&data_)) return static_cast<int64_t>(*d);
    return fallback;
}

uint64_t Value::as_u64(uint64_t fallback) const noexcept {
    if (const auto* u = std::get_if<uint64_t>(&data_)) return *u;
    if (const auto* i = std::get_if<int64_t>(&data_)) {
        return *i >= 0 ? static_cast<uint64_t>(*i) : fallback;
    }
    if (const auto* d = std::get_if<double>(&data_)) {
        return *d >= 0.0 ? static_cast<uint64_t>(*d) : fallback;
    }
    return fallback;
}

double Value::as_double(double fallback) const noexcept {
    if (const auto* d = std::get_if<double>(&data_)) return *d;
    if (const auto* i = std::get_if<int64_t>(&data_)) return static_cast<double>(*i);
    if (const auto* u = std::get_if<uint64_t>(&data_)) return static_cast<double>(*u);
    return fallback;
}

std::string Value::as_string(std::string_view fallback) const {
    if (const auto* s = std::get_if<std::string>(&data_)) return *s;
    return std::string(fallback);
}

const std::string* Value::try_string() const noexcept {
    return std::get_if<std::string>(&data_);
}

const Value::Array* Value::try_array() const noexcept {
    return std::get_if<Array>(&data_);
}

Value::Array* Value::try_array() noexcept {
    return std::get_if<Array>(&data_);
}

const Value::Object* Value::try_object() const noexcept {
    return std::get_if<Object>(&data_);
}

Value::Object* Value::try_object() noexcept {
    return std::get_if<Object>(&data_);
}

size_t Value::size() const noexcept {
    if (const auto* a = std::get_if<Array>(&data_)) return a->size();
    if (const auto* o = std::get_if<Object>(&data_)) return o->size();
    if (const auto* s = std::get_if<std::string>(&data_)) return s->size();
    return 0;
}

void Value::push_back(Value v) {
    if (!std::holds_alternative<Array>(data_)) {
        data_ = Array{};
    }
    std::get<Array>(data_).push_back(std::move(v));
}

void Value::set_in_object(Object& obj, std::string_view key, Value val) {
    for (auto& [k, v] : obj) {
        if (k == key) {
            v = std::move(val);
            return;
        }
    }
    obj.emplace_back(std::string(key), std::move(val));
}

bool Value::contains(std::string_view key) const noexcept {
    return find(key) != nullptr;
}

const Value* Value::find(std::string_view key) const noexcept {
    const auto* o = std::get_if<Object>(&data_);
    if (!o) return nullptr;
    for (const auto& [k, v] : *o) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value* Value::find(std::string_view key) noexcept {
    auto* o = std::get_if<Object>(&data_);
    if (!o) return nullptr;
    for (auto& [k, v] : *o) {
        if (k == key) return &v;
    }
    return nullptr;
}

Value& Value::operator[](std::string_view key) {
    if (!std::holds_alternative<Object>(data_)) {
        data_ = Object{};
    }
    auto& obj = std::get<Object>(data_);
    for (auto& [k, v] : obj) {
        if (k == key) return v;
    }
    obj.emplace_back(std::string(key), Value{});
    return obj.back().second;
}

const Value& Value::at_or_null(std::string_view key) const noexcept {
    static const Value kNull{};
    const Value* p = find(key);
    return p ? *p : kNull;
}

bool Value::erase(std::string_view key) {
    auto* o = std::get_if<Object>(&data_);
    if (!o) return false;
    const auto it = std::find_if(o->begin(), o->end(), [&](const auto& kv) { return kv.first == key; });
    if (it == o->end()) return false;
    o->erase(it);
    return true;
}

bool Value::operator==(const Value& other) const noexcept {
    if (is_int() && other.is_int()) {
        if (type() == Type::Int64 && other.type() == Type::Uint64) {
            const int64_t a = std::get<int64_t>(data_);
            return a >= 0 && static_cast<uint64_t>(a) == std::get<uint64_t>(other.data_);
        }
        if (type() == Type::Uint64 && other.type() == Type::Int64) {
            const int64_t b = std::get<int64_t>(other.data_);
            return b >= 0 && std::get<uint64_t>(data_) == static_cast<uint64_t>(b);
        }
    }
    return data_ == other.data_;
}

std::string Value::dump(int indent) const {
    std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> doc(
        yyjson_mut_doc_new(nullptr), &yyjson_mut_doc_free);
    if (!doc) return "null";
    yyjson_mut_val* root = to_yyjson_mut(doc.get(), *this);
    yyjson_mut_doc_set_root(doc.get(), root);

    const yyjson_write_flag flags = (indent > 0) ? YYJSON_WRITE_PRETTY_TWO_SPACES : YYJSON_WRITE_NOFLAG;
    size_t len = 0;
    yyjson_write_err err{};
    char* str = yyjson_mut_write_opts(doc.get(), flags, nullptr, &len, &err);
    if (!str) return "null";
    std::string out(str, len);
    std::free(str);
    return out;
}

std::expected<Value, std::string> parse(std::string_view text) {
    auto doc = parse_yyjson_doc(text);
    if (!doc) return std::unexpected(doc.error());
    return from_yyjson_val(yyjson_doc_get_root(doc->get()));
}

// ============================================================================
// Direct zero-copy yyjson hot-path parsers for Mihomo API & WebSocket frames
// ============================================================================

std::expected<domain::ConnectionsSnapshot, std::string> parse_connections_json(std::string_view raw) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Connections JSON root is not an object");
    }

    domain::ConnectionsSnapshot snap;
    snap.download_total = yy_u64(yyjson_obj_get(root, "downloadTotal"), 0);
    snap.upload_total = yy_u64(yyjson_obj_get(root, "uploadTotal"), 0);

    yyjson_val* arr = yyjson_obj_get(root, "connections");
    if (arr && yyjson_is_arr(arr)) {
        snap.connections.reserve(yyjson_arr_size(arr));
        size_t idx = 0;
        size_t max = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(arr, idx, max, item) {
            if (!yyjson_is_obj(item)) continue;
            domain::ActiveConnection conn;
            conn.id = yy_str(yyjson_obj_get(item, "id"));
            conn.rule = yy_str(yyjson_obj_get(item, "rule"));
            conn.rule_payload = yy_str(yyjson_obj_get(item, "rulePayload"));
            conn.upload = yy_u64(yyjson_obj_get(item, "upload"), 0);
            conn.download = yy_u64(yyjson_obj_get(item, "download"), 0);
            conn.start = yy_str(yyjson_obj_get(item, "start"));

            if (yyjson_val* meta = yyjson_obj_get(item, "metadata"); meta && yyjson_is_obj(meta)) {
                conn.process = yy_str(yyjson_obj_get(meta, "process"));
                if (conn.process.empty()) {
                    const std::string_view ppath = yy_str_sv(yyjson_obj_get(meta, "processPath"));
                    if (!ppath.empty()) {
                        const auto sep = ppath.find_last_of("\\/");
                        conn.process = std::string((sep == std::string_view::npos) ? ppath : ppath.substr(sep + 1));
                    }
                }
                conn.host = yy_str(yyjson_obj_get(meta, "host"));
                conn.destination_ip = yy_str(yyjson_obj_get(meta, "destinationIP"));
                conn.destination_port = yy_str(yyjson_obj_get(meta, "destinationPort"));
                conn.network = yy_str(yyjson_obj_get(meta, "network"));
                conn.conn_type = yy_str(yyjson_obj_get(meta, "type"));
            }

            if (yyjson_val* ch = yyjson_obj_get(item, "chains"); ch && yyjson_is_arr(ch)) {
                conn.chains.reserve(yyjson_arr_size(ch));
                size_t ci = 0;
                size_t cm = 0;
                yyjson_val* ce = nullptr;
                yyjson_arr_foreach(ch, ci, cm, ce) {
                    if (yyjson_is_str(ce)) {
                        conn.chains.emplace_back(yy_str_sv(ce));
                    }
                }
            }
            snap.connections.push_back(std::move(conn));
        }
    }
    return snap;
}

std::expected<domain::TrafficTick, std::string> parse_traffic_json(std::string_view raw) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Traffic JSON root is not an object");
    }
    return domain::TrafficTick{
        yy_u64(yyjson_obj_get(root, "up"), 0),
        yy_u64(yyjson_obj_get(root, "down"), 0),
    };
}

std::expected<domain::LogEntry, std::string> parse_log_json(
    std::string_view raw,
    int64_t timestamp_secs) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Log JSON root is not an object");
    }
    return domain::LogEntry{
        domain::parse_log_level(yy_str_sv(yyjson_obj_get(root, "type"))),
        yy_str(yyjson_obj_get(root, "payload")),
        timestamp_secs,
    };
}

std::expected<domain::ProxiesSnapshot, std::string> parse_proxies_json(std::string_view raw) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Proxies JSON root is not an object");
    }

    domain::ProxiesSnapshot snap;
    yyjson_val* proxies = yyjson_obj_get(root, "proxies");
    if (!proxies || !yyjson_is_obj(proxies)) {
        return snap;
    }

    std::vector<std::string> global_order;
    if (yyjson_val* g = yyjson_obj_get(proxies, "GLOBAL"); g && yyjson_is_obj(g)) {
        if (yyjson_val* arr = yyjson_obj_get(g, "all"); arr && yyjson_is_arr(arr)) {
            global_order.reserve(yyjson_arr_size(arr));
            size_t gi = 0;
            size_t gm = 0;
            yyjson_val* ge = nullptr;
            yyjson_arr_foreach(arr, gi, gm, ge) {
                if (yyjson_is_str(ge)) {
                    global_order.emplace_back(yy_str_sv(ge));
                }
            }
        }
    }

    snap.nodes.reserve(yyjson_obj_size(proxies));

    size_t idx = 0;
    size_t max = 0;
    yyjson_val* k = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(proxies, idx, max, k, val) {
        if (!yyjson_is_obj(val)) continue;
        std::string name = yy_str(k);
        std::string raw_type = yy_str(yyjson_obj_get(val, "type"));
        const bool udp = yy_bool(yyjson_obj_get(val, "udp"), false);
        const auto delay_ms = yy_last_history_delay(val);

        snap.nodes.insert_or_assign(name, domain::ProxyNode{name, raw_type, udp, delay_ms});

        if (yyjson_val* all_arr = yyjson_obj_get(val, "all"); all_arr && yyjson_is_arr(all_arr)) {
            domain::ProxyGroup grp;
            grp.name = std::move(name);
            grp.group_type = domain::ProxyGroupType::from_api_str(raw_type);
            grp.now = yy_str(yyjson_obj_get(val, "now"));
            grp.hidden = yy_bool(yyjson_obj_get(val, "hidden"), false);
            grp.fixed = yy_str(yyjson_obj_get(val, "fixed"));
            grp.all.reserve(yyjson_arr_size(all_arr));
            size_t ai = 0;
            size_t am = 0;
            yyjson_val* ae = nullptr;
            yyjson_arr_foreach(all_arr, ai, am, ae) {
                if (yyjson_is_str(ae)) {
                    grp.all.emplace_back(yy_str_sv(ae));
                }
            }
            snap.groups.push_back(std::move(grp));
        }
    }

    std::sort(snap.groups.begin(), snap.groups.end(), [&](const domain::ProxyGroup& a, const domain::ProxyGroup& b) {
        const auto ra = group_sort_rank(a.name, global_order);
        const auto rb = group_sort_rank(b.name, global_order);
        if (ra != rb) return ra < rb;
        return a.name < b.name;
    });

    return snap;
}

std::expected<std::vector<domain::RuleItem>, std::string> parse_rules_json(std::string_view raw) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Rules JSON root is not an object");
    }

    std::vector<domain::RuleItem> out;
    if (yyjson_val* arr = yyjson_obj_get(root, "rules"); arr && yyjson_is_arr(arr)) {
        out.reserve(yyjson_arr_size(arr));
        size_t idx = 0;
        size_t max = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(arr, idx, max, item) {
            if (!yyjson_is_obj(item)) continue;
            out.push_back(domain::RuleItem{
                yy_str(yyjson_obj_get(item, "type")),
                yy_str(yyjson_obj_get(item, "payload")),
                yy_str(yyjson_obj_get(item, "proxy")),
            });
        }
    }
    return out;
}

std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
parse_group_delay_json(std::string_view raw) {
    auto doc = parse_yyjson_doc(raw);
    if (!doc) return std::unexpected(doc.error());
    yyjson_val* root = yyjson_doc_get_root(doc->get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("Group delay JSON root is not an object");
    }

    ankerl::unordered_dense::map<std::string, uint32_t> delays;
    delays.reserve(yyjson_obj_size(root));
    size_t idx = 0;
    size_t max = 0;
    yyjson_val* k = nullptr;
    yyjson_val* val = nullptr;
    yyjson_obj_foreach(root, idx, max, k, val) {
        if (yyjson_is_num(val)) {
            delays.insert_or_assign(yy_str(k), static_cast<uint32_t>(yy_u64(val, 0)));
        }
    }
    return delays;
}

// ============================================================================
// Domain JSON Codecs
// ============================================================================

Value to_json(const domain::CustomRule& rule) {
    return Value::object({
        {"rule_type", rule.rule_type},
        {"payload", rule.payload},
        {"policy", rule.policy},
        {"enabled", rule.enabled},
    });
}

domain::CustomRule custom_rule_from_json(const Value& v) {
    domain::CustomRule r;
    r.rule_type = v.at_or_null("rule_type").as_string();
    r.payload = v.at_or_null("payload").as_string();
    r.policy = v.at_or_null("policy").as_string();
    r.enabled = v.contains("enabled") ? v.at_or_null("enabled").as_bool(true) : true;
    return r;
}

Value to_json(const domain::RulePackConfig& pack) {
    return Value::object({
        {"id", pack.id},
        {"mode", domain::to_api_str(pack.mode)},
        {"policy_override", pack.policy_override},
    });
}

domain::RulePackConfig rule_pack_config_from_json(const Value& v) {
    domain::RulePackConfig p;
    p.id = v.at_or_null("id").as_string();
    p.mode = domain::parse_rule_pack_mode(v.at_or_null("mode").as_string("off"));
    p.policy_override = v.at_or_null("policy_override").as_string();
    return p;
}

Value to_json(const domain::TunScopeEntry& entry) {
    return Value::object({
        {"kind", domain::to_api_str(entry.kind)},
        {"value", entry.value},
        {"note", entry.note},
    });
}

domain::TunScopeEntry tun_scope_entry_from_json(const Value& v) {
    domain::TunScopeEntry e;
    e.kind = domain::parse_tun_scope_entry_kind(v.at_or_null("kind").as_string("process"));
    e.value = v.at_or_null("value").as_string();
    e.note = v.at_or_null("note").as_string();
    return e;
}

Value to_json(const domain::DnsUpstreamEntry& entry) {
    return Value::object({
        {"id", entry.id},
        {"name", entry.name},
        {"address", entry.address},
        {"protocol_tag", entry.protocol_tag},
        {"is_domestic", entry.is_domestic},
        {"enabled", entry.enabled},
        {"builtin", entry.builtin},
    });
}

domain::DnsUpstreamEntry dns_upstream_entry_from_json(const Value& v) {
    domain::DnsUpstreamEntry e;
    if (!v.is_object()) return e;
    e.id = v.at_or_null("id").as_string();
    e.name = v.at_or_null("name").as_string();
    e.address = v.at_or_null("address").as_string();
    e.protocol_tag = v.at_or_null("protocol_tag").as_string("DoH");
    e.is_domestic = v.contains("is_domestic") ? v.at_or_null("is_domestic").as_bool(true) : true;
    e.enabled = v.contains("enabled") ? v.at_or_null("enabled").as_bool(true) : true;
    e.builtin = v.contains("builtin") ? v.at_or_null("builtin").as_bool(false) : false;
    return e;
}

Value to_json(const domain::DnsConfig& cfg) {
    Value dom = Value::array();
    for (const auto& u : cfg.domestic_upstreams) dom.push_back(to_json(u));
    Value ovs = Value::array();
    for (const auto& u : cfg.overseas_upstreams) ovs.push_back(to_json(u));
    Value fip = Value::array();
    for (const auto& f : cfg.fake_ip_filter) fip.push_back(f);
    return Value::object({
        {"takeover_enabled", cfg.takeover_enabled},
        {"enhanced_mode", domain::to_api_str(cfg.enhanced_mode)},
        {"respect_rules", cfg.respect_rules},
        {"strategy", domain::to_api_str(cfg.strategy)},
        {"domestic_upstreams", std::move(dom)},
        {"overseas_upstreams", std::move(ovs)},
        {"fake_ip_filter", std::move(fip)},
    });
}

domain::DnsConfig dns_config_from_json(const Value& v) {
    domain::DnsConfig cfg;
    if (!v.is_object()) return cfg;
    if (const auto* p = v.find("takeover_enabled"); p && p->is_bool()) cfg.takeover_enabled = p->as_bool();
    if (const auto* p = v.find("enhanced_mode"); p && p->is_string()) {
        cfg.enhanced_mode = domain::parse_dns_enhanced_mode(p->as_string("fake-ip"));
    }
    if (const auto* p = v.find("respect_rules"); p && p->is_bool()) cfg.respect_rules = p->as_bool();
    if (const auto* p = v.find("strategy"); p && p->is_string()) {
        cfg.strategy = domain::parse_dns_routing_strategy(p->as_string("smart"));
    }
    if (const auto* p = v.find("domestic_upstreams"); p && p->is_array()) {
        cfg.domestic_upstreams.clear();
        for (const auto& item : *p->try_array()) {
            auto e = dns_upstream_entry_from_json(item);
            if (!domain::trim_sv(e.address).empty()) {
                e.is_domestic = true;
                cfg.domestic_upstreams.push_back(std::move(e));
            }
        }
    }
    if (const auto* p = v.find("overseas_upstreams"); p && p->is_array()) {
        cfg.overseas_upstreams.clear();
        for (const auto& item : *p->try_array()) {
            auto e = dns_upstream_entry_from_json(item);
            if (!domain::trim_sv(e.address).empty()) {
                e.is_domestic = false;
                cfg.overseas_upstreams.push_back(std::move(e));
            }
        }
    }
    if (const auto* p = v.find("fake_ip_filter"); p && p->is_array()) {
        cfg.fake_ip_filter.clear();
        for (const auto& item : *p->try_array()) {
            std::string s = domain::trim_copy(item.as_string());
            if (!s.empty()) cfg.fake_ip_filter.push_back(std::move(s));
        }
    }
    return cfg;
}

Value to_json(const domain::SubscriptionSource& src) {
    return Value::object({
        {"id", src.id},
        {"name", src.name},
        {"role", domain::to_api_str(src.role)},
        {"yaml_content", src.yaml_content},
        {"health_unusable", src.health_unusable},
    });
}

domain::SubscriptionSource subscription_source_from_json(const Value& v) {
    domain::SubscriptionSource s;
    if (!v.is_object()) return s;
    s.id = v.at_or_null("id").as_string();
    s.name = v.at_or_null("name").as_string();
    s.role = domain::parse_subscription_fusion_role(v.at_or_null("role").as_string("primary"));
    s.yaml_content = v.at_or_null("yaml_content").as_string();
    s.health_unusable = v.at_or_null("health_unusable").as_bool(false);
    return s;
}

Value to_json(const domain::WebDavConfig& cfg) {
    return Value::object({
        {"enabled", cfg.enabled},
        {"auto_sync", cfg.auto_sync},
        {"url", cfg.url},
        {"username", cfg.username},
        {"password_encrypted", cfg.password_encrypted},
        {"last_synced_unix", cfg.last_synced_unix},
        {"last_synced_sha256", cfg.last_synced_sha256},
        {"last_synced_etag", cfg.last_synced_etag},
        {"last_local_sha256", cfg.last_local_sha256},
        {"scheduled_sync", cfg.scheduled_sync},
        {"sync_interval_hours", static_cast<uint64_t>(std::clamp<uint32_t>(cfg.sync_interval_hours, 1, 720))},
        {"sync_profiles", cfg.sync_profiles},
        {"sync_rules", cfg.sync_rules},
        {"sync_dns", cfg.sync_dns},
        {"sync_local_settings", cfg.sync_local_settings},
    });
}

domain::WebDavConfig webdav_config_from_json(const Value& v) {
    domain::WebDavConfig cfg;
    if (!v.is_object()) return cfg;
    cfg.enabled = v.at_or_null("enabled").as_bool(false);
    cfg.auto_sync = v.at_or_null("auto_sync").as_bool(false);
    cfg.url = v.at_or_null("url").as_string();
    cfg.username = v.at_or_null("username").as_string();
    cfg.password_encrypted = v.at_or_null("password_encrypted").as_string();
    if (cfg.password_encrypted.empty()) {
        cfg.password_encrypted = v.at_or_null("password_dpapi").as_string();
    }
    cfg.last_synced_unix = v.at_or_null("last_synced_unix").as_i64(0);
    cfg.last_synced_sha256 = v.at_or_null("last_synced_sha256").as_string();
    cfg.last_synced_etag = v.at_or_null("last_synced_etag").as_string();
    cfg.last_local_sha256 = v.at_or_null("last_local_sha256").as_string();
    cfg.scheduled_sync = v.at_or_null("scheduled_sync").as_bool(false);
    if (const auto* p = v.find("sync_interval_hours"); p && p->is_number()) {
        cfg.sync_interval_hours = static_cast<uint32_t>(std::clamp<uint64_t>(p->as_u64(6), 1, 720));
    }
    if (const auto* p = v.find("sync_profiles"); p && p->is_bool()) cfg.sync_profiles = p->as_bool();
    if (const auto* p = v.find("sync_rules"); p && p->is_bool()) cfg.sync_rules = p->as_bool();
    if (const auto* p = v.find("sync_dns"); p && p->is_bool()) cfg.sync_dns = p->as_bool();
    if (const auto* p = v.find("sync_local_settings"); p && p->is_bool()) cfg.sync_local_settings = p->as_bool();
    return cfg;
}

Value to_json(const domain::ProfileHealthStatus& health) {
    return Value::object({
        {"kind", domain::to_api_str(health.kind)},
        {"headline_zh", health.headline_zh},
        {"headline_en", health.headline_en},
        {"checked_at_unix", health.checked_at_unix},
    });
}

domain::ProfileHealthStatus profile_health_from_json(const Value& v) {
    domain::ProfileHealthStatus h;
    if (!v.is_object()) return h;
    h.kind = domain::parse_profile_health_kind(v.at_or_null("kind").as_string("healthy"));
    h.headline_zh = v.at_or_null("headline_zh").as_string();
    h.headline_en = v.at_or_null("headline_en").as_string();
    h.checked_at_unix = v.at_or_null("checked_at_unix").as_i64(0);
    return h;
}

Value to_json(const domain::AppSettings& s) {
    Value rules = Value::array();
    for (const auto& r : s.custom_rules) {
        rules.push_back(to_json(r));
    }
    Value packs = Value::array();
    for (const auto& p : domain::normalize_rule_pack_configs(s.rule_packs)) {
        packs.push_back(to_json(p));
    }
    Value tun_entries = Value::array();
    for (const auto& e : s.tun_scope_entries) {
        tun_entries.push_back(to_json(e));
    }
    return Value::object({
        {"mixed_port", static_cast<uint64_t>(s.mixed_port)},
        {"allow_lan", s.allow_lan},
        {"mode", domain::to_api_str(s.mode)},
        {"tun_enabled", s.tun_enabled},
        {"tun_stack", domain::to_api_str(s.tun_stack)},
        {"system_proxy_enabled", s.system_proxy_enabled},
        {"system_proxy_guard", s.system_proxy_guard},
        {"system_proxy_bypass", s.system_proxy_bypass},
        {"socks_port_enabled", s.socks_port_enabled},
        {"socks_port", static_cast<uint64_t>(s.socks_port)},
        {"http_port_enabled", s.http_port_enabled},
        {"http_port", static_cast<uint64_t>(s.http_port)},
        {"ipv6_enabled", s.ipv6_enabled},
        {"tcp_concurrent", s.tcp_concurrent},
        {"sniffer_enabled", s.sniffer_enabled},
        {"find_process_mode", domain::to_api_str(s.find_process_mode)},
        {"node_default_client_fingerprint", s.global_client_fingerprint},
        {"tun_strict_route", s.tun_strict_route},
        {"tun_mtu", static_cast<uint64_t>(std::clamp<uint16_t>(s.tun_mtu, 1280, 9000))},
        {"latency_test_url", s.latency_test_url},
        {"latency_timeout_ms", static_cast<uint64_t>(s.latency_timeout_ms)},
        {"unified_delay", s.unified_delay},
        {"core_path", s.core_path ? Value(cbase::path_to_utf8(*s.core_path)) : Value(nullptr)},
        {"active_profile_id", s.active_profile_id ? Value(*s.active_profile_id) : Value(nullptr)},
        {"auto_start_core", s.auto_start_core},
        {"close_to_tray", s.close_to_tray},
        {"autostart", s.autostart},
        {"silent_start", s.silent_start},
        {"language", domain::to_api_str(s.language)},
        {"appearance_mode", domain::to_api_str(s.appearance_mode)},
        {"theme_preset", s.theme_preset},
        {"sidebar_mode", static_cast<uint64_t>(s.sidebar_mode)},
        {"custom_rules", std::move(rules)},
        {"rule_packs", std::move(packs)},
        {"tun_scope_mode", domain::to_api_str(s.tun_scope_mode)},
        {"tun_scope_entries", std::move(tun_entries)},
        {"yaml_override", s.yaml_override},
        {"auto_close_old_connections", s.auto_close_old_connections},
        {"hide_unavailable_nodes", s.hide_unavailable_nodes},
        {"register_clash_scheme", s.register_clash_scheme},
        {"preflight_canary_enabled", s.preflight_canary_enabled},
        {"multi_sub_fusion_enabled", s.multi_sub_fusion_enabled},
        {"sticky_guard_mode", domain::to_api_str(s.sticky_guard_mode)},
        {"region_lock_scope", domain::to_api_str(s.region_lock_scope)},
        {"region_lock_switch", domain::to_api_str(s.region_lock_switch)},
        {"region_lock_exhausted", domain::to_api_str(s.region_lock_exhausted)},
        {"sticky_target_region", s.sticky_target_region},
        {"primary_locked_region", s.primary_locked_region},
        {"sticky_allowed_regions", s.sticky_allowed_regions},
        {"smart_switch_tolerance_ms", static_cast<uint64_t>(s.smart_switch_tolerance_ms)},
        {"auto_update_subscriptions", s.auto_update_subscriptions},
        {"subscription_update_interval_hours", static_cast<uint64_t>(std::clamp<uint32_t>(s.subscription_update_interval_hours, 1, 720))},
        {"auto_failover_backup", s.auto_failover_backup},
        {"auto_check_app_update", s.auto_check_app_update},
        {"app_update_interval_hours", static_cast<uint64_t>(std::clamp<uint32_t>(s.app_update_interval_hours, 1, 720))},
        {"last_update_check_unix", s.last_update_check_unix},
        {"update_etag", s.update_etag},
        {"skipped_update_version", s.skipped_update_version},
        {"auto_update_geodata", s.auto_update_geodata},
        {"geodata_update_interval_hours", static_cast<uint64_t>(std::clamp<uint32_t>(s.geodata_update_interval_hours, 1, 720))},
        {"core_log_level", domain::to_api_str(s.core_log_level)},
        {"dns", to_json(s.dns)},
        {"custom_rules_enabled", s.custom_rules_enabled},
        {"builtin_rules_enabled", s.builtin_rules_enabled},
        {"subscription_rules_enabled", s.subscription_rules_enabled},
        {"localize_terms", s.localize_terms},
        {"builtin_view_mode", domain::to_api_str(s.builtin_view_mode)},
        {"builtin_detail_level", domain::to_api_str(s.builtin_detail_level)},
        {"onboarding_completed", s.onboarding_completed},
        {"webdav", to_json(s.webdav)},
    });
}

domain::AppSettings app_settings_from_json(const Value& v, domain::TargetPlatform platform) {
    domain::AppSettings s;
    // Apply platform defaults before decoding individual saved overrides.
    if (platform == domain::TargetPlatform::Android) {
        s.tun_stack = domain::TunStack::GVisor;
        s.find_process_mode = domain::FindProcessMode::Always;
    }
    if (!v.is_object()) return s;
    if (const auto* p = v.find("mixed_port"); p && p->is_number()) {
        const auto port = p->as_u64(7897);
        if (port > 0 && port <= 65535) s.mixed_port = static_cast<uint16_t>(port);
    }
    if (const auto* p = v.find("allow_lan"); p && p->is_bool()) s.allow_lan = p->as_bool();
    if (const auto* p = v.find("mode"); p && p->is_string()) s.mode = domain::parse_proxy_mode(p->as_string());
    if (const auto* p = v.find("tun_enabled"); p && p->is_bool()) s.tun_enabled = p->as_bool();
    if (const auto* p = v.find("tun_stack"); p && p->is_string()) s.tun_stack = domain::parse_tun_stack(p->as_string("mixed"));
    if (const auto* p = v.find("system_proxy_enabled"); p && p->is_bool()) s.system_proxy_enabled = p->as_bool();
    if (const auto* p = v.find("system_proxy_guard"); p && p->is_bool()) s.system_proxy_guard = p->as_bool();
    if (const auto* p = v.find("system_proxy_bypass"); p && p->is_string()) s.system_proxy_bypass = p->as_string();
    if (const auto* p = v.find("socks_port_enabled"); p && p->is_bool()) s.socks_port_enabled = p->as_bool();
    if (const auto* p = v.find("socks_port"); p && p->is_number()) {
        const auto port = p->as_u64(7898);
        if (port > 0 && port <= 65535) s.socks_port = static_cast<uint16_t>(port);
    }
    if (const auto* p = v.find("http_port_enabled"); p && p->is_bool()) s.http_port_enabled = p->as_bool();
    if (const auto* p = v.find("http_port"); p && p->is_number()) {
        const auto port = p->as_u64(7899);
        if (port > 0 && port <= 65535) s.http_port = static_cast<uint16_t>(port);
    }
    if (const auto* p = v.find("ipv6_enabled"); p && p->is_bool()) s.ipv6_enabled = p->as_bool();
    if (const auto* p = v.find("tcp_concurrent"); p && p->is_bool()) s.tcp_concurrent = p->as_bool();
    if (const auto* p = v.find("sniffer_enabled"); p && p->is_bool()) s.sniffer_enabled = p->as_bool();
    if (const auto* p = v.find("find_process_mode"); p && p->is_string()) {
        s.find_process_mode = domain::parse_find_process_mode(p->as_string("strict"));
    }
    if (const auto* p = v.find("node_default_client_fingerprint"); p && p->is_string()) {
        const auto& fingerprint = *p->try_string();
        if (std::ranges::contains(domain::kClientFingerprints, fingerprint)) s.global_client_fingerprint = fingerprint;
    }
    if (const auto* p = v.find("tun_strict_route"); p && p->is_bool()) s.tun_strict_route = p->as_bool();
    if (const auto* p = v.find("tun_mtu"); p && p->is_number()) {
        s.tun_mtu = static_cast<uint16_t>(std::clamp<uint64_t>(p->as_u64(9000), 1280, 9000));
    }
    if (const auto* p = v.find("latency_test_url"); p && p->is_string()) s.latency_test_url = p->as_string();
    if (const auto* p = v.find("latency_timeout_ms"); p && p->is_number()) {
        s.latency_timeout_ms = static_cast<uint32_t>(p->as_u64(5000));
    }
    if (const auto* p = v.find("unified_delay"); p && p->is_bool()) s.unified_delay = p->as_bool();
    if (const auto* p = v.find("core_path"); p && p->is_string()) {
        const std::string cp = p->as_string();
        if (!cp.empty()) {
            s.core_path = cbase::path_from_utf8(cp);
        }
    }
    if (const auto* p = v.find("active_profile_id"); p && p->is_string()) {
        std::string id = p->as_string();
        if (!id.empty()) s.active_profile_id = std::move(id);
    }
    if (const auto* p = v.find("auto_start_core"); p && p->is_bool()) s.auto_start_core = p->as_bool();
    if (const auto* p = v.find("close_to_tray"); p && p->is_bool()) s.close_to_tray = p->as_bool();
    if (const auto* p = v.find("autostart"); p && p->is_bool()) s.autostart = p->as_bool();
    if (const auto* p = v.find("silent_start"); p && p->is_bool()) s.silent_start = p->as_bool();
    if (const auto* p = v.find("language"); p && p->is_string()) s.language = domain::parse_language(p->as_string("system"));
    if (const auto* p = v.find("appearance_mode"); p && p->is_string()) {
        s.appearance_mode = domain::parse_appearance_mode(p->as_string("system"));
    }
    if (const auto* p = v.find("theme_preset"); p && p->is_string()) s.theme_preset = p->as_string("Fluent");
    if (const auto* p = v.find("sidebar_mode"); p && p->is_number()) {
        s.sidebar_mode = domain::parse_sidebar_mode(p->as_u64(0));
    }
    if (const auto* p = v.find("custom_rules"); p && p->is_array()) {
        for (const auto& item : *p->try_array()) {
            s.custom_rules.push_back(custom_rule_from_json(item));
        }
    }
    if (const auto* p = v.find("rule_packs"); p && p->is_array()) {
        std::vector<domain::RulePackConfig> raw_packs;
        for (const auto& item : *p->try_array()) {
            raw_packs.push_back(rule_pack_config_from_json(item));
        }
        s.rule_packs = domain::normalize_rule_pack_configs(raw_packs);
    }
    if (const auto* p = v.find("tun_scope_mode"); p && p->is_string()) {
        s.tun_scope_mode = domain::parse_tun_scope_mode(p->as_string());
    }
    if (const auto* p = v.find("tun_scope_entries"); p && p->is_array()) {
        for (const auto& item : *p->try_array()) {
            auto e = tun_scope_entry_from_json(item);
            if (!domain::trim_sv(e.value).empty()) {
                s.tun_scope_entries.push_back(std::move(e));
            }
        }
    }
    if (const auto* p = v.find("yaml_override"); p && p->is_string()) s.yaml_override = p->as_string();
    if (const auto* p = v.find("auto_close_old_connections"); p && p->is_bool()) {
        s.auto_close_old_connections = p->as_bool();
    }
    if (const auto* p = v.find("hide_unavailable_nodes"); p && p->is_bool()) {
        s.hide_unavailable_nodes = p->as_bool();
    }
    if (const auto* p = v.find("register_clash_scheme"); p && p->is_bool()) {
        s.register_clash_scheme = p->as_bool();
    }
    if (const auto* p = v.find("preflight_canary_enabled"); p && p->is_bool()) {
        s.preflight_canary_enabled = p->as_bool();
    }
    if (const auto* p = v.find("multi_sub_fusion_enabled"); p && p->is_bool()) {
        s.multi_sub_fusion_enabled = p->as_bool();
    }
    const bool has_legacy_sticky = v.find("sticky_guard_mode") != nullptr;
    if (const auto* p = v.find("sticky_guard_mode"); p && p->is_string()) {
        s.sticky_guard_mode = domain::parse_sticky_guard_mode(p->as_string("same_region"));
    }
    if (const auto* p = v.find("region_lock_scope"); p && p->is_string()) {
        s.region_lock_scope = domain::parse_region_lock_scope(p->as_string("current_sub"));
    } else if (has_legacy_sticky) {
        if (s.sticky_guard_mode == domain::StickyGuardMode::Off) {
            s.region_lock_scope = domain::RegionLockScope::Off;
        } else {
            s.region_lock_scope = s.multi_sub_fusion_enabled
                                      ? domain::RegionLockScope::CrossSubscription
                                      : domain::RegionLockScope::CurrentSubscription;
            if (s.sticky_guard_mode == domain::StickyGuardMode::StrictPin) {
                s.region_lock_switch = domain::RegionLockSwitchMode::FailoverOnly;
                s.region_lock_exhausted = domain::RegionLockExhaustedPolicy::StrictBlock;
            }
        }
    }
    if (const auto* p = v.find("region_lock_switch"); p && p->is_string()) {
        s.region_lock_switch = domain::parse_region_lock_switch(p->as_string("failover"));
    }
    if (const auto* p = v.find("region_lock_exhausted"); p && p->is_string()) {
        s.region_lock_exhausted = domain::parse_region_lock_exhausted(p->as_string("strict_block"));
    }
    if (const auto* p = v.find("sticky_target_region"); p && p->is_string()) {
        s.sticky_target_region = domain::trim_copy(p->as_string());
    }
    if (const auto* p = v.find("primary_locked_region"); p && p->is_string()) {
        s.primary_locked_region = domain::trim_copy(p->as_string());
    }
    if (const auto* p = v.find("sticky_allowed_regions"); p && p->is_string()) {
        std::string regs = domain::trim_copy(p->as_string());
        if (!regs.empty()) s.sticky_allowed_regions = std::move(regs);
    }
    if (const auto* p = v.find("smart_switch_tolerance_ms"); p && p->is_number()) {
        s.smart_switch_tolerance_ms = static_cast<uint32_t>(std::clamp<uint64_t>(p->as_u64(120), 50, 500));
    }
    if (const auto* p = v.find("auto_update_subscriptions"); p && p->is_bool()) {
        s.auto_update_subscriptions = p->as_bool();
    }
    if (const auto* p = v.find("subscription_update_interval_hours"); p && p->is_number()) {
        s.subscription_update_interval_hours = static_cast<uint32_t>(std::clamp<uint64_t>(p->as_u64(24), 1, 720));
    }
    if (const auto* p = v.find("auto_failover_backup"); p && p->is_bool()) {
        s.auto_failover_backup = p->as_bool();
    }
    if (const auto* p = v.find("auto_check_app_update"); p && p->is_bool()) {
        s.auto_check_app_update = p->as_bool();
    }
    if (const auto* p = v.find("app_update_interval_hours"); p && p->is_number()) {
        s.app_update_interval_hours = static_cast<uint32_t>(std::clamp<uint64_t>(p->as_u64(24), 1, 720));
    }
    if (const auto* p = v.find("last_update_check_unix"); p && p->is_number()) {
        s.last_update_check_unix = p->as_i64(0);
    }
    if (const auto* p = v.find("update_etag"); p && p->is_string()) {
        s.update_etag = p->as_string();
    }
    if (const auto* p = v.find("skipped_update_version"); p && p->is_string()) {
        s.skipped_update_version = p->as_string();
    }
    if (const auto* p = v.find("auto_update_geodata"); p && p->is_bool()) {
        s.auto_update_geodata = p->as_bool();
    }
    if (const auto* p = v.find("geodata_update_interval_hours"); p && p->is_number()) {
        s.geodata_update_interval_hours = static_cast<uint32_t>(std::clamp<uint64_t>(p->as_u64(72), 1, 720));
    }
    if (const auto* p = v.find("core_log_level"); p && p->is_string()) {
        s.core_log_level = domain::parse_log_level(p->as_string("info"));
    }
    if (const auto* p = v.find("dns"); p && p->is_object()) {
        s.dns = dns_config_from_json(*p);
    }
    if (const auto* p = v.find("custom_rules_enabled"); p && p->is_bool()) {
        s.custom_rules_enabled = p->as_bool();
    }
    if (const auto* p = v.find("builtin_rules_enabled"); p && p->is_bool()) {
        s.builtin_rules_enabled = p->as_bool();
    }
    if (const auto* p = v.find("subscription_rules_enabled"); p && p->is_bool()) {
        s.subscription_rules_enabled = p->as_bool();
    }
    if (const auto* p = v.find("localize_terms"); p && p->is_bool()) {
        s.localize_terms = p->as_bool();
    }
    if (const auto* p = v.find("builtin_view_mode"); p && p->is_string()) {
        s.builtin_view_mode = domain::parse_builtin_view_mode(p->as_string("cards"));
    }
    if (const auto* p = v.find("builtin_detail_level"); p && p->is_string()) {
        s.builtin_detail_level = domain::parse_builtin_detail_level(p->as_string("compact"));
    }
    if (const auto* p = v.find("onboarding_completed"); p && p->is_bool()) {
        s.onboarding_completed = p->as_bool();
    }
    if (const auto* p = v.find("webdav"); p && p->is_object()) {
        s.webdav = webdav_config_from_json(*p);
    }
    return s;
}

Value to_json(const domain::SubscriptionUserInfo& info) {
    return Value::object({
        {"upload", info.upload},
        {"download", info.download},
        {"total", info.total},
        {"expire_unix", info.expire_unix ? Value(*info.expire_unix) : Value(nullptr)},
    });
}

std::optional<domain::SubscriptionUserInfo> subscription_userinfo_from_json(const Value& v) {
    if (!v.is_object()) return std::nullopt;
    domain::SubscriptionUserInfo u;
    u.upload = v.at_or_null("upload").as_u64(0);
    u.download = v.at_or_null("download").as_u64(0);
    u.total = v.at_or_null("total").as_u64(0);
    if (const auto* e = v.find("expire_unix"); e && e->is_number()) {
        const auto ts = e->as_i64(0);
        if (ts > 0) u.expire_unix = ts;
    }
    return u;
}

Value to_json(const domain::ProfileEntry& entry) {
    return Value::object({
        {"id", entry.id},
        {"name", entry.name},
        {"url", entry.url ? Value(*entry.url) : Value(nullptr)},
        {"file_name", entry.file_name},
        {"updated_at_unix", entry.updated_at_unix},
        {"update_interval_hours", static_cast<uint64_t>(entry.update_interval_hours)},
        {"userinfo", entry.userinfo ? to_json(*entry.userinfo) : Value(nullptr)},
        {"node_count", static_cast<uint64_t>(entry.node_count)},
        {"fusion_role", domain::to_api_str(entry.fusion_role)},
        {"health", to_json(entry.health)},
        {"remote_error", entry.remote_error ? Value(*entry.remote_error) : Value(nullptr)},
    });
}

domain::ProfileEntry profile_entry_from_json(const Value& v) {
    domain::ProfileEntry e;
    if (!v.is_object()) return e;
    e.id = v.at_or_null("id").as_string();
    e.name = v.at_or_null("name").as_string();
    if (const auto* u = v.find("url"); u && u->is_string()) {
        std::string s = u->as_string();
        if (!s.empty()) e.url = std::move(s);
    }
    e.file_name = v.at_or_null("file_name").as_string();
    e.updated_at_unix = v.at_or_null("updated_at_unix").as_i64(0);
    e.update_interval_hours = static_cast<uint32_t>(v.at_or_null("update_interval_hours").as_u64(24));
    if (const auto* ui = v.find("userinfo"); ui && ui->is_object()) {
        e.userinfo = subscription_userinfo_from_json(*ui);
    }
    e.node_count = static_cast<size_t>(v.at_or_null("node_count").as_u64(0));
    if (const auto* fr = v.find("fusion_role"); fr && fr->is_string()) {
        e.fusion_role = domain::parse_subscription_fusion_role(fr->as_string("primary"));
    }
    if (const auto* h = v.find("health"); h && h->is_object()) {
        e.health = profile_health_from_json(*h);
    }
    if (const auto* re = v.find("remote_error"); re && re->is_string()) {
        std::string s = re->as_string();
        if (!s.empty()) e.remote_error = std::move(s);
    }
    return e;
}

Value to_json(const domain::KernelRuntimeState& state) {
    return Value::object({
        {"running", state.running},
        {"service_owned", state.service_owned},
        {"controller_addr", state.controller_addr},
        {"secret", state.secret},
        {"mode", domain::to_api_str(state.mode)},
        {"system_proxy_enabled", state.system_proxy_enabled},
        {"tun_enabled", state.tun_enabled},
        {"mixed_port", static_cast<uint64_t>(state.mixed_port)},
        {"system_proxy_bypass", state.system_proxy_bypass},
    });
}

domain::KernelRuntimeState runtime_state_from_json(const Value& v) {
    domain::KernelRuntimeState st;
    if (!v.is_object()) return st;
    st.running = v.at_or_null("running").as_bool(false);
    st.service_owned = v.at_or_null("service_owned").as_bool(false);
    st.controller_addr = v.at_or_null("controller_addr").as_string();
    st.secret = v.at_or_null("secret").as_string();
    if (const auto* m = v.find("mode"); m && m->is_string()) {
        st.mode = domain::parse_proxy_mode(m->as_string());
    }
    st.system_proxy_enabled = v.at_or_null("system_proxy_enabled").as_bool(false);
    st.tun_enabled = v.at_or_null("tun_enabled").as_bool(false);
    const auto port = v.at_or_null("mixed_port").as_u64(7897);
    if (port > 0 && port <= 65535) st.mixed_port = static_cast<uint16_t>(port);
    if (const auto* b = v.find("system_proxy_bypass"); b && b->is_string()) {
        st.system_proxy_bypass = b->as_string();
    }
    return st;
}

Value to_json(const domain::KernelRunningInfo& info) {
    return Value::object({
        {"version", info.version},
        {"controller_addr", info.controller_addr},
        {"secret", info.secret},
        {"pid", static_cast<uint64_t>(info.pid)},
        {"runtime_yaml_path", cbase::path_to_utf8(info.runtime_yaml_path)},
    });
}

std::optional<domain::KernelRunningInfo> kernel_running_info_from_json(const Value& v) {
    if (!v.is_object()) return std::nullopt;
    domain::KernelRunningInfo info;
    info.version = v.at_or_null("version").as_string();
    info.controller_addr = v.at_or_null("controller_addr").as_string();
    info.secret = v.at_or_null("secret").as_string();
    info.pid = static_cast<uint32_t>(v.at_or_null("pid").as_u64(0));
    const std::string p = v.at_or_null("runtime_yaml_path").as_string();
    if (!p.empty()) info.runtime_yaml_path = cbase::path_from_utf8(p);
    if (info.controller_addr.empty()) return std::nullopt;
    return info;
}

Value to_json(const domain::RepairAction& action) {
    switch (action.kind) {
        case domain::RepairActionKind::StartCore:
            return Value::object({{"kind", "start_core"}});
        case domain::RepairActionKind::RepairSystemProxy:
            return Value::object({{"kind", "repair_system_proxy"}});
        case domain::RepairActionKind::SwitchModeRule:
            return Value::object({{"kind", "switch_mode_rule"}});
        case domain::RepairActionKind::SwitchFastestNode:
            return Value::object({
                {"kind", "switch_fastest_node"},
                {"group", action.group},
                {"node", action.node},
                {"delay_ms", static_cast<uint64_t>(action.delay_ms)},
            });
        case domain::RepairActionKind::UpdateActiveSubscription:
            return Value::object({
                {"kind", "update_active_subscription"},
                {"profile_id", action.profile_id},
            });
        case domain::RepairActionKind::DisableProxyTemporarily:
            return Value::object({{"kind", "disable_proxy_temporarily"}});
    }
    return Value::object({{"kind", "start_core"}});
}

Value to_json(const domain::DiagnosisCheck& chk) {
    return Value::object({
        {"id", chk.id},
        {"layer", chk.layer},
        {"title_key", chk.title_key},
        {"status", domain::to_api_str(chk.status)},
        {"latency_ms", chk.latency_ms ? Value(static_cast<uint64_t>(*chk.latency_ms)) : Value(nullptr)},
        {"detail", chk.detail},
    });
}

Value to_json(const domain::DiagnosisReport& report) {
    Value checks = Value::array();
    for (const auto& c : report.checks) checks.push_back(to_json(c));
    Value suggestions = Value::array();
    for (const auto& s : report.suggestions) suggestions.push_back(s);
    Value hypotheses = Value::array();
    for (const auto& h : report.hypotheses) hypotheses.push_back(h);
    Value repairs = Value::array();
    for (const auto& r : report.repairs) repairs.push_back(to_json(r));
    return Value::object({
        {"category", domain::to_api_str(report.category)},
        {"confidence", domain::to_api_str(report.confidence)},
        {"summary_key", report.summary_key},
        {"summary_detail", report.summary_detail},
        {"checks", std::move(checks)},
        {"suggestions", std::move(suggestions)},
        {"hypotheses", std::move(hypotheses)},
        {"repairs", std::move(repairs)},
        {"elapsed_ms", static_cast<uint64_t>(report.elapsed_ms)},
    });
}

} // namespace cclash::infra::json
