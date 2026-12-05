#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "misere/learner.hpp"
#include "misere/search.hpp"

namespace kadoka::othello::misere {

// 手作り基準の点数を学習済み値と同じ桁に揃える除数
inline constexpr double kHandcraftedScale = 20.0;

/*
{
  "責務": { "RuntimeConfig": "負けオセロ AI の探索・融合・同点処理の設定を保持する（#322）" },
  "フィールド": {
    "search": "浅い探索の深さと打ち切り条件（depth 0 は探索せず葉評価のみ）",
    "learned_weight": "学習済み値の混合率（0 以上 1 以下）。モデルが無い時は使わない",
    "tie_seed": "同点の手を選ぶ乱数の seed（同じ入力なら同じ手を返す）"
  }
}
*/
struct RuntimeConfig {
    SearchOptions search{};
    double learned_weight{0.5};
    std::uint64_t tie_seed{1};
};

/*
{
  "責務": { "MoveDiagnostics": "1 手の決定理由と候補の点数を説明用に保持する（#322）" },
  "フィールド": {
    "learned_used": "学習済み値を使ったか",
    "fallback_reason": "学習済み値を使わなかった理由（使った時は空）",
    "model_version": "使ったモデルの版（使わない時は空）",
    "candidates": "根の合法手ごとの点数（探索の結果）",
    "tie_count": "最善点数と同点だった手の数",
    "nodes": "探索したノード数",
    "timed_out": "打ち切り条件に達したか"
  }
}
*/
struct MoveDiagnostics {
    bool learned_used{false};
    std::string fallback_reason;
    std::string model_version;
    std::vector<std::pair<Position, double>> candidates;
    std::size_t tie_count{0};
    std::uint64_t nodes{0};
    bool timed_out{false};
};

/*
{
  "責務": { "RuntimeDecision": "AI が返す 1 手の提案と診断を保持する（#322）" },
  "フィールド": {
    "move": "選んだ手。合法手が無い時は空（パス）。必ず合法手の一つ",
    "diagnostics": "決定の診断"
  },
  "補足": "AI の出力は提案であり、合法性と状態遷移は Game Core が判定する"
}
*/
struct RuntimeDecision {
    std::optional<Position> move;
    MoveDiagnostics diagnostics;
};

/*
{
  "責務": { "MisereRuntime": "手作り基準と学習済み値を融合し、浅い探索で負けオセロの手を選ぶ（#322, #323）" },
  "処理": [
    "葉の値は、手作り基準（kHandcraftedScale で割った値）と学習済み値の混合（learned_weight）",
    "モデルが無い時は手作り基準だけを使い、理由を診断に残す",
    "根の手は合法手だけを候補にし、同点は tie_seed の乱数で決める"
  ],
  "フィールド": {
    "config_": "設定",
    "model_": "学習済み評価器（無い時は手作り基準のみ）"
  },
  "補足": "AI Runtime は学習しない。学習結果は LearnedEvaluator として受け取るだけ"
}
*/
class MisereRuntime {
public:
    /*
    {
      "責務": { "MisereRuntime": "設定と任意の学習済み評価器から Runtime を作る" },
      "引数": {
        "config": "設定",
        "model": "学習済み評価器。無ければ手作り基準のみ"
      }
    }
    */
    explicit MisereRuntime(RuntimeConfig config = {}, std::optional<LearnedEvaluator> model = std::nullopt);

    /*
    {
      "責務": { "choose_move": "盤面と手番側から、負けオセロの 1 手を提案する" },
      "処理": [
        "根の合法手を探索し、各手の点数を求める",
        "最善点数と同点の手の中から、tie_seed の乱数で 1 手を選ぶ"
      ],
      "引数": {
        "board": "現在の盤面",
        "side": "手番側"
      },
      "戻り値": { "RuntimeDecision": "選んだ手と診断" }
    }
    */
    [[nodiscard]] RuntimeDecision choose_move(const Board& board, Player side) const;

    /*
    {
      "責務": { "fused_value": "葉の値（手作り基準と学習済み値の融合）を求める" },
      "引数": { "board": "評価する盤面", "side": "評価する側" },
      "戻り値": { "double": "側視点の値（高いほど有利）" }
    }
    */
    [[nodiscard]] double fused_value(const Board& board, Player side) const;

    /*
    {
      "責務": { "has_model": "学習済み評価器を持っているかを返す" },
      "戻り値": { "bool": "持っていれば真" }
    }
    */
    [[nodiscard]] bool has_model() const noexcept;

private:
    RuntimeConfig config_;
    std::optional<LearnedEvaluator> model_;
};

/*
{
  "責務": { "load_model_or_fallback": "モデル JSON を読む。読めなければ理由を残して手作り基準だけで動くようにする（#322）" },
  "処理": [
    "読めた時は学習済み評価器を返し、理由は空にする",
    "読めなかった時は空を返し、reason に model_invalid を入れる"
  ],
  "引数": {
    "text": "モデルの JSON 文字列（空なら model_missing とする）",
    "reason": "読めなかった理由（出力）"
  },
  "戻り値": { "optional": "読めた評価器。読めなければ空" }
}
*/
[[nodiscard]] std::optional<LearnedEvaluator> load_model_or_fallback(
    std::string_view text,
    std::string& reason);

}  // namespace kadoka::othello::misere
