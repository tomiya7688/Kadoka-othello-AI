#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/tuned_tree_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 合成の集計を作る（実対局の結果ではない）。両者の予算は同じ 100 とする
TunedTreeGateRecord record(std::size_t games, std::size_t wins, std::size_t draws, std::size_t losses) {
    TunedTreeGateRecord r;
    r.games = games;
    r.wins = wins;
    r.draws = draws;
    r.losses = losses;
    r.board_size = 8;
    r.seed = 1;
    r.tuned_playouts = 100;
    r.pure_playouts = 100;
    return r;
}

// 既定の基準（min_games 200・z 1.96・閾値 0.5）
TunedTreeGateCriteria default_criteria() {
    return TunedTreeGateCriteria{};
}

// 対局数が下限に届かない集計は、得点率に関わらず Pending になる
void test_pending_below_min_games() {
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(199, 199, 0, 0), default_criteria()) ==
                   TunedTreeGateVerdict::Pending);
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(0, 0, 0, 0), default_criteria()) ==
                   TunedTreeGateVerdict::Pending);
}

// 点数は 0.6 でも、対局数が少なく Wilson 下限が 0.5 を超えなければ Fail になる（偶然の勝ち越しを通さない）
void test_small_sample_not_superior() {
    TunedTreeGateCriteria criteria;
    criteria.min_games = 10;
    // 勝ち 6・負け 4 は点数 0.6 だが、10 局では Wilson 下限が 0.5 を超えない
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(10, 6, 0, 4), criteria) == TunedTreeGateVerdict::Fail);
}

// 200 局で勝ち 120・負け 80 は点数 0.6、Wilson 下限は約 0.5309 で Pass になる（既知の値と一致）
void test_pass_with_clear_win() {
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(200, 120, 0, 80), default_criteria()) ==
                   TunedTreeGateVerdict::Pass);
}

// 200 局で勝ち 110・負け 90 は点数 0.55 だが、Wilson 下限は約 0.48 で Fail になる
void test_fail_with_weak_win() {
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(200, 110, 0, 90), default_criteria()) ==
                   TunedTreeGateVerdict::Fail);
}

// 引き分けは半分の勝ちとして数える。200 局で勝ち 100・負け 100 はちょうど 0.5 で Fail
void test_draws_count_as_half_and_tie_fails() {
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(200, 100, 0, 100), default_criteria()) ==
                   TunedTreeGateVerdict::Fail);
    // 勝ち 120・引き分け 0・負け 80 と、勝ち 60・引き分け 120・負け 20 は同じ得点（0.6 相当の下限の境界付近）
    KADOKA_REQUIRE(evaluate_tuned_tree_gate(record(200, 60, 120, 20), default_criteria()) ==
                   TunedTreeGateVerdict::Pass);
}

// 予算が違う集計は、点数に関わらず拒否する（同予算の比較だけを判定する）
void test_mismatched_budget_is_rejected() {
    TunedTreeGateRecord r = record(200, 120, 0, 80);
    r.pure_playouts = 200;
    bool threw = false;
    try {
        (void)evaluate_tuned_tree_gate(r, default_criteria());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 勝ち・引き分け・負けの合計が対局数と一致しない集計は拒否する
void test_inconsistent_counts_are_rejected() {
    TunedTreeGateRecord r = record(200, 120, 0, 80);
    r.games = 201;
    bool threw = false;
    try {
        (void)evaluate_tuned_tree_gate(r, default_criteria());
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// min_games が 0 の基準と、z が正でない基準は拒否する
void test_invalid_criteria_are_rejected() {
    TunedTreeGateCriteria zero_min;
    zero_min.min_games = 0;
    bool threw = false;
    try {
        (void)evaluate_tuned_tree_gate(record(200, 120, 0, 80), zero_min);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    TunedTreeGateCriteria bad_z;
    bad_z.z = 0.0;
    threw = false;
    try {
        (void)evaluate_tuned_tree_gate(record(200, 120, 0, 80), bad_z);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 判定結果の名前は pending・pass・fail になる
void test_verdict_names() {
    KADOKA_REQUIRE(tuned_tree_gate_verdict_name(TunedTreeGateVerdict::Pending) == "pending");
    KADOKA_REQUIRE(tuned_tree_gate_verdict_name(TunedTreeGateVerdict::Pass) == "pass");
    KADOKA_REQUIRE(tuned_tree_gate_verdict_name(TunedTreeGateVerdict::Fail) == "fail");
}

}  // namespace

int main() {
    try {
        test_pending_below_min_games();
        test_small_sample_not_superior();
        test_pass_with_clear_win();
        test_fail_with_weak_win();
        test_draws_count_as_half_and_tie_fails();
        test_mismatched_budget_is_rejected();
        test_inconsistent_counts_are_rejected();
        test_invalid_criteria_are_rejected();
        test_verdict_names();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "tuned tree gate tests: OK\n";
    return 0;
}
