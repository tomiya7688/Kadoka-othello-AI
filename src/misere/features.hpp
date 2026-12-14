#pragma once

#include <array>
#include <cstddef>

#include "kadoka_othello/board.hpp"

namespace kadoka::othello::misere {

// 負けオセロ専用の特徴量の数（すべて「自分 − 相手」の差分）
inline constexpr std::size_t kFeatureCount = 7;
// 局面の段階（序盤・中盤・終盤）の数
inline constexpr std::size_t kPhaseCount = 3;

/*
{
  "責務": { "FeatureVector": "1 局面の負けオセロ特徴量（自分 − 相手の差分）を保持する（#319）" },
  "フィールド": {
    "values": "特徴量の値。順に石数差・着手可能数差・フロンティア差・角差・X/C差・辺差・強制パス差"
  },
  "補足": "すべて自分視点の差分なので、評価は手番に依らず反対称になる"
}
*/
struct FeatureVector {
    std::array<double, kFeatureCount> values{};
};

/*
{
  "責務": { "PhaseWeights": "段階ごとの特徴量の重み表を保持する（#319）" },
  "補足": "[段階][特徴量] の二次元配列。値が大きいほど、その特徴量が自分に有利であることを表す"
}
*/
using PhaseWeights = std::array<std::array<double, kFeatureCount>, kPhaseCount>;

/*
{
  "責務": { "phase_index": "空きマス数から局面の段階（0=序盤, 1=中盤, 2=終盤）を決める" },
  "処理": [
    "空きマスの割合が半分以上なら序盤",
    "空きマスの割合が四分の一以上なら中盤",
    "それ未満なら終盤"
  ],
  "引数": { "board": "判定する盤面" },
  "戻り値": { "size_t": "段階の番号（0 以上 kPhaseCount 未満）" }
}
*/
[[nodiscard]] std::size_t phase_index(const Board& board) noexcept;

/*
{
  "責務": { "extract_features": "盤面から、指定した側視点の負けオセロ特徴量を抽出する" },
  "処理": [
    "石数・着手可能数・フロンティア・角・X/C・辺の自分と相手の差分を数える",
    "強制パス差は、各側の着手のうち相手に合法手が無くなる手の数の差とする",
    "手番には依存せず、両側の合法手を独立に数える"
  ],
  "引数": {
    "board": "評価する盤面",
    "side": "評価する側（この側に有利な値を正とする）"
  },
  "戻り値": { "FeatureVector": "抽出した特徴量" },
  "補足": "盤面は変更しない。盤面サイズが 4 未満でも角・X/C の判定は範囲内のみ行う"
}
*/
[[nodiscard]] FeatureVector extract_features(const Board& board, Player side);

/*
{
  "責務": { "baseline_weights": "人手で決めた、学習していない固定の負けオセロ重み表を返す（#319）" },
  "処理": [
    "石数差は負（少ない方が良い）、着手可能数差・角差は正とする",
    "X/C 差は負、段階が進むほど石数差の重みを大きくする"
  ],
  "戻り値": { "PhaseWeights": "固定の重み表" },
  "補足": "標準オセロ評価の符号反転ではなく、負けオセロの目的に合わせて独立に決めた値"
}
*/
[[nodiscard]] PhaseWeights baseline_weights() noexcept;

/*
{
  "責務": { "evaluate_linear": "特徴量と段階の重みから、指定した側視点の局面値を求める（高いほど有利）" },
  "処理": [
    "局面の段階を求め、その段階の重みと特徴量の内積を返す"
  ],
  "引数": {
    "weights": "段階ごとの重み表",
    "board": "評価する盤面",
    "side": "評価する側"
  },
  "戻り値": { "double": "局面値（高いほど side に有利）" },
  "補足": "evaluate_linear(w, b, opp(s)) == -evaluate_linear(w, b, s) が成り立つ"
}
*/
[[nodiscard]] double evaluate_linear(
    const PhaseWeights& weights,
    const Board& board,
    Player side);

/*
{
  "責務": { "feature_contributions": "重み表と特徴量から、各特徴量の寄与を説明用に返す（診断用）" },
  "引数": {
    "weights": "段階ごとの重み表",
    "board": "評価する盤面",
    "side": "評価する側"
  },
  "戻り値": { "array": "特徴量ごとの寄与（重み × 特徴量）。合計は evaluate_linear と一致する" }
}
*/
[[nodiscard]] std::array<double, kFeatureCount> feature_contributions(
    const PhaseWeights& weights,
    const Board& board,
    Player side);

}  // namespace kadoka::othello::misere
