#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <iostream>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/midgame_ablation.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::midgame_ablation;

namespace {

/*
{
  "責務": { "outcome": "対の内訳から、判定前の FeatureOutcome を作る（合成データの検査用）" },
  "引数": {
    "positions": "局面数",
    "wins": "full だけ正解の数",
    "losses": "ablation だけ正解の数",
    "passing": "正方向の slice の数"
  },
  "戻り値": { "FeatureOutcome": "判定前の結果" },
  "副作用": "なし"
}
*/
FeatureOutcome outcome(std::size_t positions, std::size_t wins, std::size_t losses, std::size_t passing) {
    FeatureOutcome result;
    result.feature = "synthetic";
    result.positions = positions;
    result.wins = wins;
    result.losses = losses;
    result.passing_slices = passing;
    result.p_value = binomial_sign_p_value(wins, losses);
    return result;
}

/*
{
  "責務": { "decide": "既定の条件と有意水準で判定を行い、判定後の結果を返す" },
  "引数": { "result": "判定前の結果" },
  "戻り値": { "FeatureOutcome": "判定後の結果" },
  "副作用": "なし"
}
*/
FeatureOutcome decide(FeatureOutcome result) {
    MidgameAblationOptions options;
    decide_feature_outcome(result, options, 0.05);
    return result;
}

/*
{
  "責務": { "make_synthetic_positions": "合成の中盤局面を、乱数で合法手を選ぶ対局から決定的に作る（学習データ・棋譜は使わない）" },
  "処理": [
    "初期局面から、乱数で選んだ合法手で進める（着手できない側は手番を渡す）",
    "空きマス数が 40 から 20 の間の局面を取る。前半は early_midgame、後半は late_midgame の slice にする",
    "参照手は reference_config で選んだ最善手にする（full の正解とずれるように作る）"
  ],
  "引数": {
    "count": "作る局面数（slice ごとではなく全体）",
    "seed": "乱数の seed",
    "reference_config": "参照手を決める設定"
  },
  "戻り値": { "vector<MidgameAblationPosition>": "合成局面の一覧" },
  "副作用": "なし"
}
*/
std::vector<MidgameAblationPosition> make_synthetic_positions(
    std::size_t count,
    std::uint32_t seed,
    const midgame::MidgameConfig& reference_config) {
    std::mt19937 rng(seed);
    std::vector<MidgameAblationPosition> result;
    Board board(8);
    Player side = Player::Black;
    while (result.size() < count) {
        std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            side = opponent(side);
            moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                board = Board(8);
                side = Player::Black;
                continue;
            }
        }
        std::size_t empty = 0;
        for (std::size_t r = 0; r < 8; ++r) {
            for (std::size_t c = 0; c < 8; ++c) {
                if (board.at(Position{r, c}) == Cell::Empty) {
                    ++empty;
                }
            }
        }
        if (empty <= 40 && empty >= 20) {
            const std::vector<midgame::CandidateEvaluation> candidates =
                midgame::evaluate_midgame(board, side, reference_config);
            const std::optional<std::size_t> best = midgame::select_best_midgame_candidate(candidates);
            MidgameAblationPosition item;
            item.slice = empty >= 30 ? "early_midgame" : "late_midgame";
            item.board = board;
            item.side = side;
            item.reference_move = candidates[*best].features.move;
            result.push_back(item);
        }
        std::uniform_int_distribution<std::size_t> pick(0, moves.size() - 1);
        rules::apply_move(board, moves[pick(rng)], side);
        side = opponent(side);
    }
    return result;
}

// 0.001953125 = 2 / 2^10（10 勝 0 敗の両側 p 値）
void test_binomial_sign_p_value() {
    KADOKA_REQUIRE(binomial_sign_p_value(0, 0) == 1.0);
    KADOKA_REQUIRE(std::abs(binomial_sign_p_value(10, 0) - 0.001953125) < 1e-12);
    KADOKA_REQUIRE(std::abs(binomial_sign_p_value(0, 10) - 0.001953125) < 1e-12);
    // 4 局中 1 局だけ差がある時は 2 * (1 + 4) / 16 = 0.625
    KADOKA_REQUIRE(std::abs(binomial_sign_p_value(3, 1) - 0.625) < 1e-12);
    KADOKA_REQUIRE(binomial_sign_p_value(5, 5) == 1.0);
    KADOKA_REQUIRE(binomial_sign_p_value(7, 3) == binomial_sign_p_value(3, 7));
}

// 局面数が min_positions に届かなければ、差が大きくても結論を出さない
void test_insufficient_positions_gives_no_verdict() {
    const FeatureOutcome result = decide(outcome(50, 40, 0, 2));
    KADOKA_REQUIRE(result.verdict == "insufficient_evidence");
}

// 有意に正方向で、必要な数の slice が正方向なら採用する
void test_clear_positive_is_adopted() {
    const FeatureOutcome result = decide(outcome(300, 150, 50, 2));
    KADOKA_REQUIRE(result.verdict == "adopt");
}

// 外すと参照手の一致が増える feature は、有意なら害として不採用
void test_clear_negative_is_rejected() {
    const FeatureOutcome result = decide(outcome(300, 50, 150, 3));
    KADOKA_REQUIRE(result.verdict == "reject_negative");
}

// 有意でも正方向の slice が 1 つだけなら、slice への依存として不採用
void test_single_slice_dependency_is_rejected() {
    const FeatureOutcome result = decide(outcome(300, 150, 50, 1));
    KADOKA_REQUIRE(result.verdict == "reject_slice_dependency");
}

// 差が有意でない時は効果なしとして不採用（採用の根拠にしない）
void test_insignificant_difference_is_no_effect() {
    const FeatureOutcome result = decide(outcome(200, 12, 8, 2));
    KADOKA_REQUIRE(result.verdict == "reject_no_effect");
}

// 対が 1 つも無い（全局面で選択が一致）は効果なしにする
void test_no_discordant_pairs_is_no_effect() {
    const FeatureOutcome result = decide(outcome(300, 0, 0, 0));
    KADOKA_REQUIRE(result.verdict == "reject_no_effect");
}

// 対の数が局面数を超える入力は、矛盾として拒否する
void test_inconsistent_counts_are_rejected() {
    bool threw = false;
    try {
        (void)decide(outcome(10, 8, 8, 0));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// feature の一覧は 19 件で、名前が一意、MidgameWeights の既定値の上で参照できる
void test_feature_specs_cover_all_weights() {
    const std::vector<MidgameFeatureSpec> specs = midgame_feature_specs();
    KADOKA_REQUIRE(specs.size() == 19);
    std::set<std::string> names;
    for (const MidgameFeatureSpec& spec : specs) {
        names.insert(spec.name);
    }
    KADOKA_REQUIRE(names.size() == specs.size());
    const midgame::MidgameWeights defaults{};
    KADOKA_REQUIRE(defaults.*(specs[0].weight) == defaults.openness);
}

// 合成局面で ablation を行い、full の一致率・対の整合・判定の集合を検査する
void test_runner_invariants_on_synthetic_positions() {
    midgame::MidgameConfig baseline;
    midgame::MidgameConfig reference_config;
    reference_config.weights = midgame::MidgameWeights{};
    reference_config.weights.opp_mobility = 0.0;
    reference_config.weights.corner = 0.0;
    const std::vector<MidgameAblationPosition> positions = make_synthetic_positions(60, 7, reference_config);

    MidgameAblationOptions options;
    options.min_positions = 50;
    options.min_positions_per_slice = 10;
    const MidgameAblationReport report = run_midgame_feature_ablation(positions, baseline, options);

    KADOKA_REQUIRE(report.position_count == positions.size());
    KADOKA_REQUIRE(report.features.size() == midgame_feature_specs().size());
    KADOKA_REQUIRE(std::abs(report.per_comparison_alpha - 0.05 / 19.0) < 1e-12);
    KADOKA_REQUIRE(report.full_agreement >= 0.0 && report.full_agreement <= 1.0);

    const std::set<std::string> allowed{
        "adopt", "reject_negative", "reject_no_effect", "reject_slice_dependency", "insufficient_evidence"};
    for (const FeatureOutcome& item : report.features) {
        KADOKA_REQUIRE(allowed.count(item.verdict) == 1);
        KADOKA_REQUIRE(item.wins + item.losses <= item.positions);
        KADOKA_REQUIRE(item.p_value >= 0.0 && item.p_value <= 1.0);
        std::size_t slice_positions = 0;
        std::size_t slice_wins = 0;
        std::size_t slice_losses = 0;
        for (const SliceOutcome& slice : item.slices) {
            slice_positions += slice.positions;
            slice_wins += slice.wins;
            slice_losses += slice.losses;
        }
        KADOKA_REQUIRE(slice_positions == item.positions);
        KADOKA_REQUIRE(slice_wins == item.wins);
        KADOKA_REQUIRE(slice_losses == item.losses);
    }
}

// 参照手を baseline の最善手にすると、full は全局面で正解で、負方向の対は 0 になる
void test_full_matching_reference_has_no_losses() {
    const std::vector<MidgameAblationPosition> positions = make_synthetic_positions(40, 11, midgame::MidgameConfig{});
    MidgameAblationOptions options;
    options.min_positions = 1;
    options.min_positions_per_slice = 1;
    const MidgameAblationReport report = run_midgame_feature_ablation(positions, midgame::MidgameConfig{}, options);

    KADOKA_REQUIRE(report.full_agreement == 1.0);
    for (const FeatureOutcome& item : report.features) {
        KADOKA_REQUIRE(item.losses == 0);
        KADOKA_REQUIRE(item.verdict != "reject_negative");
    }
}

// 同じ入力からは同じ判定と p 値が出る（決定的）
void test_runner_is_deterministic() {
    const std::vector<MidgameAblationPosition> positions = make_synthetic_positions(30, 3, midgame::MidgameConfig{});
    MidgameAblationOptions options;
    options.min_positions = 10;
    options.min_positions_per_slice = 5;
    const MidgameAblationReport first = run_midgame_feature_ablation(positions, midgame::MidgameConfig{}, options);
    const MidgameAblationReport second = run_midgame_feature_ablation(positions, midgame::MidgameConfig{}, options);
    KADOKA_REQUIRE(first.features.size() == second.features.size());
    for (std::size_t i = 0; i < first.features.size(); ++i) {
        KADOKA_REQUIRE(first.features[i].wins == second.features[i].wins);
        KADOKA_REQUIRE(first.features[i].losses == second.features[i].losses);
        KADOKA_REQUIRE(first.features[i].verdict == second.features[i].verdict);
        KADOKA_REQUIRE(first.features[i].p_value == second.features[i].p_value);
    }
}

// 空の局面集合、参照手が合法手でない局面は拒否する（fail closed）
void test_invalid_inputs_are_rejected() {
    MidgameAblationOptions options;
    bool threw = false;
    try {
        (void)run_midgame_feature_ablation({}, midgame::MidgameConfig{}, options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    MidgameAblationPosition bad;
    bad.slice = "early_midgame";
    bad.side = Player::Black;
    bad.reference_move = Position{0, 0};  // 初期局面では合法手ではない
    threw = false;
    try {
        (void)run_midgame_feature_ablation({bad}, midgame::MidgameConfig{}, options);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    MidgameAblationOptions bad_alpha;
    bad_alpha.family_alpha = 1.5;
    threw = false;
    try {
        validate_midgame_ablation_options(bad_alpha);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"binomial_sign_p_value", test_binomial_sign_p_value},
        {"insufficient_positions_gives_no_verdict", test_insufficient_positions_gives_no_verdict},
        {"clear_positive_is_adopted", test_clear_positive_is_adopted},
        {"clear_negative_is_rejected", test_clear_negative_is_rejected},
        {"single_slice_dependency_is_rejected", test_single_slice_dependency_is_rejected},
        {"insignificant_difference_is_no_effect", test_insignificant_difference_is_no_effect},
        {"no_discordant_pairs_is_no_effect", test_no_discordant_pairs_is_no_effect},
        {"inconsistent_counts_are_rejected", test_inconsistent_counts_are_rejected},
        {"feature_specs_cover_all_weights", test_feature_specs_cover_all_weights},
        {"runner_invariants_on_synthetic_positions", test_runner_invariants_on_synthetic_positions},
        {"full_matching_reference_has_no_losses", test_full_matching_reference_has_no_losses},
        {"runner_is_deterministic", test_runner_is_deterministic},
        {"invalid_inputs_are_rejected", test_invalid_inputs_are_rejected},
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
