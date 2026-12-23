#pragma once

#include <cstdint>
#include <memory>

#include "kadoka_othello/evaluator_core.hpp"

// 既存の手書き評価部品を evaluator_core の IEvalFeature として公開する adapter 群（Issue #175〜#179）。
// 値は side（評価する手番側）から見た値で、normalized は必ず [-1, 1] に収める。
// 学習済みの値・棋譜由来の表は使わない。盤面と手番だけから決定的に求める。
namespace kadoka::othello::evalcore::features {

/*
{
  "責務": { "MobilityComponent": "mobility 系 feature の成分を選ぶ（1 つの adapter が 1 成分を返す）" },
  "フィールド": {
    "Mobility": "合法手数の差（手番側 - 相手）。raw は手数の差、normalized は盤面マス数で割った値",
    "PotentialMobility": "潜在 mobility の差（手番側 - 相手）。相手の石に接する空きマスの数の差",
    "PassPressure": "パス圧。相手が打てず手番側が打てる時 +1、逆なら -1、同じなら 0"
  },
  "補足": ["PassPressure は他の成分と別の component として観測できるようにする（#175 の pass forcing の観測用）"]
}
*/
enum class MobilityComponent : std::uint8_t {
    Mobility,
    PotentialMobility,
    PassPressure,
};

/*
{
  "責務": { "make_mobility_feature": "mobility 系の既存計算（mobility_features）を共通 I/F の feature にする" },
  "処理": [
    "mobility::position_mobility で手番側・相手の合法手数と潜在 mobility を求める",
    "成分に応じて raw と normalized を選ぶ。normalized は [-1, 1] に丸める（既存の値は変えない）"
  ],
  "引数": { "component": "返す成分" },
  "戻り値": { "shared_ptr<IEvalFeature>": "id が mobility・potential_mobility・pass_pressure のいずれか、版が 1 の feature" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "component が不明な時（evaluate 時に投げる）" }
}
*/
[[nodiscard]] std::shared_ptr<IEvalFeature> make_mobility_feature(MobilityComponent component);

/*
{
  "責務": { "FrontierComponent": "frontier 系 feature の成分を選ぶ（#176）" },
  "フィールド": {
    "Frontier": "前線石の差（相手の前線石数 - 手番側の前線石数）。大きいほど手番側に有利。normalized は盤面マス数で割る",
    "FrontierRatio": "前線石の割合の差（相手の割合 - 手番側の割合）。割合は前線石数 / 石数（石が無ければ 0）。[-1, 1]",
    "Exposure": "手番側の露出（前線石数の負値）。手番側が相手に触らせる石の多さ。raw は -前線石数、normalized は -前線石数 / マス数"
  },
  "補足": ["前線石は、8 近傍に空きマスがある石。flip-cost（返した石の数）は候補手ごとの値なので、evaluate_candidates の内訳の差で得る"]
}
*/
enum class FrontierComponent : std::uint8_t {
    Frontier,
    FrontierRatio,
    Exposure,
};

/*
{
  "責務": { "make_frontier_feature": "前線石（frontier）の数え方を共通 I/F の feature にする" },
  "処理": [
    "盤面の石のうち、8 近傍に空きマスがある石を前線石として手番側と相手ごとに数える",
    "成分に応じて raw と normalized を求める。normalized は [-1, 1] に丸める"
  ],
  "引数": { "component": "返す成分" },
  "戻り値": { "shared_ptr<IEvalFeature>": "id が frontier・frontier_ratio・exposure のいずれか、版が 1 の feature" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が無い時、または component が不明な時（evaluate 時に投げる）" }
}
*/
[[nodiscard]] std::shared_ptr<IEvalFeature> make_frontier_feature(FrontierComponent component);

/*
{
  "責務": { "CornerEdgeComponent": "隅・X/C・辺の feature の成分を選ぶ（#177）" },
  "フィールド": {
    "Corner": "隅の石の差（手番側 - 相手）。raw は石数の差、normalized は隅の数 4 で割る",
    "CornerAccess": "手番側が今打てる隅の数 - 相手が今打てる隅の数。normalized は 4 で割る",
    "XcRisk": "危険な X/C の差（相手の危険な X/C - 手番側の危険な X/C）。X/C は隅に隣接する X と C のマス。対応する隅が空きの時だけ危険とみなす（隅が埋まれば安全）。normalized は 12 で割る",
    "Edge": "辺（隅を除く）の石の差（手番側 - 相手）。normalized は辺のマス数で割る"
  },
  "補足": ["X/C の文脈は盤面だけから決まる（隅が空きか、どの色か）。辺の型（人間が定義した少数カテゴリ）は evaluate_candidates の内訳で扱う"]
}
*/
enum class CornerEdgeComponent : std::uint8_t {
    Corner,
    CornerAccess,
    XcRisk,
    Edge,
};

/*
{
  "責務": { "make_corner_edge_feature": "隅・X/C・辺の盤面文脈を共通 I/F の feature にする" },
  "処理": [
    "隅 4 つの石・打てる隅・危険な X/C・辺の石を、手番側と相手ごとに数える",
    "成分に応じて raw と normalized を求め、normalized は [-1, 1] に丸める"
  ],
  "引数": { "component": "返す成分" },
  "戻り値": { "shared_ptr<IEvalFeature>": "id が corner・corner_access・xc_risk・edge のいずれか、版が 1 の feature" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が無い時、または component が不明な時（evaluate 時に投げる）" }
}
*/
[[nodiscard]] std::shared_ptr<IEvalFeature> make_corner_edge_feature(CornerEdgeComponent component);

/*
{
  "責務": { "TempoDiscComponent": "終盤の parity・空きマス数・石差の feature の成分を選ぶ（#179）" },
  "フィールド": {
    "RegionParity": "空き領域（4 近傍で連結した空きマスの集まり）の奇数の数 - 偶数の数。奇数領域は手番側に有利な parity。normalized は領域数で割る",
    "EmptyParity": "空きマス数の偶奇。奇数なら +1、偶数なら -1（空きが無ければ 0）。後半ほど効くよう、normalized は終盤の重み（1 - 空き / マス数）を掛ける",
    "LateDisc": "石数の差（手番側 - 相手）を盤面マス数で割った値に、終盤の重み（1 - 空き / マス数）を掛けた値"
  },
  "補足": [
    "RegionParity と EmptyParity は、手番側が次に打つ前提の値（side は手番側）。視点を入れ替えても盤面の色には依らないので、色反転の対応は「反転した盤面の白視点 = 元の盤面の黒視点」で確かめる",
    "空き領域は盤面サイズに依らず数える（empty_region は 8x8 専用のため使わない）"
  ]
}
*/
enum class TempoDiscComponent : std::uint8_t {
    RegionParity,
    EmptyParity,
    LateDisc,
};

/*
{
  "責務": { "make_tempo_disc_feature": "空き領域の parity・空きマス数の偶奇・終盤の石差を共通 I/F の feature にする" },
  "処理": [
    "4 近傍で連結した空きマスの領域を数え、奇数・偶数の領域数を求める",
    "空きマス数の偶奇を求める",
    "石数の差と終盤の重み（1 - 空き / マス数）を求める",
    "成分に応じて raw と normalized を選び、normalized は [-1, 1] に丸める"
  ],
  "引数": { "component": "返す成分" },
  "戻り値": { "shared_ptr<IEvalFeature>": "id が region_parity・empty_parity・late_disc のいずれか、版が 1 の feature" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が無い時、または component が不明な時（evaluate 時に投げる）" }
}
*/
[[nodiscard]] std::shared_ptr<IEvalFeature> make_tempo_disc_feature(TempoDiscComponent component);

}  // namespace kadoka::othello::evalcore::features
