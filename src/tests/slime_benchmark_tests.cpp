#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/slime_benchmark.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/slime_recall.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::slime;

namespace {

/*
{
  "責務": { "run_probe_suite": "固定の seed で記憶表を作り、局面の想起を観測して報告を作る（benchmark の再現テスト用）" },
  "処理": [
    "初期局面に複数の指し手の記憶を入れ、同じ局面を繰り返し想起する",
    "観測結果を集計し、記憶表の検査結果と合わせて報告にする"
  ],
  "引数": { "seed": "乱数の種" },
  "戻り値": { "MemoryBenchmarkReport": "集計結果" }
}
*/
MemoryBenchmarkReport run_probe_suite(std::uint64_t seed) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    const auto moves = rules::legal_moves(board, Player::Black);
    const PositionIdentity position = make_position_identity(board, Player::Black, RulesetIdentity{});
    std::vector<Move> legal;
    for (const Position& move : moves) {
        legal.push_back(Move{Player::Black, move});
    }

    SlimeMemoryStore store(128, seed);
    for (const Position& move : moves) {
        store.insert(MemoryPayload{position, Move{Player::Black, move}}, ExperienceSource::Teacher);
    }
    std::vector<MemoryProbeSample> samples;
    for (int i = 0; i < 20; ++i) {
        VirtualClock clock;
        const LookupResult result = lookup_position(store, position, legal, RecallTiming{}, clock);
        MemoryProbeSample sample;
        sample.hit = result.outcome == RecallOutcome::Hit;
        sample.exact_hit = sample.hit;
        sample.timeout = result.outcome == RecallOutcome::RememberedNotRecalled;
        sample.recall_ticks = result.arrival_ticks;
        sample.teacher_move_first = sample.hit;
        samples.push_back(sample);
    }
    return summarize_memory_benchmark(samples, inspect_slime_memory(store));
}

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
    const MemoryBenchmarkReport first = run_probe_suite(17);
    const MemoryBenchmarkReport second = run_probe_suite(17);
    KADOKA_REQUIRE(first.probes == second.probes);
    KADOKA_REQUIRE(first.memory_hit_rate == second.memory_hit_rate);
    KADOKA_REQUIRE(first.latency_p50 == second.latency_p50);
    KADOKA_REQUIRE(first.latency_p95 == second.latency_p95);
    KADOKA_REQUIRE(first.path_length_histogram == second.path_length_histogram);
    KADOKA_REQUIRE(first.memory_hit_rate > 0.0);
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
        test_setting_gate_rejects_broken_world();
        test_strength_comparison_significance();
    } catch (const std::exception& error) {
        std::cerr << "slime_benchmark_tests failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "slime_benchmark_tests passed\n";
    return 0;
}
