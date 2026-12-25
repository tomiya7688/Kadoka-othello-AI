#include "kadoka_othello/midgame_ablation.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <stdexcept>

#include "kadoka_othello/dan_strength_gate.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::midgame_ablation {
namespace {

/*
{
  "責務": { "select_reference_matches": "中盤評価の結果から mid_score 最大の手を選び、参照手と一致するかを返す" },
  "処理": [
    "select_best_midgame_candidate で最善の候補を選ぶ（同点は先頭）",
    "最善の候補の手が参照手と一致するかを返す"
  ],
  "引数": {
    "board": "局面の盤面",
    "side": "手番",
    "reference": "参照手",
    "config": "中盤評価の設定"
  },
  "戻り値": { "bool": "最善手が参照手と一致した時 true" },
  "副作用": "なし",
  "エラー": { "std::domain_error": "mid_score が有限でない時（評価器から伝播する）" }
}
*/
bool selects_reference(const Board& board, Player side, Position reference, const midgame::MidgameConfig& config) {
    const std::vector<midgame::CandidateEvaluation> candidates = midgame::evaluate_midgame(board, side, config);
    const std::optional<std::size_t> best = midgame::select_best_midgame_candidate(candidates);
    if (!best) {
        return false;
    }
    return candidates[*best].features.move == reference;
}

/*
{
  "責務": { "validate_positions": "局面集合を検査する（空・8x8 以外・参照手が合法手でない局面を拒否する）" },
  "処理": [
    "局面集合が空でないこと",
    "各局面の盤面が 8x8 であること",
    "参照手が、その局面の手番の合法手に含まれること"
  ],
  "引数": { "positions": "検査する局面集合" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件に反する時" }
}
*/
void validate_positions(const std::vector<MidgameAblationPosition>& positions) {
    if (positions.empty()) {
        throw std::invalid_argument("midgame ablation: positions must not be empty");
    }
    for (const MidgameAblationPosition& item : positions) {
        if (item.board.size() != 8) {
            throw std::invalid_argument("midgame ablation: board must be 8x8");
        }
        const std::vector<Position> legal = rules::legal_moves(item.board, item.side);
        if (std::find(legal.begin(), legal.end(), item.reference_move) == legal.end()) {
            throw std::invalid_argument("midgame ablation: reference move is not legal");
        }
    }
}

}  // namespace

std::vector<MidgameFeatureSpec> midgame_feature_specs() {
    // 宣言の順と揃える。名前は MidgameWeights のフィールド名と同じ
    return {
        {"openness", &midgame::MidgameWeights::openness},
        {"opp_mobility", &midgame::MidgameWeights::opp_mobility},
        {"pass_pressure", &midgame::MidgameWeights::pass_pressure},
        {"reply_openness", &midgame::MidgameWeights::reply_openness},
        {"potential", &midgame::MidgameWeights::potential},
        {"frontier", &midgame::MidgameWeights::frontier},
        {"corner", &midgame::MidgameWeights::corner},
        {"corner_concession", &midgame::MidgameWeights::corner_concession},
        {"x_risk", &midgame::MidgameWeights::x_risk},
        {"c_risk", &midgame::MidgameWeights::c_risk},
        {"edge", &midgame::MidgameWeights::edge},
        {"stable", &midgame::MidgameWeights::stable},
        {"forced_pressure", &midgame::MidgameWeights::forced_pressure},
        {"quiet", &midgame::MidgameWeights::quiet},
        {"disc_gain", &midgame::MidgameWeights::disc_gain},
        {"disc_difference", &midgame::MidgameWeights::disc_difference},
        {"frontier_normalized", &midgame::MidgameWeights::frontier_normalized},
        {"exposure", &midgame::MidgameWeights::exposure},
        {"flip_cost", &midgame::MidgameWeights::flip_cost},
    };
}

double binomial_sign_p_value(std::size_t wins, std::size_t losses) {
    const std::size_t n = wins + losses;
    if (n == 0) {
        return 1.0;
    }
    const std::size_t k = std::min(wins, losses);
    // log C(n, i) - n log 2 を足し合わせ、確率の和を作る
    double tail = 0.0;
    const double log_n_fact = std::lgamma(static_cast<double>(n) + 1.0);
    for (std::size_t i = 0; i <= k; ++i) {
        const double log_choose = log_n_fact -
            std::lgamma(static_cast<double>(i) + 1.0) -
            std::lgamma(static_cast<double>(n - i) + 1.0);
        tail += std::exp(log_choose - static_cast<double>(n) * std::log(2.0));
    }
    return std::min(1.0, 2.0 * tail);
}

void validate_midgame_ablation_options(const MidgameAblationOptions& options) {
    if (options.min_positions == 0 || options.min_positions_per_slice == 0) {
        throw std::invalid_argument("midgame ablation: minimum position counts must be at least 1");
    }
    if (options.required_passing_slices == 0) {
        throw std::invalid_argument("midgame ablation: required_passing_slices must be at least 1");
    }
    if (!std::isfinite(options.family_alpha) || options.family_alpha <= 0.0 || options.family_alpha >= 1.0) {
        throw std::invalid_argument("midgame ablation: family_alpha must be in (0, 1)");
    }
}

void decide_feature_outcome(
    FeatureOutcome& outcome,
    const MidgameAblationOptions& options,
    double per_comparison_alpha) {
    validate_midgame_ablation_options(options);
    if (!std::isfinite(per_comparison_alpha) || per_comparison_alpha <= 0.0 || per_comparison_alpha >= 1.0) {
        throw std::invalid_argument("midgame ablation: per_comparison_alpha must be in (0, 1)");
    }
    if (outcome.wins + outcome.losses > outcome.positions) {
        throw std::invalid_argument("midgame ablation: wins and losses exceed positions");
    }

    // 局面数が足りない時は、どの向きの結論も出さない
    if (outcome.positions < options.min_positions) {
        outcome.verdict = "insufficient_evidence";
        outcome.reason = "局面数が min_positions に届かない";
        return;
    }
    if (outcome.wins == 0 && outcome.losses == 0) {
        outcome.verdict = "reject_no_effect";
        outcome.reason = "full と ablation の選択が全局面で一致（対が無い）";
        return;
    }
    if (outcome.p_value > per_comparison_alpha) {
        outcome.verdict = "reject_no_effect";
        outcome.reason = "符号検定で有意な差が無い";
        return;
    }
    if (outcome.losses > outcome.wins) {
        outcome.verdict = "reject_negative";
        outcome.reason = "feature を外すと参照手の一致が増える（害）";
        return;
    }
    if (outcome.passing_slices < options.required_passing_slices) {
        outcome.verdict = "reject_slice_dependency";
        outcome.reason = "正方向の slice が required_passing_slices に届かない";
        return;
    }
    outcome.verdict = "adopt";
    outcome.reason = "有意に正方向で、必要な数の slice が正方向";
}

MidgameAblationReport run_midgame_feature_ablation(
    const std::vector<MidgameAblationPosition>& positions,
    const midgame::MidgameConfig& baseline,
    const MidgameAblationOptions& options) {
    validate_midgame_ablation_options(options);
    validate_positions(positions);
    midgame::validate_midgame_config(baseline);

    const std::vector<MidgameFeatureSpec> specs = midgame_feature_specs();
    MidgameAblationReport report;
    report.position_count = positions.size();
    report.options = options;
    report.per_comparison_alpha = dan_gate::multiple_comparison_alpha(options.family_alpha, specs.size());

    // full の選択を局面ごとに 1 回だけ求める
    std::vector<bool> full_correct;
    full_correct.reserve(positions.size());
    std::size_t full_hits = 0;
    for (const MidgameAblationPosition& item : positions) {
        const bool hit = selects_reference(item.board, item.side, item.reference_move, baseline);
        full_correct.push_back(hit);
        if (hit) {
            ++full_hits;
        }
    }
    report.full_agreement = static_cast<double>(full_hits) / static_cast<double>(positions.size());

    for (const MidgameFeatureSpec& spec : specs) {
        midgame::MidgameConfig ablated = baseline;
        ablated.weights.*(spec.weight) = 0.0;
        midgame::validate_midgame_config(ablated);

        FeatureOutcome outcome;
        outcome.feature = spec.name;
        outcome.baseline_weight = baseline.weights.*(spec.weight);
        outcome.positions = positions.size();

        // slice ごとの対の数。名前の昇順に並ぶ map を使う
        std::map<std::string, SliceOutcome> by_slice;
        for (std::size_t i = 0; i < positions.size(); ++i) {
            const MidgameAblationPosition& item = positions[i];
            SliceOutcome& slice = by_slice[item.slice];
            slice.slice = item.slice;
            ++slice.positions;

            const bool ablation_hit = selects_reference(item.board, item.side, item.reference_move, ablated);
            if (full_correct[i] && !ablation_hit) {
                ++outcome.wins;
                ++slice.wins;
            } else if (!full_correct[i] && ablation_hit) {
                ++outcome.losses;
                ++slice.losses;
            }
        }

        for (const auto& [name, slice] : by_slice) {
            (void)name;
            if (slice.positions >= options.min_positions_per_slice && slice.wins > slice.losses) {
                ++outcome.passing_slices;
            }
            outcome.slices.push_back(slice);
        }
        outcome.p_value = binomial_sign_p_value(outcome.wins, outcome.losses);
        decide_feature_outcome(outcome, options, report.per_comparison_alpha);
        report.features.push_back(std::move(outcome));
    }
    return report;
}

}  // namespace kadoka::othello::midgame_ablation
