#include "kadoka_othello/slime_benchmark.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

namespace kadoka::othello::slime {

namespace {

// 有意とみなす z の閾値。対局数が少ない時に差を過大に読まないため
constexpr double kSignificanceZ = 2.0;

// 特定の局面で弱いフォールバックに落ちる割合の下限。これ未満なら未知局面で強すぎると判定する
constexpr double kMinUnknownFallbackRate = 0.5;

/*
{
  "責務": { "ratio": "件数の割合を返す（分母0は0）" },
  "引数": { "part": "分子", "whole": "分母" },
  "戻り値": { "double": "part / whole。whole が0なら0" }
}
*/
double ratio(std::size_t part, std::size_t whole) {
    return whole == 0 ? 0.0 : static_cast<double>(part) / static_cast<double>(whole);
}

/*
{
  "責務": { "nearest_rank": "並べた値から最近傍順位の百分位を取る" },
  "処理": ["値を昇順に並べ、ceil(p * n) 番目（1始まり）の値を返す"],
  "引数": { "sorted": "昇順の値の一覧", "p": "百分率（0 より大、1 以下）" },
  "戻り値": { "uint64": "百分位の値。一覧が空なら0" }
}
*/
std::uint64_t nearest_rank(const std::vector<std::uint64_t>& sorted, double p) {
    if (sorted.empty()) {
        return 0;
    }
    const auto rank = static_cast<std::size_t>(std::ceil(p * static_cast<double>(sorted.size())));
    const std::size_t index = std::clamp<std::size_t>(rank, 1, sorted.size()) - 1;
    return sorted[index];
}

}  // namespace

MemoryBenchmarkReport summarize_memory_benchmark(
    const std::vector<MemoryProbeSample>& samples,
    const SlimeMemoryMetrics& metrics) {
    MemoryBenchmarkReport report;
    report.probes = samples.size();

    std::size_t hits = 0;
    std::size_t exact = 0;
    std::size_t teacher_first = 0;
    std::size_t timeouts = 0;
    std::vector<std::uint64_t> latencies;
    for (const MemoryProbeSample& sample : samples) {
        if (sample.hit) {
            hits++;
            latencies.push_back(sample.recall_ticks);
        }
        if (sample.exact_hit) {
            exact++;
        }
        if (sample.teacher_move_first) {
            teacher_first++;
        }
        if (sample.timeout) {
            timeouts++;
        }
    }
    report.memory_hit_rate = ratio(hits, samples.size());
    report.exact_pattern_hit_rate = ratio(exact, samples.size());
    report.first_arrival_teacher_rate = ratio(teacher_first, samples.size());
    report.timeout_miss_rate = ratio(timeouts, samples.size());

    std::sort(latencies.begin(), latencies.end());
    if (!latencies.empty()) {
        std::uint64_t total = 0;
        for (std::uint64_t value : latencies) {
            total += value;
        }
        report.latency_mean = static_cast<double>(total) / static_cast<double>(latencies.size());
    }
    report.latency_p50 = nearest_rank(latencies, 0.50);
    report.latency_p95 = nearest_rank(latencies, 0.95);

    report.path_length_histogram = metrics.path_length_histogram;
    report.collisions = metrics.collisions;
    report.forgets = metrics.forgets;
    report.live_memory_count = metrics.memory_count;
    report.usable_mana_ratio = ratio(metrics.used_mana, metrics.node_count);
    return report;
}

bool is_allowed_tuning_parameter(const std::string& name) {
    static const char* const kAllowed[] = {
        "usable_mana_ratio",
        "initial_path_length",
        "signal_delay",
        "thinking_budget",
        "replay_schedule",
        "teacher_self_ratio",
        "symmetry_multiplier",
    };
    return std::any_of(std::begin(kAllowed), std::end(kAllowed),
                       [&name](const char* allowed) { return name == allowed; });
}

SettingGateVerdict evaluate_setting_gate(const TuningCandidate& candidate) {
    SettingGateVerdict verdict;
    if (candidate.uses_deeper_search) {
        verdict.violations.emplace_back("深い探索を追加している");
    }
    if (candidate.adds_value_or_policy_model) {
        verdict.violations.emplace_back("value / policy モデルを Runtime へ追加している");
    }
    if (candidate.runtime_infers_symmetry) {
        verdict.violations.emplace_back("Runtime が対称性を推論している");
    }
    if (candidate.used_mana > candidate.node_count) {
        verdict.violations.emplace_back("記憶容量の上限を超えている");
    }
    if (!candidate.forgetting_observed) {
        verdict.violations.emplace_back("忘却が機能していない");
    }
    if (candidate.unknown_position_fallback_rate < kMinUnknownFallbackRate) {
        verdict.violations.emplace_back("未知局面で弱さを保てていない");
    }
    for (const std::string& parameter : candidate.parameters) {
        if (!is_allowed_tuning_parameter(parameter)) {
            verdict.violations.emplace_back("可変と認められていないパラメータ: " + parameter);
        }
    }
    verdict.passed = verdict.violations.empty();
    return verdict;
}

StrengthVerdict evaluate_against_baseline(
    std::size_t candidate_wins,
    std::size_t candidate_losses,
    std::size_t candidate_recall_hits,
    std::size_t baseline_recall_hits,
    std::size_t recall_trials) {
    if (recall_trials == 0) {
        throw std::invalid_argument("slime benchmark: 想起の試行数は1以上");
    }
    StrengthVerdict verdict;
    const std::size_t decisive = candidate_wins + candidate_losses;
    if (decisive > 0) {
        // 符号検定: 勝ち負けの差を √(決着局数) で割る
        const double diff = static_cast<double>(candidate_wins) - static_cast<double>(candidate_losses);
        verdict.z_win = diff / std::sqrt(static_cast<double>(decisive));
    }
    verdict.wins_significant = verdict.z_win >= kSignificanceZ;

    // 2比率の z（プールした比率で標準誤差を作る）
    const double n = static_cast<double>(recall_trials);
    const double p1 = static_cast<double>(candidate_recall_hits) / n;
    const double p2 = static_cast<double>(baseline_recall_hits) / n;
    const double pooled = (p1 + p2) / 2.0;
    const double se = std::sqrt(2.0 * pooled * (1.0 - pooled) / n);
    verdict.z_recall = se > 0.0 ? (p1 - p2) / se : 0.0;
    verdict.recall_significant = verdict.z_recall >= kSignificanceZ;
    return verdict;
}

}  // namespace kadoka::othello::slime
