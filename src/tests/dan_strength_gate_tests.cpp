#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/dan_strength_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello::dan_gate;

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

// 明確に上回る成績（200 局で 130 勝 70 敗。下限は約 0.58）
MatchStat clear_win() {
    return stat(130, 0, 70);
}

// 判定が通る入力。計算量は予算内、探索を使わないことが検証済み
DanStrengthInput passing_input() {
    DanStrengthInput input;
    input.random = clear_win();
    input.obake_maru = clear_win();
    input.obake_kadoka = clear_win();
    input.openness_overall = clear_win();
    // 3 slice のうち 2 つ以上が上回る（slice は 60 局以上）
    input.openness_slices.opening = stat(40, 0, 20);
    input.openness_slices.midgame = stat(40, 0, 20);
    input.openness_slices.endgame = stat(20, 0, 40);
    input.compute.p95_think_us = 500.0;
    input.compute.invalid_moves = 0;
    input.compute.search_free = true;
    return input;
}

// 既定の判定規則。予算だけ測定後の値として 1000 us を与える
DanGateProfile profile_with_budget() {
    DanGateProfile profile;
    profile.p95_think_budget_us = 1000.0;
    return profile;
}

// 名前で判定条件を探す
const GateCheck* find_check(const DanStrengthReport& report, const std::string& name) {
    for (const GateCheck& check : report.checks) {
        if (check.name == name) return &check;
    }
    return nullptr;
}

// 得点率は引き分けを半分として数える
void test_score_rate_counts_draws_as_half() {
    KADOKA_REQUIRE(score_rate_of(stat(3, 2, 5)) == (3.0 + 1.0) / 10.0);
    KADOKA_REQUIRE(score_rate_of(MatchStat{}) == 0.0);
}

// Wilson 下限は既知の値と一致する（p=0.6, n=200, z=1.96 は約 0.5309）
void test_wilson_lower_bound_matches_known_value() {
    const double lower = wilson_lower_bound(stat(120, 0, 80), 1.96);
    KADOKA_REQUIRE(std::fabs(lower - 0.5309) < 1e-3);
    // 対局数が 0 の時は 0
    KADOKA_REQUIRE(wilson_lower_bound(MatchStat{}, 1.96) == 0.0);
}

// 内訳と対局数が一致しない入力は例外にする（誤った合否を出さない）
void test_inconsistent_stat_throws() {
    MatchStat broken = stat(1, 0, 1);
    broken.games = 5;
    bool thrown = false;
    try {
        (void)score_rate_of(broken);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 対局数が足りなければ、得点率が高くても insufficient_evidence で合格にしない
void test_superiority_requires_min_games() {
    const GateCheck check = evaluate_superiority(
        "random_superiority", stat(90, 0, 9), kDanMinGames, DanGateProfile{});
    KADOKA_REQUIRE(!check.passed);
    KADOKA_REQUIRE(check.reason == "insufficient_evidence");
    KADOKA_REQUIRE(check.score_rate > 0.9);
}

// 対局数が足り、下限が 0.5 を超えれば合格する
void test_superiority_passes_with_enough_evidence() {
    const GateCheck check = evaluate_superiority(
        "random_superiority", clear_win(), kDanMinGames, DanGateProfile{});
    KADOKA_REQUIRE(check.passed);
    KADOKA_REQUIRE(check.reason.empty());
    KADOKA_REQUIRE(check.lower_bound > 0.5);
}

// 得点率は高くても、下限が 0.5 以下なら not_superior で不合格にする
void test_superiority_rejects_when_lower_bound_is_not_above_half() {
    // 200 局で 110 勝 90 敗。得点率 0.55 だが下限は 0.5 を超えない
    const GateCheck check = evaluate_superiority(
        "obake_maru_superiority", stat(110, 0, 90), kDanMinGames, DanGateProfile{});
    KADOKA_REQUIRE(!check.passed);
    KADOKA_REQUIRE(check.reason == "not_superior");
}

// すべての条件が揃えば gate は合格し、人間校正は insufficient_evidence のまま併記される（#441）
void test_full_gate_passes_and_keeps_human_calibration_insufficient() {
    const DanStrengthReport report =
        evaluate_dan_strength_gate(passing_input(), profile_with_budget());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.failed.empty());
    KADOKA_REQUIRE(report.profile_version == kDanStrengthGateProfileVersion);
    KADOKA_REQUIRE(report.human_calibration_status == kHumanCalibrationInsufficient);
}

// 1 つの phase slice だけが勝っても overall を誤魔化せない（single_slice_dependency）
void test_single_slice_win_does_not_pass() {
    DanStrengthInput input = passing_input();
    input.openness_slices.opening = stat(40, 0, 20);
    input.openness_slices.midgame = stat(30, 0, 30);
    input.openness_slices.endgame = stat(30, 0, 30);
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    const GateCheck* slices = find_check(report, "openness_phase_slices");
    KADOKA_REQUIRE(slices != nullptr);
    KADOKA_REQUIRE(!slices->passed);
    KADOKA_REQUIRE(slices->reason == "single_slice_dependency");
}

// slice の対局数が足りなければ insufficient_evidence として不合格にする
void test_short_slice_is_insufficient_evidence() {
    DanStrengthInput input = passing_input();
    input.openness_slices.endgame = stat(10, 0, 0);  // 60 局未満
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    const GateCheck* slices = find_check(report, "openness_phase_slices");
    KADOKA_REQUIRE(slices != nullptr);
    KADOKA_REQUIRE(slices->reason == "insufficient_evidence");
}

// Random を明確に上回らなければ、他が揃っていても不合格になる
void test_missing_random_superiority_fails_gate() {
    DanStrengthInput input = passing_input();
    input.random = stat(100, 0, 100);
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(report.failed.size() == 1);
    KADOKA_REQUIRE(report.failed.front() == "random_superiority");
}

// 予算が未設定（計測前）なら latency は不合格。fail closed にする
void test_unset_latency_budget_fails_closed() {
    const DanStrengthReport report =
        evaluate_dan_strength_gate(passing_input(), DanGateProfile{});
    KADOKA_REQUIRE(!report.passed);
    const GateCheck* latency = find_check(report, "latency_budget");
    KADOKA_REQUIRE(latency != nullptr);
    KADOKA_REQUIRE(latency->reason == "latency_budget_unset");
}

// p95 が予算を超えたら latency_over_budget で不合格にする
void test_latency_over_budget_fails() {
    DanStrengthInput input = passing_input();
    input.compute.p95_think_us = 1500.0;
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    const GateCheck* latency = find_check(report, "latency_budget");
    KADOKA_REQUIRE(latency != nullptr);
    KADOKA_REQUIRE(latency->reason == "latency_over_budget");
}

// 計測が無い時は latency_unmeasured で不合格にする
void test_unmeasured_latency_fails() {
    DanStrengthInput input = passing_input();
    input.compute.p95_think_us.reset();
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    const GateCheck* latency = find_check(report, "latency_budget");
    KADOKA_REQUIRE(latency != nullptr);
    KADOKA_REQUIRE(latency->reason == "latency_unmeasured");
}

// 非合法手が 1 回でもあれば不合格にする
void test_invalid_move_fails_gate() {
    DanStrengthInput input = passing_input();
    input.compute.invalid_moves = 1;
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(report.failed.size() == 1);
    KADOKA_REQUIRE(report.failed.front() == "no_invalid_moves");
}

// 探索を使わないと検証できていなければ不合格にする（deep search 非依存）
void test_unverified_search_identity_fails_gate() {
    DanStrengthInput input = passing_input();
    input.compute.search_free = false;
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(report.failed.size() == 1);
    KADOKA_REQUIRE(report.failed.front() == "search_free_identity");
}

// 強すぎることは失格にしない。Random に大差で勝つ入力も合格する（上限の判定は無い）
void test_overwhelming_strength_is_not_a_failure() {
    DanStrengthInput input = passing_input();
    input.random = stat(199, 0, 1);
    input.openness_overall = stat(199, 0, 1);
    const DanStrengthReport report =
        evaluate_dan_strength_gate(input, profile_with_budget());
    KADOKA_REQUIRE(report.passed);
}

// 内訳が壊れた入力は例外にする（gate の入口で止める）
void test_gate_throws_on_inconsistent_input() {
    DanStrengthInput input = passing_input();
    input.obake_kadoka.games = 300;  // 内訳の合計は 200
    bool thrown = false;
    try {
        (void)evaluate_dan_strength_gate(input, profile_with_budget());
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

}  // namespace

// 複数の比較の有意水準は全体を比較の回数で割る。範囲外は拒否する（#393）
void test_multiple_comparison_alpha_is_bonferroni() {
    KADOKA_REQUIRE(multiple_comparison_alpha(0.05, 1) == 0.05);
    KADOKA_REQUIRE(std::abs(multiple_comparison_alpha(0.05, 5) - 0.01) < 1e-12);
    bool rejected = false;
    try {
        static_cast<void>(multiple_comparison_alpha(0.0, 2));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    rejected = false;
    try {
        static_cast<void>(multiple_comparison_alpha(0.05, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

int main() {
    try {
        test_score_rate_counts_draws_as_half();
        test_wilson_lower_bound_matches_known_value();
        test_inconsistent_stat_throws();
        test_superiority_requires_min_games();
        test_superiority_passes_with_enough_evidence();
        test_superiority_rejects_when_lower_bound_is_not_above_half();
        test_full_gate_passes_and_keeps_human_calibration_insufficient();
        test_single_slice_win_does_not_pass();
        test_short_slice_is_insufficient_evidence();
        test_missing_random_superiority_fails_gate();
        test_unset_latency_budget_fails_closed();
        test_latency_over_budget_fails();
        test_unmeasured_latency_fails();
        test_invalid_move_fails_gate();
        test_unverified_search_identity_fails_gate();
        test_overwhelming_strength_is_not_a_failure();
        test_gate_throws_on_inconsistent_input();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "dan strength gate tests passed\n";
    test_multiple_comparison_alpha_is_bonferroni();
    return 0;
}
