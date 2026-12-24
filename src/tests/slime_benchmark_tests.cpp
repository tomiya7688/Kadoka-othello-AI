#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <sstream>
#include <string>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/slime_benchmark.hpp"
#include "kadoka_othello/slime_memory.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::slime;

namespace {

// 観測の集計: 割合・中央値・95パーセンタイル（最近傍順位）が正しい
void test_summary_rates_and_percentiles() {
    std::vector<MemoryProbeSample> samples;
    const std::uint64_t latencies[] = {2, 3, 4, 5, 10};
    for (std::uint64_t latency : latencies) {
        MemoryProbeSample sample;
        sample.hit = true;
        sample.exact_hit = true;
        sample.recall_ticks = latency;
        samples.push_back(sample);
    }
    MemoryProbeSample miss;
    miss.timeout = true;
    samples.push_back(miss);

    SlimeMemoryMetrics metrics;
    metrics.node_count = 100;
    metrics.used_mana = 25;
    metrics.memory_count = 5;
    const MemoryBenchmarkReport report = summarize_memory_benchmark(samples, metrics);
    KADOKA_REQUIRE(report.probes == 6);
    KADOKA_REQUIRE(report.memory_hit_rate > 0.83 && report.memory_hit_rate < 0.84);
    KADOKA_REQUIRE(report.timeout_miss_rate > 0.16 && report.timeout_miss_rate < 0.17);
    KADOKA_REQUIRE(report.latency_p50 == 4);
    KADOKA_REQUIRE(report.latency_p95 == 10);
    KADOKA_REQUIRE(report.latency_mean > 4.79 && report.latency_mean < 4.81);
    KADOKA_REQUIRE(report.usable_mana_ratio == 0.25);
    KADOKA_REQUIRE(report.live_memory_count == 5);
}

// 空の観測は割合を0にし、落ちない
void test_empty_samples_are_zero() {
    const MemoryBenchmarkReport report = summarize_memory_benchmark({}, SlimeMemoryMetrics{});
    KADOKA_REQUIRE(report.probes == 0);
    KADOKA_REQUIRE(report.memory_hit_rate == 0.0);
    KADOKA_REQUIRE(report.latency_p95 == 0);
}

// 同じ seed の benchmark は同じ報告になる（再現性）
void test_probe_suite_is_reproducible() {
    MemoryProbeConfig config;
    config.node_count = 128;
    config.seed = 17;
    config.probes = 20;
    const MemoryBenchmarkReport first = run_memory_probe_suite(config);
    const MemoryBenchmarkReport second = run_memory_probe_suite(config);
    KADOKA_REQUIRE(first.probes == second.probes);
    KADOKA_REQUIRE(first.memory_hit_rate == second.memory_hit_rate);
    KADOKA_REQUIRE(first.latency_p50 == second.latency_p50);
    KADOKA_REQUIRE(first.latency_p95 == second.latency_p95);
    KADOKA_REQUIRE(first.path_length_histogram == second.path_length_histogram);
    KADOKA_REQUIRE(first.memory_hit_rate > 0.0);
    // 4回に1回の未知局面は命中しないので、命中率は1にならない
    KADOKA_REQUIRE(first.memory_hit_rate < 1.0);
    KADOKA_REQUIRE(first.probes == 20);
}

// 想起の定数（信号の遅れ）を変えると想起時間が伸びる（ablation の入力になる）
void test_probe_suite_responds_to_timing() {
    MemoryProbeConfig fast;
    fast.probes = 8;
    MemoryProbeConfig slow = fast;
    slow.timing.signal_delay_ticks = 2;
    const MemoryBenchmarkReport fast_report = run_memory_probe_suite(fast);
    const MemoryBenchmarkReport slow_report = run_memory_probe_suite(slow);
    KADOKA_REQUIRE(slow_report.latency_mean > fast_report.latency_mean);
}

// JSON は同じ入力から同じバイト列になり、設定と報告を含む
void test_benchmark_json_is_deterministic() {
    MemoryProbeConfig config;
    config.probes = 12;
    std::ostringstream first;
    std::ostringstream second;
    write_memory_benchmark_json(first, config, run_memory_probe_suite(config));
    write_memory_benchmark_json(second, config, run_memory_probe_suite(config));
    KADOKA_REQUIRE(first.str() == second.str());
    KADOKA_REQUIRE(first.str().find("kadoka.slime.memory-benchmark.v1") != std::string::npos);
    KADOKA_REQUIRE(first.str().find("\"seed\": 17") != std::string::npos);
    KADOKA_REQUIRE(first.str().find("\"memory_hit_rate\": ") != std::string::npos);
}

// 記憶容量が0の設定は落とさず例外で拒む
void test_probe_suite_rejects_zero_nodes() {
    MemoryProbeConfig config;
    config.node_count = 0;
    bool rejected = false;
    try {
        (void)run_memory_probe_suite(config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 設定の gate: 世界観を保つ候補は通り、破る候補は違反を全て挙げて落ちる
void test_setting_gate_rejects_broken_world() {
    TuningCandidate ok;
    ok.parameters = {"usable_mana_ratio", "signal_delay"};
    ok.used_mana = 50;
    ok.node_count = 100;
    ok.unknown_position_fallback_rate = 0.9;
    KADOKA_REQUIRE(evaluate_setting_gate(ok).passed);

    TuningCandidate bad = ok;
    bad.uses_deeper_search = true;
    bad.adds_value_or_policy_model = true;
    bad.runtime_infers_symmetry = true;
    bad.used_mana = 101;
    bad.forgetting_observed = false;
    bad.unknown_position_fallback_rate = 0.1;
    bad.parameters.push_back("value_weight");
    const SettingGateVerdict verdict = evaluate_setting_gate(bad);
    KADOKA_REQUIRE(!verdict.passed);
    KADOKA_REQUIRE(verdict.violations.size() == 7);
    KADOKA_REQUIRE(is_allowed_tuning_parameter("replay_schedule"));
    KADOKA_REQUIRE(!is_allowed_tuning_parameter("value_weight"));
}

// 同条件の baseline との比較: 差が小さければ有意でなく、大きければ有意になる
void test_strength_comparison_significance() {
    const StrengthVerdict tie = evaluate_against_baseline(100, 100, 50, 50, 100);
    KADOKA_REQUIRE(!tie.wins_significant);
    KADOKA_REQUIRE(!tie.recall_significant);

    // 120勝80敗: z = 40 / √200 ≒ 2.83 で有意
    const StrengthVerdict better = evaluate_against_baseline(120, 80, 80, 40, 100);
    KADOKA_REQUIRE(better.wins_significant);
    KADOKA_REQUIRE(better.recall_significant);

    bool rejected = false;
    try {
        (void)evaluate_against_baseline(1, 0, 0, 0, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_summary_rates_and_percentiles();
        test_empty_samples_are_zero();
        test_probe_suite_is_reproducible();
        test_probe_suite_responds_to_timing();
        test_benchmark_json_is_deterministic();
        test_probe_suite_rejects_zero_nodes();
        test_setting_gate_rejects_broken_world();
        test_strength_comparison_significance();
    } catch (const std::exception& error) {
        std::cerr << "slime_benchmark_tests failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "slime_benchmark_tests passed\n";
    return 0;
}
