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

}  // namespace kadoka::othello::evalcore::features
