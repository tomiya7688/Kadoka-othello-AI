// 蒸留目標（DistillTarget）の policy・Q・value・代替手・出所・JSON のテスト。
// 合成の教師ラベルだけを使い、学習データは読まない。

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/distill_target.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 許容誤差（浮動小数の丸め誤差を許す）
constexpr double kEps = 1e-9;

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
  "責務": { "candidate": "合成の候補を作る（手・評価値・Q・regret・policy_target を指定する）" },
  "引数": { "move": "手", "value": "評価値（無ければ nullopt）", "q": "Q（無ければ nullopt）", "regret": "regret（無ければ nullopt）", "policy": "policy_target（無ければ nullopt）" },
  "戻り値": { "TeacherLabelCandidate": "合成の候補" }
}
*/
TeacherLabelCandidate candidate(
    Position move,
    std::optional<double> value,
    std::optional<double> q,
    std::optional<double> regret,
    std::optional<double> policy) {
    TeacherLabelCandidate c;
    c.move = move;
    c.engine_count = 1;
    c.value = value;
    c.q = q;
    c.regret = regret;
    c.policy_target = policy;
    return c;
}

/*
{
  "責務": { "make_exact_label": "合成の T0 ラベルを作る。候補は 3 手（最善・同点・劣る手）で、盤面サイズを指定できる" },
  "引数": { "board_size": "盤面の一辺" },
  "戻り値": { "TeacherLabel": "合成の T0 ラベル" }
}
*/
TeacherLabel make_exact_label(std::size_t board_size) {
    TeacherLabel label;
    label.label_id = "synthetic-exact";
    label.label_version = 2;
    label.game_id = "synthetic-game";
    label.ply = 7;
    label.board_size = board_size;
    label.quality = TeacherQuality::T0Exact;
    label.exact = true;
    label.selected_move = Position{0, 1};
    label.teacher_best_set = {Position{0, 1}, Position{1, 0}};
    ScoreValue best;
    best.value = 32.0;
    label.best_value = best;
    label.final_disc_difference = -64;
    label.candidates = {
        candidate(Position{0, 1}, 32.0, std::nullopt, 0.0, 0.5),
        candidate(Position{1, 0}, 32.0, std::nullopt, 0.0, 0.25),
        candidate(Position{1, 1}, 16.0, std::nullopt, 16.0, 0.25),
    };
    return label;
}

/*
{
  "責務": { "test_recipe_validation": "規則の既定値は有効で、温度・尺度・重み・閾値・識別子の不正を拒否することを確かめる" }
}
*/
void test_recipe_validation() {
    DistillRecipe recipe;
    validate_distill_recipe(recipe);

    DistillRecipe bad = recipe;
    bad.q_temperature = 0.0;
    expect_invalid([&] { validate_distill_recipe(bad); });
    bad = recipe;
    bad.value_scale = -1.0;
    expect_invalid([&] { validate_distill_recipe(bad); });
    bad = recipe;
    bad.root_value_weight = 1.5;
    expect_invalid([&] { validate_distill_recipe(bad); });
    bad = recipe;
    bad.alternative_regret_threshold = -0.1;
    expect_invalid([&] { validate_distill_recipe(bad); });
    bad = recipe;
    bad.recipe_id = "";
    expect_invalid([&] { validate_distill_recipe(bad); });
}

/*
{
  "責務": { "test_q_softmax_policy": "Q の softmax が合計 1 で、Q の高い手ほど確率が高く、既知の値と一致することを確かめる" }
}
*/
void test_q_softmax_policy() {
    TeacherLabel label;
    label.label_id = "q-label";
    label.board_size = 8;
    label.quality = TeacherQuality::T2StrongEnsemble;
    label.candidates = {
        candidate(Position{0, 0}, std::nullopt, 1.0, std::nullopt, std::nullopt),
        candidate(Position{0, 1}, 0.0, std::nullopt, std::nullopt, std::nullopt),
        candidate(Position{0, 2}, -1.0, std::nullopt, std::nullopt, std::nullopt),
    };
    DistillRecipe recipe;
    recipe.policy_source = DistillPolicySource::QSoftmax;
    recipe.q_temperature = 1.0;

    const DistillTarget target = build_distill_target(label, recipe, {});
    KADOKA_REQUIRE(target.policy_available);
    KADOKA_REQUIRE(target.target_source == TargetSource::Search);

    // 最大値 1.0 を引いて exp を取る。値は exp(0), exp(-1), exp(-2) を正規化したもの
    const double e0 = 1.0;
    const double e1 = std::exp(-1.0);
    const double e2 = std::exp(-2.0);
    const double sum = e0 + e1 + e2;
    KADOKA_REQUIRE(std::fabs(target.actions[0].policy - e0 / sum) < kEps);
    KADOKA_REQUIRE(std::fabs(target.actions[1].policy - e1 / sum) < kEps);
    KADOKA_REQUIRE(std::fabs(target.actions[2].policy - e2 / sum) < kEps);
    // value を Q の代わりに使う候補は、q が無いので value を Q として写す
    KADOKA_REQUIRE(target.actions[1].q && std::fabs(*target.actions[1].q - 0.0) < kEps);
}

/*
{
  "責務": { "test_q_softmax_temperature": "温度が小さいほど最善手へ集中し、大きいほど一様に近づくことを確かめる" }
}
*/
void test_q_softmax_temperature() {
    TeacherLabel label;
    label.label_id = "temperature-label";
    label.board_size = 6;
    label.candidates = {
        candidate(Position{0, 0}, std::nullopt, 2.0, std::nullopt, std::nullopt),
        candidate(Position{0, 1}, std::nullopt, 0.0, std::nullopt, std::nullopt),
    };
    DistillRecipe sharp;
    sharp.q_temperature = 0.1;
    DistillRecipe flat;
    flat.q_temperature = 100.0;
    const DistillTarget a = build_distill_target(label, sharp, {});
    const DistillTarget b = build_distill_target(label, flat, {});
    KADOKA_REQUIRE(a.actions[0].policy > 0.99);
    KADOKA_REQUIRE(std::fabs(b.actions[0].policy - 0.5) < 0.01);
}

/*
{
  "責務": { "test_teacher_policy_and_uniform": "教師の policy_target は合計 1 に正規化され、同点の最善手は一様になることを確かめる" }
}
*/
void test_teacher_policy_and_uniform() {
    const TeacherLabel label = make_exact_label(8);

    DistillRecipe from_teacher;
    from_teacher.policy_source = DistillPolicySource::TeacherPolicy;
    const DistillTarget a = build_distill_target(label, from_teacher, {});
    KADOKA_REQUIRE(a.policy_available);
    KADOKA_REQUIRE(std::fabs(a.actions[0].policy - 0.5) < kEps);
    KADOKA_REQUIRE(std::fabs(a.actions[2].policy - 0.25) < kEps);

    DistillRecipe uniform;
    uniform.policy_source = DistillPolicySource::TeacherBestUniform;
    const DistillTarget b = build_distill_target(label, uniform, {});
    KADOKA_REQUIRE(b.policy_available);
    KADOKA_REQUIRE(std::fabs(b.actions[0].policy - 0.5) < kEps);
    KADOKA_REQUIRE(std::fabs(b.actions[1].policy - 0.5) < kEps);
    KADOKA_REQUIRE(b.actions[2].policy == 0.0);
    KADOKA_REQUIRE(b.actions[0].teacher_best && b.actions[1].teacher_best && !b.actions[2].teacher_best);
}

/*
{
  "責務": { "test_visits_policy": "訪問数から policy を作り、同じ手の訪問は合算し、候補外の手は拒否し、合計 0 は作れないと記録することを確かめる" }
}
*/
void test_visits_policy() {
    const TeacherLabel label = make_exact_label(10);
    DistillRecipe recipe;
    recipe.policy_source = DistillPolicySource::Visits;

    const std::vector<DistillVisitCount> visits = {
        {Position{0, 1}, 3},
        {Position{1, 0}, 1},
        {Position{1, 0}, 0},
    };
    const DistillTarget target = build_distill_target(label, recipe, visits);
    KADOKA_REQUIRE(target.policy_available);
    KADOKA_REQUIRE(std::fabs(target.actions[0].policy - 0.75) < kEps);
    KADOKA_REQUIRE(std::fabs(target.actions[1].policy - 0.25) < kEps);
    KADOKA_REQUIRE(target.actions[2].policy == 0.0);

    expect_invalid([&] { (void)build_distill_target(label, recipe, {{Position{5, 5}, 1}}); });

    const DistillTarget none = build_distill_target(label, recipe, {{Position{0, 1}, 0}});
    KADOKA_REQUIRE(!none.policy_available);
    KADOKA_REQUIRE(none.policy_unavailable_reason == "no_visits");
    KADOKA_REQUIRE(none.actions[0].policy == 0.0);
}

/*
{
  "責務": { "test_value_mix": "根の評価値と終局の石数差を value_scale で写し、重みで混ぜることを確かめる" }
}
*/
void test_value_mix() {
    const TeacherLabel label = make_exact_label(8);
    DistillRecipe recipe;
    recipe.value_scale = 64.0;
    recipe.root_value_weight = 0.5;
    const DistillTarget target = build_distill_target(label, recipe, {});
    // 根の評価値 32/64 = 0.5、終局の石数差 -64/64 = -1、重み 0.5 で -0.25
    KADOKA_REQUIRE(target.root_value && std::fabs(*target.root_value - 0.5) < kEps);
    KADOKA_REQUIRE(target.terminal_value && std::fabs(*target.terminal_value + 1.0) < kEps);
    KADOKA_REQUIRE(target.value && std::fabs(*target.value + 0.25) < kEps);

    // 石数差が無いラベル（T0 以外）は根の評価値だけを使う
    TeacherLabel no_terminal = label;
    no_terminal.final_disc_difference.reset();
    const DistillTarget root_only = build_distill_target(no_terminal, recipe, {});
    KADOKA_REQUIRE(root_only.value && std::fabs(*root_only.value - 0.5) < kEps);
    KADOKA_REQUIRE(!root_only.terminal_value);
}

/*
{
  "責務": { "test_alternatives": "選んだ手を除き、regret が閾値以下の手だけを代替手にすることを確かめる" }
}
*/
void test_alternatives() {
    const TeacherLabel label = make_exact_label(8);
    DistillRecipe recipe;
    recipe.alternative_regret_threshold = 0.0;
    const DistillTarget tie_only = build_distill_target(label, recipe, {});
    // 選んだ手（regret 0）は除き、同点の (1,0)（regret 0）だけが代替手になる
    KADOKA_REQUIRE(tie_only.alternative_moves.size() == 1);
    KADOKA_REQUIRE(tie_only.alternative_moves[0] == (Position{1, 0}));

    recipe.alternative_regret_threshold = 16.0;
    const DistillTarget wide = build_distill_target(label, recipe, {});
    KADOKA_REQUIRE(wide.alternative_moves.size() == 2);
    KADOKA_REQUIRE(wide.actions[2].alternative);
}

/*
{
  "責務": { "test_q_prefers_q_over_value": "候補の Q があれば value より Q を使うことを確かめる" }
}
*/
void test_q_prefers_q_over_value() {
    TeacherLabel label;
    label.label_id = "q-first";
    label.board_size = 8;
    label.candidates = {candidate(Position{2, 2}, 5.0, 1.5, std::nullopt, std::nullopt)};
    DistillRecipe recipe;
    const DistillTarget target = build_distill_target(label, recipe, {});
    KADOKA_REQUIRE(target.actions[0].q && std::fabs(*target.actions[0].q - 1.5) < kEps);
}

/*
{
  "責務": { "test_provenance": "T1 の探索記録（完了深さ・ノード数・安定深さ）と評価元の数が写ることを確かめる" }
}
*/
void test_provenance() {
    TeacherLabel label = make_exact_label(6);
    label.quality = TeacherQuality::T1StrongDeterministic;
    label.exact = false;
    label.candidates[0].engine_count = 1;
    label.candidates[0].value_stddev = 0.5;
    StrongSearchSummary summary;
    summary.completed_depth = 12;
    summary.nodes = 123456;
    summary.stable_depth_count = 3;
    summary.best_move = Position{0, 1};
    label.strong_search = summary;
    label.excluded_value_count = 2;

    const DistillTarget target = build_distill_target(label, DistillRecipe{}, {});
    KADOKA_REQUIRE(target.target_source == TargetSource::Search);
    KADOKA_REQUIRE(target.search_depth && *target.search_depth == 12);
    KADOKA_REQUIRE(target.search_nodes && *target.search_nodes == 123456);
    KADOKA_REQUIRE(target.stable_depth_count && *target.stable_depth_count == 3);
    KADOKA_REQUIRE(target.engine_count == 1);
    KADOKA_REQUIRE(target.value_stddev && std::fabs(*target.value_stddev - 0.5) < kEps);
    KADOKA_REQUIRE(target.excluded_value_count == 2);
}

/*
{
  "責務": { "test_terminal_label": "候補の無い T4 ラベルでは policy と value が無く、出所が terminal になることを確かめる" }
}
*/
void test_terminal_label() {
    TeacherLabel label;
    label.label_id = "terminal";
    label.board_size = 10;
    label.quality = TeacherQuality::T4OutcomeOnly;
    const DistillTarget target = build_distill_target(label, DistillRecipe{}, {});
    KADOKA_REQUIRE(target.target_source == TargetSource::Terminal);
    KADOKA_REQUIRE(!target.policy_available);
    KADOKA_REQUIRE(target.policy_unavailable_reason == "no_q");
    KADOKA_REQUIRE(!target.value);
    KADOKA_REQUIRE(target.actions.empty());
}

/*
{
  "責務": { "test_board_sizes_and_invariants": "6・8・10 で作れ、盤面サイズ外と不正な合計は拒否することを確かめる" }
}
*/
void test_board_sizes_and_invariants() {
    for (const std::size_t size : {6, 8, 10}) {
        (void)build_distill_target(make_exact_label(size), DistillRecipe{}, {});
    }
    expect_invalid([] { (void)build_distill_target(make_exact_label(7), DistillRecipe{}, {}); });

    DistillTarget target = build_distill_target(make_exact_label(8), DistillRecipe{}, {});
    target.actions[0].policy += 0.1;
    expect_invalid([&] { validate_distill_target(target); });
    expect_invalid([&] { (void)distill_target_to_json(target); });

    DistillTarget dangling = build_distill_target(make_exact_label(8), DistillRecipe{}, {});
    dangling.alternative_moves = {Position{0, 1}};
    expect_invalid([&] { validate_distill_target(dangling); });
}

/*
{
  "責務": { "test_json_is_deterministic": "同じ目標は同じ JSON になり、規則の識別子と policy 元が入ることを確かめる" }
}
*/
void test_json_is_deterministic() {
    const TeacherLabel label = make_exact_label(8);
    DistillRecipe recipe;
    recipe.recipe_id = "distill-test-v1";
    recipe.policy_source = DistillPolicySource::TeacherBestUniform;
    const std::string first = distill_target_to_json(build_distill_target(label, recipe, {}));
    const std::string second = distill_target_to_json(build_distill_target(label, recipe, {}));
    KADOKA_REQUIRE(first == second);
    KADOKA_REQUIRE(first.find("\"format\":\"kadoka.distill_target.v1\"") != std::string::npos);
    KADOKA_REQUIRE(first.find("\"recipe_id\":\"distill-test-v1\"") != std::string::npos);
    KADOKA_REQUIRE(first.find("\"source\":\"teacher_best_uniform\"") != std::string::npos);
    KADOKA_REQUIRE(first.find("\"target_source\":\"exact\"") != std::string::npos);
}

}  // namespace

int main() {
    test_recipe_validation();
    test_q_softmax_policy();
    test_q_softmax_temperature();
    test_teacher_policy_and_uniform();
    test_visits_policy();
    test_value_mix();
    test_alternatives();
    test_q_prefers_q_over_value();
    test_provenance();
    test_terminal_label();
    test_board_sizes_and_invariants();
    test_json_is_deterministic();
    return 0;
}
