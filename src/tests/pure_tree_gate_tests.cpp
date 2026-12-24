#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/pure_tree_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 合成の集計を作る（実対局の結果ではない）
PureTreeGateRecord record(std::size_t games, std::size_t wins, std::size_t draws, std::size_t losses) {
    PureTreeGateRecord r;
    r.games = games;
    r.wins = wins;
    r.draws = draws;
    r.losses = losses;
    r.board_size = 8;
    r.seed = 1;
    return r;
}

// 対局数が下限に届かない集計は、スコアに関わらず Pending になる
void test_pending_below_min_games() {
    PureTreeGateCriteria criteria;
    criteria.min_games = 200;
    KADOKA_REQUIRE(evaluate_random_gate(record(199, 199, 0, 0), criteria) == PureTreeGateVerdict::Pending);
    KADOKA_REQUIRE(evaluate_random_gate(record(0, 0, 0, 0), criteria) == PureTreeGateVerdict::Pending);
}

// 下限に届いた集計は、スコアが 0.5 を超えれば Pass、以下なら Fail になる
void test_pass_and_fail_at_threshold() {
    PureTreeGateCriteria criteria;
    criteria.min_games = 10;
    // 勝ち 6・負け 4 はスコア 0.6 で Pass
    KADOKA_REQUIRE(evaluate_random_gate(record(10, 6, 0, 4), criteria) == PureTreeGateVerdict::Pass);
    // 勝ち 5・負け 5 はちょうど 0.5 なので Fail（Random 超えとは言わない）
    KADOKA_REQUIRE(evaluate_random_gate(record(10, 5, 0, 5), criteria) == PureTreeGateVerdict::Fail);
    // 勝ち 4・引き分け 2・負け 4 はスコア 0.5 で Fail
    KADOKA_REQUIRE(evaluate_random_gate(record(10, 4, 2, 4), criteria) == PureTreeGateVerdict::Fail);
    // 勝ち 4・引き分け 4・負け 2 はスコア 0.6 で Pass（引き分けは 0.5 として数える）
    KADOKA_REQUIRE(evaluate_random_gate(record(10, 4, 4, 2), criteria) == PureTreeGateVerdict::Pass);
}

// 既定の下限（200 局）で判定する。下限ちょうどは判定に入る
void test_default_min_games() {
    KADOKA_REQUIRE(evaluate_random_gate(record(200, 120, 0, 80)) == PureTreeGateVerdict::Pass);
    KADOKA_REQUIRE(evaluate_random_gate(record(199, 199, 0, 0)) == PureTreeGateVerdict::Pending);
}

// 勝ち・引き分け・負けの合計が対局数と合わない集計は拒否する
void test_rejects_inconsistent_counts() {
    bool rejected = false;
    try {
        (void)evaluate_random_gate(record(10, 6, 0, 3));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// min_games が 0 の基準は拒否する
void test_rejects_zero_min_games() {
    PureTreeGateCriteria criteria;
    criteria.min_games = 0;
    bool rejected = false;
    try {
        (void)evaluate_random_gate(record(0, 0, 0, 0), criteria);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 判定結果の名前は表示用の固定文字列になる
void test_verdict_names() {
    KADOKA_REQUIRE(pure_tree_gate_verdict_name(PureTreeGateVerdict::Pending) == "pending");
    KADOKA_REQUIRE(pure_tree_gate_verdict_name(PureTreeGateVerdict::Pass) == "pass");
    KADOKA_REQUIRE(pure_tree_gate_verdict_name(PureTreeGateVerdict::Fail) == "fail");
}

}  // namespace

int main() {
    try {
        test_pending_below_min_games();
        test_pass_and_fail_at_threshold();
        test_default_min_games();
        test_rejects_inconsistent_counts();
        test_rejects_zero_min_games();
        test_verdict_names();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "pure tree gate tests: OK\n";
    return 0;
}
