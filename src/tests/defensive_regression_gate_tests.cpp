#include "kadoka_othello/defensive_regression_gate.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "test_support.hpp"

using namespace kadoka::othello::defensive_gate;
using kadoka::othello::dan_gate::MatchStat;

namespace {

// 勝ち・引き分け・負けから対戦成績を作る
MatchStat stat(std::size_t wins, std::size_t draws, std::size_t losses) {
    MatchStat s;
    s.wins = wins;
    s.draws = draws;
    s.losses = losses;
    s.games = wins + draws + losses;
    return s;
}

// テスト用の既定 profile。latency の上限を 1000us に設定する
DefensiveGateProfile default_profile() {
    DefensiveGateProfile profile;
    profile.max_p95_think_us = 1000.0;
    return profile;
}

// 比較対象ごとの基準の防御指標。大悪手率 0.10、壊滅率 0.02、false-safe 0.03
DefensiveMetrics reference_metrics() {
    DefensiveMetrics m;
    m.samples = 400;
    m.mean_regret = 0.5;
    m.major_blunder_rate = 0.10;
    m.catastrophic_rate = 0.02;
    m.false_safe_rate = 0.03;
    m.false_risk_rate = 0.05;
    m.best_set_recall = 0.8;
    m.exact_accuracy = 0.95;
    return m;
}

// 候補の防御指標。基準より大悪手と壊滅が減り、false-safe は上限内。exact 精度は基準と同じ
DefensiveMetrics candidate_metrics() {
    DefensiveMetrics m = reference_metrics();
    m.major_blunder_rate = 0.05;
    m.catastrophic_rate = 0.01;
    m.false_safe_rate = 0.02;
    return m;
}

// profile の既定の比較対象と slice をすべて持つ 1 盤面分の証拠
BoardEvidence full_board(std::size_t board_size, const DefensiveGateProfile& profile) {
    BoardEvidence e;
    e.board_size = board_size;
    e.candidate = candidate_metrics();
    for (const auto& base : profile.required_baselines) {
        e.baselines[base] = reference_metrics();
        // 260 局中 140 勝 120 敗（得点率 0.54）で強さの非劣性を満たす
        e.paired_games[base] = stat(140, 0, 120);
    }
    for (const auto& slice : profile.required_slices) {
        e.over_defense_candidate[slice] = 0.10;
        e.over_defense_reference[slice] = 0.10;
    }
    e.p95_think_us = 900.0;
    return e;
}

// 全盤面（6・8・10）の判定材料。合格する既定値
std::vector<BoardEvidence> passing_evidence(const DefensiveGateProfile& profile) {
    std::vector<BoardEvidence> all;
    for (std::size_t board : profile.required_boards) all.push_back(full_board(board, profile));
    return all;
}

// 盤面サイズ 8 の証拠を書き換えて失敗させる補助
DefensiveGateReport run_with_edit(const DefensiveGateProfile& profile,
                                  void (*edit)(BoardEvidence&)) {
    auto all = passing_evidence(profile);
    for (auto& e : all) {
        if (e.board_size == 8) edit(e);
    }
    return evaluate_defensive_regression_gate(profile, all);
}

// failed に理由コードが含まれるか
bool has_reason(const DefensiveGateReport& report, const std::string& reason) {
    return std::find(report.failed.begin(), report.failed.end(), reason) != report.failed.end();
}

// 全条件を満たす証拠は昇格可能になる
void test_passing_evidence_is_promotable() {
    DefensiveGateProfile profile = default_profile();
    auto report = evaluate_defensive_regression_gate(profile, passing_evidence(profile));
    KADOKA_REQUIRE(report.promotable);
    KADOKA_REQUIRE(report.failed.empty());
    KADOKA_REQUIRE(report.profile_version == kDefensiveRegressionGateVersion);
}

// exact endgame accuracy の退行が上限を超えると exact_accuracy_regressed になり、上限内なら合格する
void test_exact_accuracy_regression() {
    DefensiveGateProfile profile = default_profile();
    profile.max_exact_accuracy_regression = 0.02;
    auto within = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.exact_accuracy = 0.94;  // 基準 0.95 から 0.01 の退行は上限 0.02 以内
    });
    KADOKA_REQUIRE(within.promotable);
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.exact_accuracy = 0.90;  // 基準 0.95 から 0.05 の退行は上限を超える
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "exact_accuracy_regressed"));
}

// exact endgame accuracy の証拠が欠けると insufficient_evidence になる（計測前は通さない）
void test_exact_accuracy_missing_is_insufficient() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.exact_accuracy.reset();
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// 大悪手率が 10% 低減していなければ hard fail になる
void test_blunder_must_be_reduced() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.major_blunder_rate = 0.095;  // 基準 0.10 からは 5% しか下がっていない
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "blunder_not_reduced"));
}

// 基準の大悪手率が 0 の時は、増えないことだけを要求する
void test_zero_blunder_baseline_requires_no_increase() {
    DefensiveGateProfile profile = default_profile();
    auto all = passing_evidence(profile);
    for (auto& e : all) {
        for (auto& [name, m] : e.baselines) m.major_blunder_rate = 0.0;
        e.candidate.major_blunder_rate = 0.0;
    }
    KADOKA_REQUIRE(evaluate_defensive_regression_gate(profile, all).promotable);
    all[1].candidate.major_blunder_rate = 0.01;
    KADOKA_REQUIRE(!evaluate_defensive_regression_gate(profile, all).promotable);
}

// 壊滅的な手の率が基準より増えれば不合格になる
void test_catastrophe_must_not_increase() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.catastrophic_rate = 0.03;
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "catastrophe_increased"));
}

// false-safe の絶対上限を超えると、比較対象に関係なく不合格になる
void test_false_safe_guard() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.false_safe_rate = 0.06;
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "false_safe_exceeded"));
}

// 強さの点推定が 0.5 - margin を下回ると不合格になる
void test_strength_floor() {
    DefensiveGateProfile profile = default_profile();
    auto all = passing_evidence(profile);
    for (auto& e : all) {
        e.paired_games["classical_strong_search"] = stat(110, 0, 150);  // 得点率 0.42
    }
    auto report = evaluate_defensive_regression_gate(profile, all);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "strength_below_floor"));
}

// 過剰防御率が normal Evaluate より上限を超えて増えると不合格になる
void test_over_defense_regression() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.over_defense_candidate["safe_x_c_moves"] = 0.15;  // 基準 0.10 から +0.05 > 上限 0.02
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "over_defense_regressed"));
}

// p95 の上限超過は latency_over_budget、計測が無いのは latency_unmeasured になる
void test_latency_reasons() {
    DefensiveGateProfile profile = default_profile();
    auto over = run_with_edit(profile, [](BoardEvidence& e) { e.p95_think_us = 1500.0; });
    KADOKA_REQUIRE(!over.promotable);
    KADOKA_REQUIRE(has_reason(over, "latency_over_budget"));

    auto unmeasured = run_with_edit(profile, [](BoardEvidence& e) { e.p95_think_us.reset(); });
    KADOKA_REQUIRE(!unmeasured.promotable);
    KADOKA_REQUIRE(has_reason(unmeasured, "latency_unmeasured"));
}

// profile に上限が無ければ latency は合格にしない（計測前を通さない）
void test_latency_without_budget_fails_closed() {
    DefensiveGateProfile profile;  // max_p95_think_us は未設定
    auto report = evaluate_defensive_regression_gate(profile, passing_evidence(profile));
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "latency_unmeasured"));
}

// 必須の盤面サイズが無ければ insufficient_evidence になる
void test_missing_board_is_insufficient() {
    DefensiveGateProfile profile = default_profile();
    auto all = passing_evidence(profile);
    all.erase(std::remove_if(all.begin(), all.end(),
                             [](const BoardEvidence& e) { return e.board_size == 10; }),
              all.end());
    auto report = evaluate_defensive_regression_gate(profile, all);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// 局面数や対局数が下限未満なら insufficient_evidence になる
void test_small_sample_is_insufficient() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.samples = 10;
    });
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// 不正な割合（範囲外・非有限）は例外にする
void test_invalid_rate_throws() {
    DefensiveGateProfile profile = default_profile();
    auto all = passing_evidence(profile);
    all[0].candidate.false_safe_rate = 1.5;
    bool thrown = false;
    try {
        (void)evaluate_defensive_regression_gate(profile, all);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// JSON に形式・判定・理由コードが機械可読な形で入る
void test_json_contains_machine_readable_reasons() {
    DefensiveGateProfile profile = default_profile();
    auto report = run_with_edit(profile, [](BoardEvidence& e) {
        e.candidate.false_safe_rate = 0.06;
    });
    const std::string json = defensive_gate_report_to_json(report);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.defensive_regression_gate.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"promotable\": false") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"failed\": [\"false_safe_exceeded\"]") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_passing_evidence_is_promotable();
        test_blunder_must_be_reduced();
        test_zero_blunder_baseline_requires_no_increase();
        test_catastrophe_must_not_increase();
        test_false_safe_guard();
        test_strength_floor();
        test_over_defense_regression();
        test_exact_accuracy_regression();
        test_exact_accuracy_missing_is_insufficient();
        test_latency_reasons();
        test_latency_without_budget_fails_closed();
        test_missing_board_is_insufficient();
        test_small_sample_is_insufficient();
        test_invalid_rate_throws();
        test_json_contains_machine_readable_reasons();
    } catch (const std::exception& ex) {
        std::cerr << "defensive_regression_gate_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "defensive_regression_gate_tests passed\n";
    return 0;
}
