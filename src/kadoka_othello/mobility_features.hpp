#pragma once

#include <cstddef>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::mobility {

/*
{
  "責務": { "PositionMobility": "盤面と手番から、合法手数と潜在 mobility（相手の石に接する空きマス）を純粋関数で求めた結果を保持する。学習済みの値は使わない" },
  "フィールド": {
    "board_area": "盤面のマス数（一辺の二乗）。正規化の分母に使う",
    "own_mobility": "手番側の合法手数（raw）",
    "opp_mobility": "相手の合法手数（raw）",
    "mobility_diff": "own_mobility - opp_mobility（raw。手番側から見て大きいほど良い）",
    "own_mobility_normalized": "own_mobility / board_area",
    "opp_mobility_normalized": "opp_mobility / board_area",
    "mobility_diff_normalized": "mobility_diff / board_area",
    "own_potential": "手番側の潜在 mobility（相手の石に 8 近傍で接する空きマスの unique 数）",
    "opp_potential": "相手の潜在 mobility（手番側の石に 8 近傍で接する空きマスの unique 数）",
    "potential_diff": "own_potential - opp_potential（raw）",
    "potential_diff_normalized": "potential_diff / board_area",
    "own_pass_risk": "手番側に合法手が無く、パスになる時 true",
    "opp_pass_risk": "相手に合法手が無い時 true（現在の局面で相手がパスになる）"
  },
  "補足": [
    "正規化は盤面のマス数で割る。6x6・8x8・10x10 で同じ尺度になる",
    "合法手一覧は呼び出し側から受け取らず、盤面と手番から派生する"
  ]
}
*/
struct PositionMobility {
    std::size_t board_area{};
    std::size_t own_mobility{};
    std::size_t opp_mobility{};
    long long mobility_diff{};
    double own_mobility_normalized{};
    double opp_mobility_normalized{};
    double mobility_diff_normalized{};
    std::size_t own_potential{};
    std::size_t opp_potential{};
    long long potential_diff{};
    double potential_diff_normalized{};
    bool own_pass_risk{};
    bool opp_pass_risk{};
};

/*
{
  "責務": { "MoveMobility": "候補手を 1 手打った後の局面について、相手に与える選択肢の評価を保持する。pass 強制と強制手の圧力を別の観測項目にする" },
  "フィールド": {
    "move": "評価した候補手（手番側の着手）",
    "flipped_count": "候補手で返した石の数（参考値。この評価の寄与には使わない）",
    "opp_mobility_after": "着手後の相手の合法手数（raw。小さいほど相手の選択肢が少ない）",
    "opp_mobility_after_normalized": "opp_mobility_after / board_area",
    "own_mobility_after": "着手後の盤面で手番側の合法手数（相手が pass した時に手番側が続けて打てるかの確認用）",
    "opp_potential_after": "着手後の相手の潜在 mobility（手番側の石に接する空きマスの数）",
    "own_potential_after": "着手後の手番側の潜在 mobility（相手の石に接する空きマスの数）",
    "potential_diff_after": "own_potential_after - opp_potential_after（raw）",
    "potential_diff_after_normalized": "potential_diff_after / board_area",
    "forced_move_pressure": "着手後に相手の合法手がちょうど 1 手の時 true（強制手の圧力）",
    "pass_forcing": "着手後に相手の合法手が 0 で、かつ手番側が続けて打てる時 true（相手を pass させて手番を取り戻す）",
    "opp_pass_after": "着手後に相手の合法手が 0 の時 true（pass_forcing より広い。手番側も打てない場合を含む）"
  },
  "補足": [
    "pass_forcing は他の mobility 項目と別 component として観測できるようにする",
    "潜在 mobility の定義は PositionMobility と同じ"
  ]
}
*/
struct MoveMobility {
    Position move{};
    std::size_t flipped_count{};
    std::size_t opp_mobility_after{};
    double opp_mobility_after_normalized{};
    std::size_t own_mobility_after{};
    std::size_t opp_potential_after{};
    std::size_t own_potential_after{};
    long long potential_diff_after{};
    double potential_diff_after_normalized{};
    bool forced_move_pressure{};
    bool pass_forcing{};
    bool opp_pass_after{};
};

/*
{
  "責務": { "position_mobility": "盤面と手番側から、現在の局面の mobility と潜在 mobility を求める" },
  "処理": "手番側と相手の合法手を rules から派生して数え、相手の石に 8 近傍で接する空きマス（手番側の潜在）と、手番側の石に接する空きマス（相手の潜在）を unique に数える。全ての raw 値を盤面のマス数で割った正規化値も求める",
  "引数": {
    "board": "評価する盤面（一辺は 4 以上の偶数。Board の制約に従う）",
    "side_to_move": "手番側の色"
  },
  "戻り値": "PositionMobility。値は盤面と手番だけで決まり、同じ入力には同じ結果を返す",
  "副作用": "なし（board は変更しない）",
  "エラー": "Board の制約を満たさない盤面は Board 側で例外になる。この関数は追加の例外を投げない"
}
*/
[[nodiscard]] PositionMobility position_mobility(const Board& board, Player side_to_move);

/*
{
  "責務": { "move_mobility": "候補手を打った後の局面で、相手の選択肢と pass 強制・強制手の圧力を求める" },
  "処理": "候補手を盤面の copy に適用し、相手の合法手数・潜在 mobility・pass 強制・強制手の圧力を数える。手番側の着手で返した石数も参考値として記録する",
  "引数": {
    "board": "着手前の盤面",
    "side_to_move": "候補手を打つ側の色",
    "move": "評価する候補手。board 上で side_to_move にとって合法である必要がある"
  },
  "戻り値": "MoveMobility",
  "副作用": "なし（board は変更しない。内部では copy を使う）",
  "エラー": "候補手が合法でない時は std::invalid_argument を投げる（fail closed）。NaN や Inf は生成しない"
}
*/
[[nodiscard]] MoveMobility move_mobility(const Board& board, Player side_to_move, Position move);

}  // namespace kadoka::othello::mobility
