#include "misere/runtime.hpp"

#include <cmath>
#include <exception>
#include <utility>

#include "misere/features.hpp"
#include "misere/selfplay.hpp"

namespace kadoka::othello::misere {
namespace {

// 同点と見なす許容誤差（浮動小数点の丸めによる見かけ上の差を無視する）
constexpr double kTieEpsilon = 1e-12;

}  // namespace

/*
{
  "責務": { "MisereRuntime": "設定と任意の学習済み評価器から Runtime を作る（#322）" },
  "処理": ["設定と評価器を保持する。学習は行わない"],
  "引数": {
    "config": "設定",
    "model": "学習済み評価器。無ければ手作り基準のみ"
  }
}
*/
MisereRuntime::MisereRuntime(RuntimeConfig config, std::optional<LearnedEvaluator> model)
    : config_(config), model_(std::move(model)) {}

/*
{
  "責務": { "has_model": "学習済み評価器を持っているかを返す" },
  "戻り値": { "bool": "持っていれば真" }
}
*/
bool MisereRuntime::has_model() const noexcept {
    return model_.has_value();
}

/*
{
  "責務": { "fused_value": "葉の値（手作り基準と学習済み値の融合）を求める（#322）" },
  "処理": [
    "手作り基準の点数を kHandcraftedScale で割り、学習済み値と同じ桁に揃える",
    "学習済み値があれば、learned_weight で混ぜる。無ければ手作り基準だけを返す"
  ],
  "引数": { "board": "評価する盤面", "side": "評価する側" },
  "戻り値": { "double": "側視点の値（高いほど有利）" }
}
*/
double MisereRuntime::fused_value(const Board& board, Player side) const {
    const double handcrafted = evaluate_linear(baseline_weights(), board, side) / kHandcraftedScale;
    if (!model_.has_value()) return handcrafted;
    const double learned = model_->evaluate(board, side);
    return config_.learned_weight * learned + (1.0 - config_.learned_weight) * handcrafted;
}

/*
{
  "責務": { "choose_move": "盤面と手番側から、負けオセロの 1 手を提案する（#322）" },
  "処理": [
    "根の合法手を浅い探索で評価し、各手の点数を求める",
    "最善点数と同点の手の中から、tie_seed の乱数で 1 手を選ぶ（同じ入力なら同じ手）",
    "候補は合法手に限られるので、返す手は必ず合法手の一つ"
  ],
  "引数": {
    "board": "現在の盤面",
    "side": "手番側"
  },
  "戻り値": { "RuntimeDecision": "選んだ手と診断" }
}
*/
RuntimeDecision MisereRuntime::choose_move(const Board& board, Player side) const {
    RuntimeDecision decision;
    decision.diagnostics.learned_used = has_model();
    decision.diagnostics.fallback_reason = has_model() ? "" : "model_missing";
    if (has_model()) decision.diagnostics.model_version = model_->model_version;

    const LeafEvaluator leaf = [this](const Board& b, Player s) {
        return fused_value(b, s);
    };
    const SearchResult searched = search_best_move(board, side, config_.search, leaf);
    decision.diagnostics.candidates = searched.root_scores;
    decision.diagnostics.nodes = searched.nodes;
    decision.diagnostics.timed_out = searched.timed_out;

    if (!searched.best_move.has_value()) {
        // 合法手が無い（パス）
        return decision;
    }
    if (searched.root_scores.empty()) {
        // 打ち切りで完了した手が無い。先頭の合法手を返す
        decision.move = searched.best_move;
        return decision;
    }

    double best = searched.root_scores.front().second;
    for (const auto& candidate : searched.root_scores) {
        if (candidate.second > best) best = candidate.second;
    }
    std::vector<std::size_t> tied;
    for (std::size_t i = 0; i < searched.root_scores.size(); ++i) {
        if (searched.root_scores[i].second >= best - kTieEpsilon) tied.push_back(i);
    }
    decision.diagnostics.tie_count = tied.size();

    DeterministicRng rng(config_.tie_seed);
    const std::size_t chosen = tied[rng.index(tied.size())];
    decision.move = searched.root_scores[chosen].first;
    return decision;
}

/*
{
  "責務": { "load_model_or_fallback": "モデル JSON を読む。読めなければ理由を残して手作り基準だけで動くようにする（#322）" },
  "処理": [
    "空の文字列なら model_missing とする",
    "読めた時は学習済み評価器を返し、理由は空にする",
    "読めなかった時は空を返し、reason に model_invalid を入れる"
  ],
  "引数": {
    "text": "モデルの JSON 文字列",
    "reason": "読めなかった理由（出力）"
  },
  "戻り値": { "optional": "読めた評価器。読めなければ空" }
}
*/
std::optional<LearnedEvaluator> load_model_or_fallback(
    std::string_view text,
    std::string& reason) {
    if (text.empty()) {
        reason = "model_missing";
        return std::nullopt;
    }
    try {
        LearnedEvaluator evaluator = evaluator_from_json(text);
        reason.clear();
        return evaluator;
    } catch (const std::exception&) {
        reason = "model_invalid";
        return std::nullopt;
    }
}

}  // namespace kadoka::othello::misere
