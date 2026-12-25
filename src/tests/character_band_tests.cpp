#include <algorithm>
#include <exception>
#include <iostream>
#include <string>

#include "kadoka_othello/character_band.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 理由の一覧に名前が含まれるかを返す
bool has_reason(const CharacterBandReport& report, const std::string& name) {
    return std::find(report.reasons.begin(), report.reasons.end(), name) != report.reasons.end();
}

// 参照 AI の rating の基準。Random 1000 < Maru 1100 < Kadoka 1400 < Evaluate 1800
CharacterRatings fixture_ratings() {
    return CharacterRatings{1000.0, 1100.0, 1400.0, 1800.0};
}

// Maru より上で Evaluate より下の target が合格し、距離が記録される（#296）
void test_band_accepts_target_between_maru_and_evaluate() {
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1200.0, fixture_ratings());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.reasons.empty());
    KADOKA_REQUIRE(report.distance_from_random == 200.0);
}

// Maru 以下の target は too_weak_for_band で不合格になる（#296）
void test_band_rejects_target_not_above_maru() {
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1050.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "too_weak_for_band"));
    KADOKA_REQUIRE(report.distance_from_random == 50.0);
}

// Evaluate 以上の target は over_strength で reject される（#296）
void test_band_rejects_over_strength() {
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1850.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "over_strength"));
}

// 参照の順序が崩れた入力は、帯の意味が無いので不合格にする（#296）
void test_band_rejects_broken_reference_order() {
    CharacterRatings broken = fixture_ratings();
    broken.kadoka = 1900.0;  // Evaluate より上になっている
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1200.0, broken);
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "reference_order_broken"));
}

// Random 近傍かつ Kadoka 未満の target が合格し、Random との距離が記録される（#299）
void test_random_neighborhood_gate_accepts_near_random() {
    const CharacterBandReport report =
        check_random_neighborhood_below_kadoka(1020.0, fixture_ratings());
    KADOKA_REQUIRE(report.passed);
    KADOKA_REQUIRE(report.distance_from_random == 20.0);
}

// Kadoka 以上の target は強すぎるので over_strength で reject される（#299 の too-strong）
void test_random_neighborhood_gate_rejects_too_strong() {
    const CharacterBandReport report =
        check_random_neighborhood_below_kadoka(1450.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "over_strength"));
}

// Random 近傍の下限より弱い target は too_weak で reject される（#299 の too-weak）
void test_random_neighborhood_gate_rejects_too_weak() {
    const CharacterBandReport report =
        check_random_neighborhood_below_kadoka(900.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "too_weak"));
    KADOKA_REQUIRE(!has_reason(report, "over_strength"));
}

// Kadoka 未満でも Random 近傍を外れる target は outside_random_neighborhood で reject される（#299）
void test_random_neighborhood_gate_rejects_outside_neighborhood() {
    const CharacterBandReport report =
        check_random_neighborhood_below_kadoka(1100.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "outside_random_neighborhood"));
    KADOKA_REQUIRE(!has_reason(report, "over_strength"));
}

// 帯の metadata（下端・上端）は、合格でも不合格でも記録される（#124 の target band metadata）
void test_band_records_metadata_on_pass_and_fail() {
    const CharacterBandReport pass = check_maru_kadoka_evaluate_band(1200.0, fixture_ratings());
    KADOKA_REQUIRE(pass.band_lower == 1100.0);
    KADOKA_REQUIRE(pass.band_upper == 1800.0);

    const CharacterBandReport fail = check_maru_kadoka_evaluate_band(1900.0, fixture_ratings());
    KADOKA_REQUIRE(!fail.passed);
    KADOKA_REQUIRE(fail.band_lower == 1100.0);
    KADOKA_REQUIRE(fail.band_upper == 1800.0);

    const CharacterBandReport neighborhood =
        check_random_neighborhood_below_kadoka(1020.0, fixture_ratings());
    KADOKA_REQUIRE(neighborhood.band_lower == 950.0);
    KADOKA_REQUIRE(neighborhood.band_upper == 1050.0);
}

// Maru と同じ rating の target は「Maru より強い」を満たさず、too_weak_for_band で不合格になる（境界）
void test_band_rejects_target_equal_to_maru() {
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1100.0, fixture_ratings());
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "too_weak_for_band"));
}

// 盤面の大きさ 6・8・10 は Maru–Evaluate の帯判定でも受け付け、それ以外は拒否する（#124 の 6/8/10）
void test_band_board_sizes_six_eight_ten() {
    CharacterBandOptions options;
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        options.board_size = size;
        KADOKA_REQUIRE(check_maru_kadoka_evaluate_band(1200.0, fixture_ratings(), options).passed);
    }
    options.board_size = 9;
    const CharacterBandReport report = check_maru_kadoka_evaluate_band(1200.0, fixture_ratings(), options);
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "unsupported_board_size"));
}

// 10x10 の character slice の入口として、board_size 10 でも同じ判定が働く（#299 の hook）
void test_ten_by_ten_slice_hook_uses_same_gate() {
    CharacterBandOptions options;
    options.board_size = 10;
    KADOKA_REQUIRE(check_random_neighborhood_below_kadoka(1020.0, fixture_ratings(), options).passed);

    options.board_size = 12;
    const CharacterBandReport report =
        check_random_neighborhood_below_kadoka(1020.0, fixture_ratings(), options);
    KADOKA_REQUIRE(!report.passed);
    KADOKA_REQUIRE(has_reason(report, "unsupported_board_size"));
}

}  // namespace

int main() {
    try {
        test_band_accepts_target_between_maru_and_evaluate();
        test_band_rejects_target_not_above_maru();
        test_band_rejects_over_strength();
        test_band_rejects_broken_reference_order();
        test_random_neighborhood_gate_accepts_near_random();
        test_random_neighborhood_gate_rejects_too_strong();
        test_random_neighborhood_gate_rejects_too_weak();
        test_random_neighborhood_gate_rejects_outside_neighborhood();
        test_ten_by_ten_slice_hook_uses_same_gate();
        test_band_records_metadata_on_pass_and_fail();
        test_band_rejects_target_equal_to_maru();
        test_band_board_sizes_six_eight_ten();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "character band tests passed\n";
    return 0;
}
