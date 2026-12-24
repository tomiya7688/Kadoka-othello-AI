#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/candidate_randomizer.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/seed_context.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::randomizer;

namespace {

/*
{
  "責務": { "heuristic_score": "テスト用に Heuristic・SideToMove・Estimated の ScoreValue を作る" },
  "引数": { "value": "score の値" },
  "戻り値": "尺度 eval.test.v1 の ScoreValue"
}
*/
ScoreValue heuristic_score(double value) {
    ScoreValue score;
    score.value = value;
    score.semantic = ScoreSemantic::Heuristic;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = "eval.test.v1";
    return score;
}

/*
{
  "責務": { "candidate": "手と値から RandomizerCandidate を作る" },
  "引数": { "row": "行", "col": "列", "value": "score の値" }
}
*/
RandomizerCandidate candidate(std::size_t row, std::size_t col, double value) {
    return RandomizerCandidate{Position{row, col}, heuristic_score(value)};
}

/*
{
  "責務": { "seed_for": "対局・手・用途を指定した乱数の文脈を作る" },
  "引数": { "root": "root seed", "ply": "手数", "purpose": "用途。空なら candidate_choice 以外も指定できる" },
  "戻り値": "component_id を kadoka.test.dan の SeedContext"
}
*/
SeedContext seed_for(std::uint64_t root, std::uint64_t ply, std::string purpose = "") {
    SeedContext context;
    context.root_seed = root;
    context.game_id = "g331";
    context.ply = ply;
    context.component_id = "kadoka.test.dan";
    context.purpose = purpose.empty() ? std::string(kSeedPurposeCandidateChoice) : purpose;
    return context;
}

/*
{
  "責務": { "softmax_profile": "テスト用の softmax 設定を作る" },
  "引数": { "temperature": "温度", "max_absolute_gap": "絶対 gap の上限（未指定なら無効）" }
}
*/
RandomizerProfile softmax_profile(double temperature, std::optional<double> max_absolute_gap = std::nullopt) {
    RandomizerProfile profile;
    profile.profile_id = "test_softmax";
    profile.kind = SelectionKind::Softmax;
    profile.temperature = temperature;
    profile.max_absolute_gap = max_absolute_gap;
    return profile;
}

/*
{
  "責務": { "move_key": "手の位置を集計用の整数キーにする（Position には順序が無いため）" },
  "引数": { "move": "手の位置" },
  "戻り値": "行 * 8 + 列"
}
*/
std::size_t move_key(Position move) {
    return move.row * 8 + move.col;
}

/*
{
  "責務": { "throws_invalid_argument": "関数を呼び、std::invalid_argument が投げられたかを返す" },
  "引数": { "fn": "呼び出す関数" },
  "戻り値": "invalid_argument が投げられたら true。投げなければ false、別の例外も false"
}
*/
template <typename Fn>
bool throws_invalid_argument(Fn fn) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (...) {
        return false;
    }
    return false;
}

void test_deterministic_best_and_coordinate_tie() {
    RandomizerProfile profile = make_default_profile("deterministic");
    // 同点（10）は座標の小さい (0,5) が選ばれる
    std::vector<RandomizerCandidate> candidates = {candidate(3, 3, 10.0), candidate(0, 5, 10.0), candidate(2, 1, 4.0)};
    RandomizerResult result = select_candidate(candidates, profile, std::nullopt);
    KADOKA_REQUIRE(result.selected == (Position{0, 5}));
    KADOKA_REQUIRE(result.rng_draws == 0);
    KADOKA_REQUIRE(result.entries.front().probability == 1.0);
    KADOKA_REQUIRE(result.profile_fingerprint == profile_fingerprint(profile));
}

void test_one_move_fast_path_no_rng() {
    // 候補が 1 つなら seed が無くても、乱数を消費せずに返す
    RandomizerResult plain = select_candidate({candidate(4, 4, -3.0)}, softmax_profile(1.0), std::nullopt);
    KADOKA_REQUIRE(plain.selected == (Position{4, 4}));
    KADOKA_REQUIRE(plain.rng_draws == 0);
    KADOKA_REQUIRE(plain.entries.size() == 1);
    KADOKA_REQUIRE(plain.entries.front().probability == 1.0);

    RandomizerResult with_seed =
        select_candidate({candidate(4, 4, -3.0)}, make_default_profile("dan_like_standard"), seed_for(9, 20));
    KADOKA_REQUIRE(with_seed.rng_draws == 0);
}

/*
{
  "責務": { "test_clear_gap_no_effect": "明確差（対象が best 1 手だけ）では乱数を使わず、best を必ず返すことを確認する（#106）" },
  "処理": ["best と 2 点以上低い手だけの候補で、多数の seed を試す", "選ばれた手が best で、rng_draws が 0 であることを確認する"]
}
*/
void test_clear_gap_no_effect() {
    RandomizerProfile profile = softmax_profile(1.0, 2.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 10.0), candidate(0, 1, 7.0), candidate(5, 5, 6.5)};
    for (std::uint64_t root = 1; root <= 200; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 0));
        KADOKA_REQUIRE(result.selected == (Position{0, 0}));
        KADOKA_REQUIRE(result.rng_draws == 0);
        KADOKA_REQUIRE(result.entries[0].eligible);
        KADOKA_REQUIRE(!result.entries[1].eligible);
    }
}

/*
{
  "責務": { "test_near_equal_only_diversifies": "近似候補がある時だけ乱数で複数の手が出ることを確認する（#106）" },
  "処理": ["best と同程度の 2 手を候補にし、seed を変えて選択結果の種類数を数える", "種類数が 2 以上になることを確認する"]
}
*/
void test_near_equal_only_diversifies() {
    RandomizerProfile profile = softmax_profile(1.0, 2.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 10.0), candidate(0, 1, 9.9)};
    std::set<std::size_t> seen;
    for (std::uint64_t root = 1; root <= 200; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 0));
        KADOKA_REQUIRE(result.rng_draws == 1);
        seen.insert(move_key(result.selected));
    }
    KADOKA_REQUIRE(seen.size() == 2);
}

/*
{
  "責務": { "test_zero_mode_matches_best_with_near_equal": "randomizer=0（Deterministic）は近似候補があっても best を返し、seed に依らないことを確認する（#106）" },
  "処理": ["同程度の候補を Deterministic で選ぶ", "seed の有無と値に依らず、同じ best を返すことを確認する"]
}
*/
void test_zero_mode_matches_best_with_near_equal() {
    RandomizerProfile profile = make_default_profile("deterministic");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 10.0), candidate(0, 1, 9.9)};
    RandomizerResult baseline = select_candidate(candidates, profile, std::nullopt);
    KADOKA_REQUIRE(baseline.selected == (Position{0, 0}));
    KADOKA_REQUIRE(baseline.rng_draws == 0);
    for (std::uint64_t root = 1; root <= 50; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 0));
        KADOKA_REQUIRE(result.selected == baseline.selected);
        KADOKA_REQUIRE(result.rng_draws == 0);
    }
}

/*
{
  "責務": { "test_legal_only_validation": "候補の手が現局面の合法手だけであることを確認し、非合法な手を拒否することを確認する（#106）" },
  "処理": ["白石 1 つと黒石 1 つの盤面を作る", "黒番で合法な (3,2) は通る", "石のある (3,4) は拒否される"]
}
*/
void test_legal_only_validation() {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    std::vector<RandomizerCandidate> legal = {candidate(3, 2, 10.0)};
    validate_legal_candidates(legal, board, Player::Black);
    std::vector<RandomizerCandidate> illegal = {candidate(3, 2, 10.0), candidate(3, 4, 9.0)};
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_legal_candidates(illegal, board, Player::Black); }));
}

void test_fixed_seed_exact_replay() {
    RandomizerProfile profile = make_default_profile("dan_like_standard");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 3.0), candidate(1, 2, 2.5), candidate(2, 2, 2.0),
                                                   candidate(3, 1, 1.0)};
    for (std::uint64_t ply = 0; ply < 30; ++ply) {
        RandomizerResult first = select_candidate(candidates, profile, seed_for(42, ply));
        RandomizerResult second = select_candidate(candidates, profile, seed_for(42, ply));
        KADOKA_REQUIRE(first.selected == second.selected);
        KADOKA_REQUIRE(first.selected_index == second.selected_index);
        KADOKA_REQUIRE(first.rng_draws == 1);
        for (std::size_t i = 0; i < first.entries.size(); ++i) {
            KADOKA_REQUIRE(first.entries[i].probability == second.entries[i].probability);
        }
    }
}

void test_seed_purpose_and_candidate_index_rules() {
    // 用途は candidate_choice に置き換えるため、opening_choice の文脈を渡しても結果は同じになる
    RandomizerProfile profile = softmax_profile(1.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 1.0), candidate(0, 1, 0.5), candidate(0, 2, 0.0)};
    for (std::uint64_t ply = 0; ply < 40; ++ply) {
        RandomizerResult as_candidate = select_candidate(candidates, profile, seed_for(7, ply));
        RandomizerResult as_opening =
            select_candidate(candidates, profile, seed_for(7, ply, std::string(kSeedPurposeOpeningChoice)));
        KADOKA_REQUIRE(as_candidate.selected == as_opening.selected);
    }
    // candidate_index を指定すると stream が候補ごとに割れるため拒否する
    SeedContext indexed = seed_for(7, 1);
    indexed.candidate_index = 2;
    KADOKA_REQUIRE(throws_invalid_argument([&] { select_candidate(candidates, profile, indexed); }));
    // seed が無い weighted 選択も拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] { select_candidate(candidates, profile, std::nullopt); }));
}

void test_input_order_permutation_stability() {
    RandomizerProfile profile = make_default_profile("dan_like_standard");
    std::vector<RandomizerCandidate> base = {candidate(0, 0, 3.0), candidate(1, 2, 2.5), candidate(2, 2, 2.0),
                                             candidate(3, 1, 2.0), candidate(5, 5, 0.5)};
    RandomizerResult reference = select_candidate(base, profile, seed_for(11, 5));
    std::vector<RandomizerCandidate> permuted = base;
    for (std::uint64_t round = 1; round <= 24; ++round) {
        // 入力順を乱数で並べ替える。結果は元の順序と同じでなければならない
        std::mt19937_64 shuffler(round);
        std::shuffle(permuted.begin(), permuted.end(), shuffler);
        RandomizerResult result = select_candidate(permuted, profile, seed_for(11, 5));
        KADOKA_REQUIRE(result.selected == reference.selected);
        KADOKA_REQUIRE(result.entries.size() == reference.entries.size());
        for (std::size_t i = 0; i < result.entries.size(); ++i) {
            KADOKA_REQUIRE(result.entries[i].move == reference.entries[i].move);
            KADOKA_REQUIRE(result.entries[i].probability == reference.entries[i].probability);
        }
    }
}

void test_different_seed_diversity() {
    RandomizerProfile profile = make_default_profile("dan_like_standard");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 3.0), candidate(1, 2, 2.9), candidate(2, 2, 2.8)};
    std::set<std::size_t> seen_moves;
    for (std::uint64_t root = 1; root <= 200; ++root) {
        seen_moves.insert(move_key(select_candidate(candidates, profile, seed_for(root, 3)).selected));
    }
    // 差の小さい 3 手は、異なる seed で複数の手が選ばれる
    KADOKA_REQUIRE(seen_moves.size() >= 2);
}

void test_exact_tie_equal_probability() {
    RandomizerProfile profile = softmax_profile(1.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 3, 5.0), candidate(0, 1, 5.0)};
    RandomizerResult result = select_candidate(candidates, profile, seed_for(3, 0));
    KADOKA_REQUIRE(result.entries.size() == 2);
    KADOKA_REQUIRE(std::fabs(result.entries[0].probability - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::fabs(result.entries[1].probability - 0.5) < 1e-12);
    // 同点は座標の小さい (0,1) が安定順の先頭になる
    KADOKA_REQUIRE(result.entries[0].move == (Position{0, 1}));
}

void test_huge_score_overflow_safety() {
    // 差が overflow する大きさでも例外にならず、確率は有限で合計 1 になる
    RandomizerProfile profile = softmax_profile(1.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 1.0e308), candidate(0, 1, -1.0e308),
                                                   candidate(0, 2, 1.0e308 * 0.5)};
    RandomizerResult result = select_candidate(candidates, profile, seed_for(5, 2));
    double sum = 0.0;
    for (const CandidateSelectionEntry& entry : result.entries) {
        KADOKA_REQUIRE(std::isfinite(entry.probability));
        sum += entry.probability;
    }
    KADOKA_REQUIRE(std::fabs(sum - 1.0) < 1e-12);
    // best から overflow するほど離れた手は選ばれない
    for (const CandidateSelectionEntry& entry : result.entries) {
        if (entry.score == -1.0e308) KADOKA_REQUIRE(entry.probability == 0.0);
    }
}

void test_nan_inf_rejected() {
    RandomizerProfile profile = softmax_profile(1.0);
    const double nan = std::nan("");
    const double inf = std::numeric_limits<double>::infinity();
    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { select_candidate({candidate(0, 0, 1.0), candidate(0, 1, nan)}, profile, seed_for(1, 0)); }));
    KADOKA_REQUIRE(throws_invalid_argument(
        [&] { select_candidate({candidate(0, 0, inf), candidate(0, 1, 1.0)}, profile, seed_for(1, 0)); }));
    // deterministic でも非有限の score は拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        select_candidate({candidate(0, 0, 1.0), candidate(0, 1, nan)}, make_default_profile("deterministic"),
                         std::nullopt);
    }));
}

void test_cutoff_gives_zero_probability_and_never_selected() {
    // gap 5 の手は絶対 gap 2 の cutoff で対象外になり、確率 0 で一度も選ばれない
    RandomizerProfile profile = softmax_profile(1.0, 2.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 10.0), candidate(0, 1, 9.5),
                                                   candidate(7, 7, 5.0)};
    RandomizerResult sample = select_candidate(candidates, profile, seed_for(1, 0));
    KADOKA_REQUIRE(sample.entries[2].eligible == false);
    KADOKA_REQUIRE(sample.entries[2].probability == 0.0);
    for (std::uint64_t root = 1; root <= 2000; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 0));
        KADOKA_REQUIRE(result.selected != (Position{7, 7}));
    }
}

void test_score_gap_safety_selected_within_gap() {
    RandomizerProfile profile = make_default_profile("low_variance");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 4.0), candidate(0, 1, 3.5), candidate(0, 2, 3.0),
                                                   candidate(0, 3, -10.0)};
    for (std::uint64_t root = 1; root <= 500; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 9));
        const CandidateSelectionEntry& chosen = result.entries[result.selected_index];
        KADOKA_REQUIRE(chosen.gap <= *profile.max_absolute_gap);
        KADOKA_REQUIRE(chosen.relative_gap <= *profile.max_relative_gap);
    }
}

void test_empirical_probability_matches_softmax() {
    // 差 1、温度 1 の 2 手は p = 1 / (1 + e^-1) ≒ 0.7311
    RandomizerProfile profile = softmax_profile(1.0);
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 1.0), candidate(0, 1, 0.0)};
    const double expected = 1.0 / (1.0 + std::exp(-1.0));
    KADOKA_REQUIRE(std::fabs(select_candidate(candidates, profile, seed_for(0, 0)).entries[0].probability - expected) <
                   1e-12);

    std::size_t best_count = 0;
    const std::size_t trials = 20000;
    for (std::uint64_t root = 1; root <= trials; ++root) {
        if (select_candidate(candidates, profile, seed_for(root, 1)).selected == (Position{0, 0})) ++best_count;
    }
    const double observed = static_cast<double>(best_count) / static_cast<double>(trials);
    KADOKA_REQUIRE(std::fabs(observed - expected) < 0.01);
}

void test_rank_weights_profile_ignores_score_scale() {
    // rank 重みは score の尺度に依らず、順位の重みの比で確率が決まる
    RandomizerProfile profile;
    profile.profile_id = "test_rank";
    profile.kind = SelectionKind::RankWeights;
    profile.rank_weights = {3.0, 1.0};
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 1000.0), candidate(0, 1, 0.0)};
    RandomizerResult result = select_candidate(candidates, profile, seed_for(2, 2));
    KADOKA_REQUIRE(std::fabs(result.entries[0].probability - 0.75) < 1e-12);
    KADOKA_REQUIRE(std::fabs(result.entries[1].probability - 0.25) < 1e-12);
    KADOKA_REQUIRE(result.rng_draws == 1);
}

void test_max_candidates_limits_eligibility() {
    RandomizerProfile profile = softmax_profile(10.0);
    profile.max_candidates = 2;
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 1.0), candidate(0, 1, 0.9), candidate(0, 2, 0.8)};
    RandomizerResult result = select_candidate(candidates, profile, seed_for(4, 4));
    KADOKA_REQUIRE(result.entries[2].eligible == false);
    KADOKA_REQUIRE(result.entries[2].probability == 0.0);
    KADOKA_REQUIRE(result.entries[0].eligible && result.entries[1].eligible);
}

void test_diversity_metrics_for_standard_profile() {
    // 同じ局面を多数の seed で評価し、ユニーク数・最善手の選択率・平均 gap を測る
    RandomizerProfile profile = make_default_profile("dan_like_standard");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 2.0), candidate(0, 1, 1.9), candidate(0, 2, 1.8),
                                                   candidate(0, 3, -6.0)};
    std::map<std::size_t, std::size_t> counts;
    double gap_sum = 0.0;
    std::size_t best_count = 0;
    const std::size_t trials = 5000;
    for (std::uint64_t root = 1; root <= trials; ++root) {
        RandomizerResult result = select_candidate(candidates, profile, seed_for(root, 12));
        ++counts[move_key(result.selected)];
        gap_sum += result.entries[result.selected_index].gap;
        if (result.selected_index == 0) ++best_count;
    }
    KADOKA_REQUIRE(counts.size() >= 2);
    KADOKA_REQUIRE(counts.count(move_key(Position{0, 3})) == 0);
    const double best_rate = static_cast<double>(best_count) / static_cast<double>(trials);
    KADOKA_REQUIRE(best_rate > 0.2 && best_rate < 0.9);
    const double mean_gap = gap_sum / static_cast<double>(trials);
    KADOKA_REQUIRE(mean_gap > 0.0 && mean_gap <= profile.max_absolute_gap.value());
}

void test_validation_and_fingerprint() {
    KADOKA_REQUIRE(throws_invalid_argument([] { make_default_profile("unknown"); }));

    RandomizerProfile bad_temperature = softmax_profile(0.0);
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_profile(bad_temperature); }));

    RandomizerProfile bad_id = make_default_profile("deterministic");
    bad_id.profile_id = "bad id|x";
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_profile(bad_id); }));

    RandomizerProfile bad_rank;
    bad_rank.profile_id = "test_rank";
    bad_rank.kind = SelectionKind::RankWeights;
    bad_rank.rank_weights = {0.0, 1.0};
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_profile(bad_rank); }));

    KADOKA_REQUIRE(throws_invalid_argument([&] { select_candidate({}, make_default_profile("deterministic"), std::nullopt); }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        select_candidate({candidate(1, 1, 1.0), candidate(1, 1, 0.5)}, softmax_profile(1.0), seed_for(1, 0));
    }));

    // 尺度が違う候補（別の尺度 ID）は混ぜない
    RandomizerCandidate other_scale = candidate(2, 2, 0.5);
    other_scale.score.scale_id = "eval.other.v1";
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        select_candidate({candidate(1, 1, 1.0), other_scale}, softmax_profile(1.0), seed_for(1, 0));
    }));

    // fingerprint は設定に依存し、同じ設定なら同じ値になる
    RandomizerProfile a = make_default_profile("dan_like_standard");
    RandomizerProfile b = make_default_profile("low_variance");
    KADOKA_REQUIRE(profile_fingerprint(a) == profile_fingerprint(a));
    KADOKA_REQUIRE(profile_fingerprint(a) != profile_fingerprint(b));
    RandomizerProfile a_changed = a;
    a_changed.temperature = 1.5;
    KADOKA_REQUIRE(profile_fingerprint(a) != profile_fingerprint(a_changed));
}

void test_probabilities_sum_to_one_with_cutoff() {
    RandomizerProfile profile = make_default_profile("dan_like_standard");
    std::vector<RandomizerCandidate> candidates = {candidate(0, 0, 3.0), candidate(0, 1, 2.0), candidate(0, 2, -2.0),
                                                   candidate(0, 3, -9.0)};
    RandomizerResult result = select_candidate(candidates, profile, seed_for(8, 8));
    double sum = 0.0;
    for (const CandidateSelectionEntry& entry : result.entries) sum += entry.probability;
    KADOKA_REQUIRE(std::fabs(sum - 1.0) < 1e-12);
    KADOKA_REQUIRE(result.entries[result.selected_index].eligible);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"deterministic_best_and_coordinate_tie", test_deterministic_best_and_coordinate_tie},
        {"one_move_fast_path_no_rng", test_one_move_fast_path_no_rng},
        {"clear_gap_no_effect", test_clear_gap_no_effect},
        {"near_equal_only_diversifies", test_near_equal_only_diversifies},
        {"zero_mode_matches_best_with_near_equal", test_zero_mode_matches_best_with_near_equal},
        {"legal_only_validation", test_legal_only_validation},
        {"fixed_seed_exact_replay", test_fixed_seed_exact_replay},
        {"seed_purpose_and_candidate_index_rules", test_seed_purpose_and_candidate_index_rules},
        {"input_order_permutation_stability", test_input_order_permutation_stability},
        {"different_seed_diversity", test_different_seed_diversity},
        {"exact_tie_equal_probability", test_exact_tie_equal_probability},
        {"huge_score_overflow_safety", test_huge_score_overflow_safety},
        {"nan_inf_rejected", test_nan_inf_rejected},
        {"cutoff_gives_zero_probability_and_never_selected", test_cutoff_gives_zero_probability_and_never_selected},
        {"score_gap_safety_selected_within_gap", test_score_gap_safety_selected_within_gap},
        {"empirical_probability_matches_softmax", test_empirical_probability_matches_softmax},
        {"rank_weights_profile_ignores_score_scale", test_rank_weights_profile_ignores_score_scale},
        {"max_candidates_limits_eligibility", test_max_candidates_limits_eligibility},
        {"diversity_metrics_for_standard_profile", test_diversity_metrics_for_standard_profile},
        {"validation_and_fingerprint", test_validation_and_fingerprint},
        {"probabilities_sum_to_one_with_cutoff", test_probabilities_sum_to_one_with_cutoff},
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
