// 学習の例（TrainingSample）の schema・目標の出所・検査・JSON の往復のテスト。
// 合成の教師ラベルだけを使い、学習データは読まない。

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/training_sample.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "expect_invalid": "式が invalid_argument を投げることを確かめる" },
  "引数": { "callable": "投げることを期待する処理" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
template <typename Callable>
void expect_invalid(Callable callable) {
    bool thrown = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "make_label": "合成の教師ラベルを作る（盤面サイズ・品質・policy 候補を指定できる）" },
  "引数": { "board_size": "盤面の一辺", "quality": "教師の品質", "with_policy": "policy_target を持つ候補を2つ入れるか" },
  "戻り値": { "TeacherLabel": "合成の教師ラベル" }
}
*/
TeacherLabel make_label(std::size_t board_size, TeacherQuality quality, bool with_policy) {
    TeacherLabel label;
    label.label_id = "synthetic-label";
    label.game_id = "synthetic-game";
    label.ply = 3;
    label.board_size = board_size;
    label.quality = quality;
    label.exact = quality == TeacherQuality::T0Exact;
    if (with_policy) {
        TeacherLabelCandidate a;
        a.move = Position{0, 1};
        a.policy_target = 0.25;
        TeacherLabelCandidate b;
        b.move = Position{board_size - 1, board_size - 1};
        b.policy_target = 0.75;
        label.candidates = {a, b};
    }
    return label;
}

/*
{
  "責務": { "test_board_sizes": "6・8・10 だけが許され、それ以外（4・7・9・12）は拒否されることを確かめる" }
}
*/
void test_board_sizes() {
    KADOKA_REQUIRE(is_supported_sample_board_size(6));
    KADOKA_REQUIRE(is_supported_sample_board_size(8));
    KADOKA_REQUIRE(is_supported_sample_board_size(10));
    KADOKA_REQUIRE(!is_supported_sample_board_size(4));
    KADOKA_REQUIRE(!is_supported_sample_board_size(7));
    KADOKA_REQUIRE(!is_supported_sample_board_size(9));
    KADOKA_REQUIRE(!is_supported_sample_board_size(12));
    expect_invalid([] { (void)training_sample_from_teacher_label(make_label(7, TeacherQuality::T0Exact, true), Player::Black, std::nullopt, 1.0, 1.0); });
}

/*
{
  "責務": { "test_source_mapping": "教師の品質ごとの目標の出所（T0→exact・T1〜T3→search・T4→terminal）を確かめる" }
}
*/
void test_source_mapping() {
    KADOKA_REQUIRE(target_source_for_quality(TeacherQuality::T0Exact) == TargetSource::Exact);
    KADOKA_REQUIRE(target_source_for_quality(TeacherQuality::T1StrongDeterministic) == TargetSource::Search);
    KADOKA_REQUIRE(target_source_for_quality(TeacherQuality::T2StrongEnsemble) == TargetSource::Search);
    KADOKA_REQUIRE(target_source_for_quality(TeacherQuality::T3SingleEngine) == TargetSource::Search);
    KADOKA_REQUIRE(target_source_for_quality(TeacherQuality::T4OutcomeOnly) == TargetSource::Terminal);
}

/*
{
  "責務": { "test_exact_round_trip_for_each_board_size": "6・8・10 のそれぞれで、exact の例を作って JSON に書き、読み直しても全項目が一致し、書き直すと同じ文字列になることを確かめる" }
}
*/
void test_exact_round_trip_for_each_board_size() {
    const std::size_t sizes[] = {6, 8, 10};
    for (const std::size_t size : sizes) {
        const TrainingSample sample = training_sample_from_teacher_label(
            make_label(size, TeacherQuality::T0Exact, true), Player::White, 0.1 + 0.2, 0.875, 2.5);
        KADOKA_REQUIRE(sample.target_source == TargetSource::Exact);
        KADOKA_REQUIRE(sample.policy.size() == 2);

        const std::string text = training_sample_to_json(sample);
        const TrainingSample back = training_sample_from_json(text);
        KADOKA_REQUIRE(back.board_size == size);
        KADOKA_REQUIRE(back.side_to_move == Player::White);
        KADOKA_REQUIRE(back.target_source == TargetSource::Exact);
        KADOKA_REQUIRE(back.teacher_quality == TeacherQuality::T0Exact);
        KADOKA_REQUIRE(back.policy.size() == 2);
        KADOKA_REQUIRE(back.policy[1].move == (Position{size - 1, size - 1}));
        KADOKA_REQUIRE(back.policy[1].probability == 0.75);
        // 0.1 + 0.2 は 17 桁で書くと読み直しても同じ値になる
        KADOKA_REQUIRE(back.value.has_value() && *back.value == 0.1 + 0.2);
        KADOKA_REQUIRE(back.confidence == 0.875);
        KADOKA_REQUIRE(back.sample_weight == 2.5);
        KADOKA_REQUIRE(training_sample_to_json(back) == text);
    }
}

/*
{
  "責務": { "test_terminal_contract": "T4 の対局結果だけの例は policy を持たず、value と石数差の符号が一致する時だけ作れることを確かめる" }
}
*/
void test_terminal_contract() {
    TeacherLabel terminal_label = make_label(8, TeacherQuality::T4OutcomeOnly, false);
    terminal_label.final_disc_difference = -6;
    const TrainingSample sample = training_sample_from_teacher_label(
        terminal_label, Player::Black, -1.0, 1.0, 1.0);
    KADOKA_REQUIRE(sample.target_source == TargetSource::Terminal);
    KADOKA_REQUIRE(sample.policy.empty());

    // 石数差が無いと terminal にならない
    expect_invalid([] { (void)training_sample_from_teacher_label(make_label(8, TeacherQuality::T4OutcomeOnly, false), Player::Black, -1.0, 1.0, 1.0); });

    TrainingSample bad = sample;
    bad.final_disc_difference = 4;  // 石数差は正なのに value は負
    expect_invalid([&bad] { validate_training_sample(bad); });

    TrainingSample with_policy = sample;
    with_policy.final_disc_difference = -4;
    with_policy.policy = {TrainingPolicyEntry{Position{0, 0}, 1.0}};
    expect_invalid([&with_policy] { validate_training_sample(with_policy); });
}

/*
{
  "責務": { "test_search_and_exact_mismatch": "search の例は value を持たなくてもよく、出所と品質が合わない例は拒否されることを確かめる" }
}
*/
void test_search_and_mismatch() {
    const TrainingSample sample = training_sample_from_teacher_label(
        make_label(6, TeacherQuality::T2StrongEnsemble, true), Player::Black, std::nullopt, 0.5, 1.0);
    KADOKA_REQUIRE(sample.target_source == TargetSource::Search);
    KADOKA_REQUIRE(!sample.value.has_value());
    const TrainingSample back = training_sample_from_json(training_sample_to_json(sample));
    KADOKA_REQUIRE(!back.value.has_value());

    TrainingSample mismatch = sample;
    mismatch.target_source = TargetSource::Exact;  // T2 なのに exact とする
    expect_invalid([&mismatch] { validate_training_sample(mismatch); });
}

/*
{
  "責務": { "test_rejects_non_finite_and_out_of_range": "NaN・無限大・範囲外の値・重み・確率・policy の不正を拒否することを確かめる" }
}
*/
void test_rejects_non_finite_and_out_of_range() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const TrainingSample base = training_sample_from_teacher_label(
        make_label(10, TeacherQuality::T0Exact, true), Player::Black, 0.5, 1.0, 1.0);

    TrainingSample s = base;
    s.value = nan;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.value = 1.5;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.confidence = inf;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.confidence = 1.5;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.sample_weight = -0.1;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.sample_weight = nan;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.policy[0].probability = nan;
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.policy[0].probability = 0.5;  // 合計が 1 にならない
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.policy[1].move = s.policy[0].move;  // 重複
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.policy[0].move = Position{10, 0};  // 盤外
    expect_invalid([&s] { validate_training_sample(s); });
    s = base;
    s.schema_version = 2;
    expect_invalid([&s] { validate_training_sample(s); });
}

/*
{
  "責務": { "test_json_rejects_bad_input": "書式違い・未知の版・項目不足・余分な文字・不正な数値を読み込みで拒否することを確かめる" }
}
*/
void test_json_rejects_bad_input() {
    const std::string good = training_sample_to_json(training_sample_from_teacher_label(
        make_label(6, TeacherQuality::T0Exact, true), Player::Black, 0.5, 1.0, 1.0));

    auto replace = [&good](const std::string& from, const std::string& to) {
        const std::size_t pos = good.find(from);
        KADOKA_REQUIRE(pos != std::string::npos);
        std::string copy = good;
        copy.replace(pos, from.size(), to);
        return copy;
    };

    expect_invalid([&] { (void)training_sample_from_json(replace("kadoka.training_sample.v1", "kadoka.other.v1")); });
    expect_invalid([&] { (void)training_sample_from_json(replace("\"schema_version\":1", "\"schema_version\":2")); });
    expect_invalid([&] { (void)training_sample_from_json(replace("\"board_size\":6", "\"board_size\":7")); });
    expect_invalid([&] { (void)training_sample_from_json(replace("\"side_to_move\":\"black\"", "\"side_to_move\":\"red\"")); });
    expect_invalid([&] { (void)training_sample_from_json(replace("\"sample_weight\":1", "\"sample_weight\":-1")); });
    expect_invalid([&] { (void)training_sample_from_json(good + " x"); });
    expect_invalid([&] { (void)training_sample_from_json("[]"); });
    expect_invalid([&] { (void)training_sample_from_json(replace("\"confidence\":1", "\"confidence\":\"1\"")); });
}

}  // namespace

int main() {
    test_board_sizes();
    test_source_mapping();
    test_exact_round_trip_for_each_board_size();
    test_terminal_contract();
    test_search_and_mismatch();
    test_rejects_non_finite_and_out_of_range();
    test_json_rejects_bad_input();
    return 0;
}
