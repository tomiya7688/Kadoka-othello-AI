#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/kadoka_best_promotion_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello::best_gate;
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

// 明確に上回る成績（200 局で 130 勝 70 敗。下限は約 0.58）
MatchStat clear_win() {
    return stat(130, 0, 70);
}

// 相手 1 つ分の合格する成績。overall・phase・slice がすべて基準を満たす
OpponentResult passing_opponent(const std::string& name, SuiteRole role) {
    OpponentResult opponent;
    opponent.name = name;
    opponent.role = role;
    opponent.time_profile = "strongest_offline";
    if (role == SuiteRole::Champion) {
        opponent.overall = clear_win();
    } else {
        // Hall of Fame には退行しないこと（得点率 0.5 以上）を要求する
        opponent.overall = stat(100, 0, 100);
    }
    opponent.phases.opening = stat(40, 0, 20);
    opponent.phases.midgame = stat(40, 0, 20);
    opponent.phases.endgame = stat(35, 0, 25);
    opponent.slices.push_back({"black", stat(35, 0, 25)});
    opponent.slices.push_back({"white", stat(35, 0, 25)});
    opponent.glicko_advantage = 25.0;
    return opponent;
}

// 合格する入力。Champion suite 5 件と Hall of Fame 1 件、既存 gate の合否はすべて合格
KadokaBestPromotionInput passing_input() {
    KadokaBestPromotionInput input;
    input.expected_time_profile = "strongest_offline";
    input.opponents.push_back(passing_opponent("Evaluate Learning", SuiteRole::Champion));
    input.opponents.push_back(passing_opponent("Tuned Tree", SuiteRole::Champion));
    input.opponents.push_back(passing_opponent("Selective MC", SuiteRole::Champion));
    input.opponents.push_back(passing_opponent("特定定石AI", SuiteRole::Champion));
    input.opponents.push_back(passing_opponent("防御型AI", SuiteRole::Champion));
    input.opponents.push_back(passing_opponent("Hall of Fame 1", SuiteRole::HallOfFame));
    input.components.push_back({"promotion_gate", true, ""});
    input.components.push_back({"dan_strength_gate", true, ""});
    input.components.push_back({"defensive_regression_gate", true, ""});
    input.components.push_back({"randomizer_promotion_gate", true, ""});
    return input;
}

// 指定した名前の判定条件を探す。無ければ null
const BestGateCheck* find_check(const KadokaBestPromotionReport& report, const std::string& name) {
    for (const auto& check : report.checks) {
        if (check.name == name) return &check;
    }
    return nullptr;
}

// 指定した名前の相手を入力から探して書き換えられるように返す
OpponentResult& opponent_named(KadokaBestPromotionInput& input, const std::string& name) {
    for (auto& opponent : input.opponents) {
        if (opponent.name == name) return opponent;
    }
    throw std::runtime_error("test: opponent not found");
}

// 合格する入力は合格し、判定規則の版と失敗の一覧が空で報告される
void test_passing_input_passes() {
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(passing_input());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.failed.empty());
    KADOKA_REQUIRE(report.profile_version == kKadokaBestPromotionGateVersion);
}

// 判定規則の閾値は既定の初期値を持つ（min_games 200・slice 60）
void test_default_profile_values() {
    const BestGateProfile profile;
    KADOKA_REQUIRE(profile.min_games == 200);
    KADOKA_REQUIRE(profile.min_games_per_slice == 60);
    KADOKA_REQUIRE(profile.champion_score_threshold == 0.5);
}

// 得点率が高くても、下限が 0.5 以下なら Champion に上回ったとは判定しない
void test_champion_not_superior_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Tuned Tree").overall = stat(110, 0, 90);
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "champion:Tuned Tree");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(!check->passed);
    KADOKA_REQUIRE(check->reason == "not_superior");
}

// 対局数が min_games 未満の Champion は insufficient_evidence で不合格にする（不足は合格にしない）
void test_champion_insufficient_evidence_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Selective MC").overall = stat(190, 0, 9);  // 199 局
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "champion:Selective MC");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "insufficient_evidence");
}

// 時間 profile が基準と違う相手は、同じ budget の比較として数えない
void test_time_profile_mismatch_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "特定定石AI").time_profile = "5sec";
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "time_profile:特定定石AI");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "time_profile_mismatch");
}

// Hall of Fame に負け越すと退行として不合格にする
void test_hall_of_fame_regression_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Hall of Fame 1").overall = stat(90, 0, 110);  // 得点率 0.45
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "hall_of_fame:Hall of Fame 1");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "regression");
}

// overall の Glicko 優位が 0 以下なら不合格にする
void test_non_positive_glicko_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "防御型AI").glicko_advantage = 0.0;
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "glicko:防御型AI");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "non_positive_glicko");
}

// 終盤が大きく負けている相手は、overall が勝っていても重大な弱点として不合格にする
void test_endgame_major_weakness_fails() {
    KadokaBestPromotionInput input = passing_input();
    // 60 局で 10 勝 50 敗。得点率は低く、Wilson 上限は 0.4 未満
    opponent_named(input, "Evaluate Learning").phases.endgame = stat(10, 0, 50);
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "phase:Evaluate Learning:endgame");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "major_weakness");
}

// 色別の slice が 60 局に足りなければ insufficient_evidence で不合格にする
void test_short_slice_is_insufficient_evidence() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Tuned Tree").slices[1].stat = stat(29, 0, 30);  // 59 局
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "slice:Tuned Tree:white");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "insufficient_evidence");
}

// 盤面サイズ別の退行（Wilson 上限が 0.4 未満）も重大な退行として不合格にする
void test_board_size_regression_fails() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Selective MC").slices.push_back({"6x6", stat(10, 0, 60)});
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "slice:Selective MC:6x6");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "major_weakness");
}

// 既存 gate の 1 つでも不合格なら総合は不合格になり、その名前が失敗に残る
void test_failed_component_fails_gate() {
    KadokaBestPromotionInput input = passing_input();
    input.components[2] = {"defensive_regression_gate", false, "blunder_over_budget"};
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "component:defensive_regression_gate");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "blunder_over_budget");
}

// 個別 gate の結果が 1 件も無い時は、判定の材料が無いので fail closed にする
void test_no_components_fails_closed() {
    KadokaBestPromotionInput input = passing_input();
    input.components.clear();
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(find_check(report, "components:present") != nullptr);
}

// Champion が 1 つも無い suite は不合格にする（上回る対象が無いまま合格させない）
void test_missing_champion_fails() {
    KadokaBestPromotionInput input;
    input.expected_time_profile = "strongest_offline";
    input.opponents.push_back(passing_opponent("Hall of Fame 1", SuiteRole::HallOfFame));
    input.components.push_back({"promotion_gate", true, ""});
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(!report.passed);
    const BestGateCheck* check = find_check(report, "suite:champion_present");
    KADOKA_REQUIRE(check != nullptr);
    KADOKA_REQUIRE(check->reason == "missing_champion");
}

// 強すぎることは失格にしない（上限は判定しない）
void test_overwhelming_strength_is_not_a_failure() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Tuned Tree").overall = stat(190, 0, 10);
    opponent_named(input, "Tuned Tree").glicko_advantage = 400.0;
    const KadokaBestPromotionReport report = evaluate_kadoka_best_promotion_gate(input);
    KADOKA_REQUIRE(report.passed);
}

// 成績の内訳と対局数が合わない入力は例外で拒否する（誤った合否を出さないため）
void test_inconsistent_stat_throws() {
    KadokaBestPromotionInput input = passing_input();
    opponent_named(input, "Tuned Tree").overall.games = 201;  // 内訳は 200 局
    bool rejected = false;
    try {
        (void)evaluate_kadoka_best_promotion_gate(input);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// Wilson 上限は 200 局・得点率 0.5 で、おおむね 0.568 になる（下限と対称の近似）
void test_wilson_upper_bound_matches_known_value() {
    const double upper = wilson_upper_bound(stat(100, 0, 100), 1.96);
    KADOKA_REQUIRE(std::abs(upper - 0.568) < 0.01);
    KADOKA_REQUIRE(wilson_upper_bound(stat(0, 0, 0), 1.96) == 1.0);
}

}  // namespace

int main() {
    try {
        test_passing_input_passes();
        test_default_profile_values();
        test_champion_not_superior_fails();
        test_champion_insufficient_evidence_fails();
        test_time_profile_mismatch_fails();
        test_hall_of_fame_regression_fails();
        test_non_positive_glicko_fails();
        test_endgame_major_weakness_fails();
        test_short_slice_is_insufficient_evidence();
        test_board_size_regression_fails();
        test_failed_component_fails_gate();
        test_no_components_fails_closed();
        test_missing_champion_fails();
        test_overwhelming_strength_is_not_a_failure();
        test_inconsistent_stat_throws();
        test_wilson_upper_bound_matches_known_value();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka best promotion gate tests passed\n";
    return 0;
}
