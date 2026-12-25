#include <cstddef>
#include <exception>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/randomizer_promotion_gate.hpp"

#include "test_support.hpp"

using namespace kadoka::othello::randomizer_gate;
using kadoka::othello::dan_gate::MatchStat;

namespace {

/*
{
  "責務": { "make_stat": "勝ち・引き分け・負けから合成の対戦成績を作る（実対局は使わない）" },
  "引数": { "wins": "勝ち数", "draws": "引き分け数", "losses": "負け数" },
  "戻り値": { "MatchStat": "内訳と対局数が一致した対戦成績" },
  "副作用": "なし"
}
*/
MatchStat make_stat(std::size_t wins, std::size_t draws, std::size_t losses) {
    MatchStat s;
    s.wins = wins;
    s.draws = draws;
    s.losses = losses;
    s.games = wins + draws + losses;
    return s;
}

/*
{
  "責務": { "good_slice": "全条件を通る合成の slice を作る（帯の中、多様性あり、大悪手が base 以下、一致 100%）" },
  "引数": { "name": "slice の名前" },
  "戻り値": { "RandomizerSliceEvidence": "合格する合成の判定材料" },
  "副作用": "なし"
}
*/
RandomizerSliceEvidence good_slice(const std::string& name) {
    RandomizerSliceEvidence s;
    s.name = name;
    s.strength = make_stat(220, 0, 180);  // 得点率 0.55、Wilson 区間は約 [0.50, 0.60]
    s.positions = 200;
    s.candidate_major_blunders = 4;       // 0.02
    s.base_major_blunders = 6;            // 0.03（候補は base より少ない）
    s.diverse_positions = 60;             // 0.30
    s.deterministic_matches = 100;
    s.deterministic_total = 100;
    return s;
}

/*
{
  "責務": { "good_input": "必須 slice の両方が揃った合格する入力を作る" },
  "戻り値": { "std::vector<RandomizerSliceEvidence>": "black_8x8 と white_8x8 の合成判定材料" },
  "副作用": "なし"
}
*/
std::vector<RandomizerSliceEvidence> good_input() {
    return {good_slice("black_8x8"), good_slice("white_8x8")};
}

/*
{
  "責務": { "find_check": "報告から名前と slice が一致する判定条件を探す（見つからなければ null）" },
  "引数": {
    "report": "判定結果",
    "name": "判定条件の名前",
    "slice": "slice の名前"
  },
  "戻り値": { "const RandomizerGateCheck*": "見つかった判定条件。無ければ null" },
  "副作用": "なし"
}
*/
const RandomizerGateCheck* find_check(const RandomizerGateReport& report, const std::string& name,
                                      const std::string& slice) {
    for (const RandomizerGateCheck& check : report.checks) {
        if (check.name == name && check.slice == slice) return &check;
    }
    return nullptr;
}

/*
{
  "責務": { "expect_reason": "指定した条件が不合格で、理由コードが期待通りであることを確かめる" },
  "引数": {
    "report": "判定結果",
    "name": "判定条件の名前",
    "slice": "slice の名前",
    "reason": "期待する理由コード"
  },
  "戻り値": { "bool": "期待通りなら真" },
  "副作用": "なし"
}
*/
bool expect_reason(const RandomizerGateReport& report, const std::string& name, const std::string& slice,
                   const std::string& reason) {
    const RandomizerGateCheck* check = find_check(report, name, slice);
    return check != nullptr && !check->passed && check->reason == reason;
}

// 合格する入力は全条件を通り、確認の件数も期待通りになる
void test_good_input_passes() {
    const RandomizerGateReport report = evaluate_randomizer_promotion(good_input(), make_default_profile());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.version == kRandomizerPromotionGateVersion);
    // 必須 slice 2 件 + slice 2 件 × 条件 5 件
    KADOKA_REQUIRE(report.checks.size() == 12);
    for (const RandomizerGateCheck& check : report.checks) {
        KADOKA_REQUIRE(check.passed);
        KADOKA_REQUIRE(check.reason.empty());
    }
}

// 多様性が下限を下回ると不合格（多様性を検査し忘れていないこと）
void test_low_diversity_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].diverse_positions = 10;  // 0.05 < 0.10
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "diversity_minimum", "black_8x8", "diversity_below_minimum"));
}

// 多様性を上げても大悪手が増えたら不合格（この gate の本体：多様性と大悪手の両立）
void test_diversity_up_but_blunder_increase_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[1].diverse_positions = 80;         // 0.40。多様性は十分
    input[1].candidate_major_blunders = 8;   // 0.04。上限 0.05 以下だが base 0.03 より増えた
    input[1].base_major_blunders = 6;        // 0.03
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(find_check(report, "diversity_minimum", "white_8x8")->passed);
    KADOKA_REQUIRE(find_check(report, "blunder_max", "white_8x8")->passed);
    KADOKA_REQUIRE(expect_reason(report, "blunder_not_increased", "white_8x8", "blunder_increased"));
}

// 多様性を上げ、base と同じ大悪手率なら合格（増えていなければ通す）
void test_diversity_up_blunder_held_passes() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].diverse_positions = 80;
    input[0].candidate_major_blunders = 6;
    input[0].base_major_blunders = 6;
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(report.passed);
}

// 大悪手率が絶対上限を超えると不合格
void test_blunder_over_max_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].candidate_major_blunders = 12;  // 0.06 > 0.05
    input[0].base_major_blunders = 12;       // base と同じなので増加は無い
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "blunder_max", "black_8x8", "blunder_over_max"));
    KADOKA_REQUIRE(find_check(report, "blunder_not_increased", "black_8x8")->passed);
}

// 得点率の Wilson 区間が帯の上端・下端を外れると不合格
void test_strength_out_of_band_fails() {
    std::vector<RandomizerSliceEvidence> strong = good_input();
    strong[0].strength = make_stat(300, 0, 100);  // 0.75。上限が帯の上端 0.65 を超える
    const RandomizerGateReport strong_report = evaluate_randomizer_promotion(strong, make_default_profile());
    KADOKA_REQUIRE(!strong_report.passed);
    KADOKA_REQUIRE(expect_reason(strong_report, "strength_band", "black_8x8", "strength_out_of_band"));

    std::vector<RandomizerSliceEvidence> weak = good_input();
    weak[1].strength = make_stat(100, 0, 300);  // 0.25。下限が帯の下端 0.40 を下回る
    const RandomizerGateReport weak_report = evaluate_randomizer_promotion(weak, make_default_profile());
    KADOKA_REQUIRE(!weak_report.passed);
    KADOKA_REQUIRE(expect_reason(weak_report, "strength_band", "white_8x8", "strength_out_of_band"));
}

// 対局数が足りない時は帯を判定せず insufficient_evidence で不合格
void test_insufficient_games_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].strength = make_stat(55, 0, 45);  // 100 局。下限 200 に届かない
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "strength_band", "black_8x8", "insufficient_evidence"));
}

// 必須 slice（色・盤面サイズ）が欠けると不合格
void test_missing_required_slice_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input.pop_back();  // white_8x8 を外す
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "required_slice", "white_8x8", "slice_missing"));
}

// deterministic base との一致が 100% でなければ不合格
void test_deterministic_mismatch_fails() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].deterministic_matches = 99;  // 0.99 < 1.0
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "deterministic_base_match", "black_8x8", "deterministic_mismatch"));
}

// 局面数が 0 の slice は判定に使えず、insufficient_evidence になる
void test_zero_positions_insufficient() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].positions = 0;
    input[0].candidate_major_blunders = 0;
    input[0].base_major_blunders = 0;
    input[0].diverse_positions = 0;
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(expect_reason(report, "diversity_minimum", "black_8x8", "insufficient_evidence"));
    KADOKA_REQUIRE(expect_reason(report, "blunder_max", "black_8x8", "insufficient_evidence"));
}

// 1 つ落ちても途中で止めず、全条件の結果を残す
void test_all_checks_recorded_on_failure() {
    std::vector<RandomizerSliceEvidence> input = good_input();
    input[0].diverse_positions = 0;
    input[0].candidate_major_blunders = 12;
    input[0].base_major_blunders = 12;
    input[0].deterministic_matches = 0;
    const RandomizerGateReport report = evaluate_randomizer_promotion(input, make_default_profile());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(report.checks.size() == 12);
    KADOKA_REQUIRE(expect_reason(report, "diversity_minimum", "black_8x8", "diversity_below_minimum"));
    KADOKA_REQUIRE(expect_reason(report, "blunder_max", "black_8x8", "blunder_over_max"));
    KADOKA_REQUIRE(expect_reason(report, "deterministic_base_match", "black_8x8", "deterministic_mismatch"));
}

// 矛盾した入力や閾値の誤設定は例外にして、誤った合否を出さない（fail closed）
void test_invalid_inputs_throw() {
    const auto throws = [](const std::function<void()>& fn) {
        try {
            fn();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    const RandomizerGateProfile profile = make_default_profile();

    std::vector<RandomizerSliceEvidence> mismatch = good_input();
    mismatch[0].strength.games = 399;  // 内訳と対局数が一致しない
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(mismatch, profile); }));

    std::vector<RandomizerSliceEvidence> overflow = good_input();
    overflow[0].diverse_positions = 201;  // 局面数 200 を超える
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(overflow, profile); }));

    std::vector<RandomizerSliceEvidence> duplicate = good_input();
    duplicate[1].name = "black_8x8";
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(duplicate, profile); }));

    std::vector<RandomizerSliceEvidence> unnamed = good_input();
    unnamed[0].name.clear();
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(unnamed, profile); }));

    RandomizerGateProfile reversed = profile;
    reversed.band_low = 0.7;
    reversed.band_high = 0.6;
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(good_input(), reversed); }));

    RandomizerGateProfile no_required = profile;
    no_required.required_slices.clear();
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(good_input(), no_required); }));

    RandomizerGateProfile bad_z = profile;
    bad_z.z = 0.0;
    KADOKA_REQUIRE(throws([&] { evaluate_randomizer_promotion(good_input(), bad_z); }));
}

// 同じ入力からは同じ報告が出る（判定に乱数や時刻を使わないこと）
void test_deterministic_report() {
    const RandomizerGateReport a = evaluate_randomizer_promotion(good_input(), make_default_profile());
    const RandomizerGateReport b = evaluate_randomizer_promotion(good_input(), make_default_profile());
    KADOKA_REQUIRE(a.passed == b.passed);
    KADOKA_REQUIRE(a.checks.size() == b.checks.size());
    for (std::size_t i = 0; i < a.checks.size(); ++i) {
        KADOKA_REQUIRE(a.checks[i].name == b.checks[i].name);
        KADOKA_REQUIRE(a.checks[i].detail == b.checks[i].detail);
    }
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"good_input_passes", test_good_input_passes},
        {"low_diversity_fails", test_low_diversity_fails},
        {"diversity_up_but_blunder_increase_fails", test_diversity_up_but_blunder_increase_fails},
        {"diversity_up_blunder_held_passes", test_diversity_up_blunder_held_passes},
        {"blunder_over_max_fails", test_blunder_over_max_fails},
        {"strength_out_of_band_fails", test_strength_out_of_band_fails},
        {"insufficient_games_fails", test_insufficient_games_fails},
        {"missing_required_slice_fails", test_missing_required_slice_fails},
        {"deterministic_mismatch_fails", test_deterministic_mismatch_fails},
        {"zero_positions_insufficient", test_zero_positions_insufficient},
        {"all_checks_recorded_on_failure", test_all_checks_recorded_on_failure},
        {"invalid_inputs_throw", test_invalid_inputs_throw},
        {"deterministic_report", test_deterministic_report},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
