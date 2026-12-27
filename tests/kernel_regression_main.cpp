import cclash.core;
import std;
#include "kernel_regression_helpers.hpp"

namespace kernel_regression {

struct Gate1Result {
    int total_rule_vectors = 0;
    int rule_divergences = 0;
    int builtin_packs_covered = 0;
    int total_yaml_cases = 0;
    int yaml_parity_matches = 0;
    bool passed = false;
};

struct Gate3SoakResult {
    int worker_threads = 32;
    int total_tcp_ops = 0;
    int total_udp_ops = 0;
    int total_ctrl_ops = 0;
    int live_transitions = 0;
    int failures = 0;
    std::size_t residual_conns = 0;
    ProcMetrics mem_before{};
    ProcMetrics mem_peak{};
    ProcMetrics mem_after{};
    bool passed = false;
};

struct Gate4Result {
    double reload_valid_avg_ms = 0.0;
    double reload_valid_max_ms = 0.0;
    double network_switch_recovery_ms = 0.0;
    double restart_cycle_ms = 0.0;
    bool passed = false;
};

struct BenchMetric {
    double throughput_mibs = 0.0;
    double p50_ttfb_ms = 0.0;
    double p95_ttfb_ms = 0.0;
};

struct Gate6WinResult {
    BenchMetric cproxy_direct{};
    bool passed = false;
};

struct Gate7WinResult {
    int invalid_put_status = 0;
    bool active_tunnel_survived = false;
    bool passed = false;
};

Gate1Result run_gate1_config_and_rule_parity();
Gate3SoakResult run_gate3_concurrency_soak();
Gate4Result run_gate4_self_healing_latency();
Gate6WinResult run_gate6_win64_throughput();
Gate7WinResult run_gate7_preflight_rollback();

} // namespace kernel_regression

int main(int argc, char** argv) {
    std::string json_out;
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view(argv[i]) == "--json") json_out = argv[i + 1];
    }

    try {
        const auto g1 = kernel_regression::run_gate1_config_and_rule_parity();
        std::println("[GATE1] {} | vectors={} divergences={} packs={} yaml={}/{}",
                     g1.passed ? "PASS" : "FAIL", g1.total_rule_vectors, g1.rule_divergences,
                     g1.builtin_packs_covered, g1.yaml_parity_matches, g1.total_yaml_cases);

        const auto g3 = kernel_regression::run_gate3_concurrency_soak();
        std::println("[GATE3-SOAK] {} | threads={} tcp={} udp={} ctrl={} transitions={} fails={} residual={} privKB={}/{}/{} handles={}/{}",
                     g3.passed ? "PASS" : "FAIL", g3.worker_threads, g3.total_tcp_ops, g3.total_udp_ops,
                     g3.total_ctrl_ops, g3.live_transitions, g3.failures, g3.residual_conns,
                     g3.mem_before.private_kb, g3.mem_peak.private_kb, g3.mem_after.private_kb,
                     g3.mem_before.handle_count, g3.mem_after.handle_count);

        const auto g4 = kernel_regression::run_gate4_self_healing_latency();
        std::println("[GATE4] {} | reload_avg={:.2f}ms reload_max={:.2f}ms net_switch={:.2f}ms restart={:.2f}ms",
                     g4.passed ? "PASS" : "FAIL", g4.reload_valid_avg_ms, g4.reload_valid_max_ms,
                     g4.network_switch_recovery_ms, g4.restart_cycle_ms);

        const auto g6 = kernel_regression::run_gate6_win64_throughput();
        std::println("[GATE6-WIN64] {} | DIRECT cproxy={:.1f} MiB/s (p50={:.2f}ms p95={:.2f}ms)",
                     g6.passed ? "PASS" : "FAIL",
                     g6.cproxy_direct.throughput_mibs, g6.cproxy_direct.p50_ttfb_ms, g6.cproxy_direct.p95_ttfb_ms);

        const auto g7 = kernel_regression::run_gate7_preflight_rollback();
        std::println("[GATE7-WIN64] {} | invalid_put_http={} active_tunnel_survived={}",
                     g7.passed ? "PASS" : "FAIL", g7.invalid_put_status, g7.active_tunnel_survived);

        if (!json_out.empty()) {
            std::ofstream ofs(json_out, std::ios::binary | std::ios::trunc);
            ofs << std::format(R"json({{
  "gate1": {{
    "passed": {},
    "total_rule_vectors": {},
    "rule_divergences": {},
    "builtin_packs_covered": {},
    "total_yaml_cases": {},
    "yaml_parity_matches": {}
  }},
  "gate3_soak": {{
    "passed": {},
    "worker_threads": {},
    "total_tcp_ops": {},
    "total_udp_ops": {},
    "total_ctrl_ops": {},
    "live_transitions": {},
    "failures": {},
    "residual_conns": {},
    "private_kb_before": {},
    "private_kb_peak": {},
    "private_kb_after": {},
    "working_set_kb_before": {},
    "working_set_kb_peak": {},
    "working_set_kb_after": {},
    "handles_before": {},
    "handles_peak": {},
    "handles_after": {}
  }},
  "gate4": {{
    "passed": {},
    "reload_valid_avg_ms": {:.3f},
    "reload_valid_max_ms": {:.3f},
    "network_switch_recovery_ms": {:.3f},
    "restart_cycle_ms": {:.3f}
  }},
  "gate6_win64": {{
    "passed": {},
    "cproxy_direct_mibs": {:.2f},
    "cproxy_direct_p50_ms": {:.3f},
    "cproxy_direct_p95_ms": {:.3f}
  }},
  "gate7_win64": {{
    "passed": {},
    "invalid_put_status": {},
    "active_tunnel_survived": {}
  }}
}}
)json",
                g1.passed, g1.total_rule_vectors, g1.rule_divergences, g1.builtin_packs_covered,
                g1.total_yaml_cases, g1.yaml_parity_matches,
                g3.passed, g3.worker_threads, g3.total_tcp_ops, g3.total_udp_ops,
                g3.total_ctrl_ops, g3.live_transitions, g3.failures, g3.residual_conns,
                g3.mem_before.private_kb, g3.mem_peak.private_kb, g3.mem_after.private_kb,
                g3.mem_before.working_set_kb, g3.mem_peak.working_set_kb, g3.mem_after.working_set_kb,
                g3.mem_before.handle_count, g3.mem_peak.handle_count, g3.mem_after.handle_count,
                g4.passed, g4.reload_valid_avg_ms, g4.reload_valid_max_ms,
                g4.network_switch_recovery_ms, g4.restart_cycle_ms,
                g6.passed,
                g6.cproxy_direct.throughput_mibs, g6.cproxy_direct.p50_ttfb_ms, g6.cproxy_direct.p95_ttfb_ms,
                g7.passed, g7.invalid_put_status, g7.active_tunnel_survived);
        }

        const bool all_ok = g1.passed && g3.passed && g4.passed && g6.passed && g7.passed;
        std::println("CPROXY REGRESSION SUMMARY: {}", all_ok ? "ALL PASS" : "FAILED");
        return all_ok ? 0 : 1;
    } catch (const std::exception& ex) {
        std::println(std::cerr, "[FATAL] {}", ex.what());
        return 1;
    }
}
