#include <cmath>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/fast_profile_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::fast_gate;

namespace {

// 勝ち・引き分け・負けから対戦成績を作る（合成の勝敗）
dan_gate::MatchStat stat(std::size_t wins, std::size_t draws, std::size_t losses) {
    dan_gate::MatchStat s;
    s.wins = wins;
    s.draws = draws;
    s.losses = losses;
    s.games = wins + draws + losses;
    return s;
}

// 明確に上回る合成の成績（200 局で 130 勝 70 敗。下限は約 0.58）
dan_gate::MatchStat clear_win() {
    return stat(130, 0, 70);
}

// 盤サイズ 1 つ分の入力。速度は基準の 1.2 倍（上限 1.5 倍以内）、強さは明確に上回る
FastProfileBoardInput passing_board(std::size_t board_size) {
    FastProfileBoardInput input;
    input.board_size = board_size;
    input.baseline_p95_us = 100.0;
    input.current_p95_us = 120.0;
    input.strength_floor = clear_win();
    input.evaluate_reference = stat(0, 0, 200);
    return input;
}

// 6・8・10 の 3 盤サイズがすべて合格する入力
std::vector<FastProfileBoardInput> passing_inputs() {
    return {passing_board(6), passing_board(8), passing_board(10)};
}

// 盤サイズの判定結果を探す
const FastProfileBoardCheck* find_check(const FastProfileGateReport& report, std::size_t board_size) {
    for (const FastProfileBoardCheck& check : report.checks) {
        if (check.board_size == board_size) return &check;
    }
    return nullptr;
}

// 例外が投げられたかを返す
template <typename Fn>
bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 3 盤サイズがすべて速度と強さを満たせば合格し、失敗の一覧は空になる
void test_all_boards_pass_when_speed_and_strength_hold() {
    const FastProfileGateReport report = evaluate_fast_profile_gate(passing_inputs());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.failed.empty());
    KADOKA_REQUIRE(report.checks.size() == 3);
    KADOKA_REQUIRE(report.profile_version == kFastProfileGateVersion);
    for (const FastProfileBoardCheck& check : report.checks) {
        KADOKA_REQUIRE(check.speed_passed);
        KADOKA_REQUIRE(check.strength_checked);
        KADOKA_REQUIRE(check.strength_passed);
        KADOKA_REQUIRE(check.reason.empty());
    }
}

// 速度が上限を超えた盤は、強さが明確でも speed_over_budget で不合格。強さは見ない
void test_speed_over_budget_rejects_even_with_strong_candidate() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[1].current_p95_us = 160.0;  // 1.6 倍。上限 1.5 倍を超える
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(!report.passed);
    const FastProfileBoardCheck* check = find_check(report, 8);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(!check->speed_passed);
    KADOKA_REQUIRE(!check->strength_checked);
    KADOKA_REQUIRE(!check->strength_passed);
    KADOKA_REQUIRE(check->reason == "speed_over_budget");
    KADOKA_REQUIRE(report.failed.size() == 1);
    KADOKA_REQUIRE(report.failed[0] == "8:speed_over_budget");
}

// 速度の上限比ちょうどは合格する（以下の判定）
void test_speed_ratio_at_limit_passes() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[0].current_p95_us = 150.0;  // 1.5 倍ちょうど
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(report.passed);
    const FastProfileBoardCheck* check = find_check(report, 6);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->speed_passed);
    KADOKA_REQUIRE(std::fabs(check->speed_ratio - 1.5) < 1e-12);
}

// 速度が合格でも、強さの対局数が足りなければ insufficient_evidence で不合格
void test_strength_requires_min_games() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[2].strength_floor = stat(90, 0, 9);  // 99 局。下限 200 局に届かない
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(!report.passed);
    const FastProfileBoardCheck* check = find_check(report, 10);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->speed_passed);
    KADOKA_REQUIRE(check->strength_checked);
    KADOKA_REQUIRE(!check->strength_passed);
    KADOKA_REQUIRE(check->reason == "insufficient_evidence");
}

// 対局数は足りても、下限が閾値以下なら not_superior で不合格
void test_strength_not_superior_rejects() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[0].strength_floor = stat(110, 0, 90);  // 得点率 0.55 だが下限は 0.5 以下
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(!report.passed);
    const FastProfileBoardCheck* check = find_check(report, 6);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "not_superior");
    KADOKA_REQUIRE(check->lower_bound <= 0.5);
}

// 速度を落として勝率だけ上げた候補は、強さが大きく上回っても reject される
void test_faster_loss_does_not_buy_strength_back() {
    // 速度だけ悪化（1.8 倍）し、強さは 10 盤すべてで圧倒的
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    for (FastProfileBoardInput& input : inputs) {
        input.current_p95_us = 180.0;
        input.strength_floor = stat(190, 0, 10);
    }
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(report.failed.size() == 3);
    for (const FastProfileBoardCheck& check : report.checks) {
        KADOKA_REQUIRE(!check.strength_checked);
    }
}

// Evaluate に対する成績は記録のみで、低くても合否には使わない
void test_evaluate_reference_is_recorded_not_gated() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[1].evaluate_reference = stat(0, 0, 500);  // Evaluate に全敗
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(report.passed);
    const FastProfileBoardCheck* check = find_check(report, 8);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->evaluate_score_rate == 0.0);
}

// 必要な盤サイズの入力が無ければ、その盤は board_size_missing で不合格
void test_missing_board_size_fails() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs.pop_back();  // 10 を欠く
    const FastProfileGateReport report = evaluate_fast_profile_gate(inputs);
    KADOKA_REQUIRE(!report.passed);
    const FastProfileBoardCheck* check = find_check(report, 10);
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "board_size_missing");
    KADOKA_REQUIRE(report.failed.size() == 1);
}

// profile の盤サイズ以外の入力と、同じ盤サイズの重複は例外にする
void test_out_of_range_and_duplicate_board_sizes_throw() {
    std::vector<FastProfileBoardInput> with_extra = passing_inputs();
    with_extra.push_back(passing_board(12));
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(with_extra); }));

    std::vector<FastProfileBoardInput> duplicated = passing_inputs();
    duplicated.push_back(passing_board(8));
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(duplicated); }));
}

// 基準の p95 が 0 以下、現在の p95 が有限でない、上限比が 1 以下の時は例外にする
void test_invalid_measurements_and_ratio_throw() {
    std::vector<FastProfileBoardInput> zero_baseline = passing_inputs();
    zero_baseline[0].baseline_p95_us = 0.0;
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(zero_baseline); }));

    std::vector<FastProfileBoardInput> nan_current = passing_inputs();
    nan_current[0].current_p95_us = std::numeric_limits<double>::quiet_NaN();
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(nan_current); }));

    FastProfileGateProfile bad_ratio;
    bad_ratio.max_p95_ratio = 1.0;
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(passing_inputs(), bad_ratio); }));
}

// 対戦成績の内訳と対局数が合わない入力は例外にする（誤った合否を出さない）
void test_inconsistent_stat_throws() {
    std::vector<FastProfileBoardInput> inputs = passing_inputs();
    inputs[0].strength_floor.games = 999;
    KADOKA_REQUIRE(throws_invalid_argument([&] { (void)evaluate_fast_profile_gate(inputs); }));
}

}  // namespace

int main() {
    try {
        test_all_boards_pass_when_speed_and_strength_hold();
        test_speed_over_budget_rejects_even_with_strong_candidate();
        test_speed_ratio_at_limit_passes();
        test_strength_requires_min_games();
        test_strength_not_superior_rejects();
        test_faster_loss_does_not_buy_strength_back();
        test_evaluate_reference_is_recorded_not_gated();
        test_missing_board_size_fails();
        test_out_of_range_and_duplicate_board_sizes_throw();
        test_invalid_measurements_and_ratio_throw();
        test_inconsistent_stat_throws();
    } catch (const std::exception& error) {
        std::cerr << "fast_profile_gate_tests: " << error.what() << "\n";
        return 1;
    }
    std::cout << "fast_profile_gate_tests: all passed\n";
    return 0;
}
