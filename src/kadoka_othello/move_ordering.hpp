#pragma once

// 非学習の手の並べ替え（move ordering）。探索の枝刈りを効かせ、読むノード数を減らすために使う。
// 学習済みの値・永続的な parameter は使わない。並べ替えの点数は局面評価の値とは別物で、値は変えない。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::move_ordering {

/*
{
  "責務": { "MoveOrderingConfig": "手の並べ替えを有効にするか、どの要素を使うかを保持する（config switch）" },
  "フィールド": {
    "enabled": "真の時だけ order_moves で並べ替える。偽なら従来の並び（置換表の最善手を先頭・残りは生成順）のまま",
    "use_tt_move": "置換表の最善手（合法手にあるもの）を最初に読むか",
    "use_pv_move": "前の反復の主要変化（PV）の手（合法手にあるもの）を、置換表の最善手が無い時に最初に読むか",
    "use_corner": "角へ打つ手を先に読むか",
    "use_forced_pass": "着手後に相手をパスさせる手（相手の合法手が0）を先に読むか",
    "use_mobility": "着手後の相手の合法手数が少ない手を先に読むか"
  },
  "補足": [
    "各要素は独立に切り替えられる。全部偽でも enabled が真なら、置換表の最善手を先頭にした生成順になる",
    "既定値は無効。無効時の探索は従来と同じ結果・同じノード数になる"
  ]
}
*/
struct MoveOrderingConfig {
    bool enabled{false};
    bool use_tt_move{true};
    bool use_pv_move{true};
    bool use_corner{true};
    bool use_forced_pass{true};
    bool use_mobility{true};
};

/*
{
  "責務": { "OrderingStats": "並べ替えの計算量と、枝刈りの発生（cutoff）の記録を保持する（metrics）" },
  "フィールド": {
    "scored_moves": "並べ替えの点数を計算した手の数（並べ替えの計算 cost の目安）",
    "ordered_nodes": "並べ替えを行ったノード数",
    "cutoff_nodes": "枝刈り（alpha >= beta）が起きたノード数。並べ替えの有無に関わらず、統計を渡せば数える",
    "first_move_cutoffs": "最初に読んだ手で枝刈りが起きたノード数",
    "cutoff_index_sum": "枝刈りが起きた手の読んだ順の番号（0 始まり）の合計。平均は cutoff_index_sum / cutoff_nodes"
  },
  "補足": ["数える対象は探索の結果に影響しない（値・最善手は変わらない）"]
}
*/
struct OrderingStats {
    std::uint64_t scored_moves{0};
    std::uint64_t ordered_nodes{0};
    std::uint64_t cutoff_nodes{0};
    std::uint64_t first_move_cutoffs{0};
    std::uint64_t cutoff_index_sum{0};
};

/*
{
  "責務": { "order_moves": "合法手を、非学習の点数で読む順に並べ替える。同点は生成順で決める（決定的）" },
  "処理": [
    "置換表の最善手が合法手にあり use_tt_move が真なら、それを先頭に置く。無ければ PV の手が合法手にあり use_pv_move が真なら、それを先頭に置く（合法手にない手は無視する）",
    "残りの手に点数を付ける。角は加点、相手をパスさせる手は加点、着手後の相手の合法手が少ないほど加点する（config で切り替え）",
    "先頭の手を除き、点数の高い順・同点は生成順で並べる"
  ],
  "引数": {
    "board": "盤面（着手前）",
    "side_to_move": "手番側",
    "legal": "手番側の合法手（生成順）",
    "config": "並べ替えの設定",
    "tt_move": "置換表の最善手。無い・合法手に無い時は空",
    "pv_move": "前の反復の主要変化の先頭の手。無い・合法手に無い時は空",
    "stats": "点数計算の回数を書く先。null なら数えない"
  },
  "戻り値": { "vector<Position>": "legal と同じ手を含む並び（要素数と内容は legal と一致する）" },
  "副作用": { "stats": "scored_moves と ordered_nodes を増やす" },
  "補足": [
    "並べ替えは探索の結果（値・最善手）を変えない。枝刈りの量だけを変える",
    "点数は盤面と手番だけから求め、学習値は使わない"
  ]
}
*/
[[nodiscard]] std::vector<Position> order_moves(
    const Board& board,
    Player side_to_move,
    const std::vector<Position>& legal,
    const MoveOrderingConfig& config,
    const std::optional<Position>& tt_move,
    const std::optional<Position>& pv_move,
    OrderingStats* stats);

/*
{
  "責務": { "record_cutoff": "枝刈りが起きた時の、読んだ手の番号を統計に書く" },
  "処理": [
    "cutoff_nodes を1増やす",
    "番号が0なら first_move_cutoffs を1増やす",
    "cutoff_index_sum に番号を足す"
  ],
  "引数": {
    "stats": "書く先。null なら何もしない",
    "move_index": "枝刈りが起きた手の読んだ順の番号（0 始まり）"
  },
  "戻り値": { "void": "なし" },
  "副作用": { "stats": "統計が増える" }
}
*/
void record_cutoff(OrderingStats* stats, std::size_t move_index);

}  // namespace kadoka::othello::move_ordering
