#pragma once

// 非学習の手の並べ替え（move ordering）。探索の枝刈りを効かせ、読むノード数を減らすために使う。
// 学習済みの値・永続的な parameter は使わない。並べ替えの点数は局面評価の値とは別物で、値は変えない。

#include <array>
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
    "use_mobility": "着手後の相手の合法手数が少ない手を先に読むか",
    "use_history": "探索中に枝刈りを起こした手の履歴（history heuristic）の加点を使うか。既定は無効（optional）",
    "use_killer": "同じ深さで直近に枝刈りを起こした手（killer heuristic、深さごとに最大2個）を先に読むか。既定は無効（optional）",
    "use_prior": "合成の ML prior（固定関数 synthetic_prior_score）の点数を加点するか。学習済みの重みは使わない。既定は無効（接続の経路だけを確かめる）",
    "stale_tt_filter": "置換表の件の深さが現在の深さより浅すぎる時、その最善手を並べ替えに使わないか。既定は無効（optional）",
    "stale_tt_depth_gap": "stale_tt_filter が真の時の許容する深さの差。現在の深さが件の深さ + この値を超えたら、その件の最善手は使わない"
  },
  "補足": [
    "各要素は独立に切り替えられる。全部偽でも enabled が真なら、置換表の最善手を先頭にした生成順になる",
    "既定値は無効。無効時の探索は従来と同じ結果・同じノード数になる",
    "use_history と use_killer は探索中の状態（SearchHeuristics）を使う。状態を渡さない呼び出しでは効かない",
    "stale_tt_filter は並べ替えの手だけに効く。置換表の値による打ち切りは深さが一致する件だけで行うため、この設定は変えない"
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
    bool use_history{false};
    bool use_killer{false};
    bool use_prior{false};
    bool stale_tt_filter{false};
    std::uint32_t stale_tt_depth_gap{4};
};

/*
{
  "責務": { "SearchHeuristics": "1回の探索の中だけで持つ history heuristic と killer heuristic の状態を保持する（永続的な学習 parameter ではない）" },
  "フィールド": {
    "board_size": "履歴を作った時の盤の一辺。違う盤面サイズで使われたら作り直す",
    "history": "マスごとの履歴点（行 × 一辺 + 列で引く）。枝刈りを起こした手に、残り深さの2乗を足す。上限 kHistoryLimit を超えたら全体を半分にする（減衰）",
    "killers": "残り深さごとの killer の手（最大2個）。深さ kMaxKillerDepth 未満だけ使う"
  },
  "補足": [
    "探索（1回の探索・1つの worker）ごとに作り、他のスレッドと共有しない。値は整数だけで、同じ入力では同じ結果になる（決定的）",
    "既定では空。最初の更新で必要な大きさに作る"
  ]
}
*/
struct SearchHeuristics {
    std::size_t board_size{0};
    std::vector<long long> history;
    std::vector<std::array<std::optional<Position>, 2>> killers;
};

// killer を覚える残り深さの上限（これ以上の深さでは killer を使わない）
inline constexpr std::size_t kMaxKillerDepth = 64;
// 履歴点の上限。超えたら全マスの履歴点を半分にして減衰させる
inline constexpr long long kHistoryLimit = 4096;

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
    "heuristics が渡され use_history が真なら、その手の履歴点の 1/8 を加点する。use_killer が真で、同じ深さの killer の手なら加点する",
    "use_prior が真なら、合成 prior の点数（synthetic_prior_score）を加点する",
    "先頭の手を除き、点数の高い順・同点は生成順で並べる"
  ],
  "引数": {
    "board": "盤面（着手前）",
    "side_to_move": "手番側",
    "legal": "手番側の合法手（生成順）",
    "config": "並べ替えの設定",
    "tt_move": "置換表の最善手。無い・合法手に無い時は空",
    "pv_move": "前の反復の主要変化の先頭の手。無い・合法手に無い時は空",
    "stats": "点数計算の回数を書く先。null なら数えない",
    "heuristics": "探索中の history・killer の状態。null なら両方とも使わない（既定）",
    "depth": "この節の残り深さ。killer の手を引く鍵に使う"
  },
  "戻り値": { "vector<Position>": "legal と同じ手を含む並び（要素数と内容は legal と一致する）" },
  "副作用": { "stats": "scored_moves と ordered_nodes を増やす" },
  "補足": [
    "並べ替えは探索の結果（値・最善手）を変えない。枝刈りの量だけを変える",
    "点数は盤面と手番、および探索中の履歴（history・killer）だけから求め、学習値は使わない"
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
    OrderingStats* stats,
    const SearchHeuristics* heuristics = nullptr,
    std::size_t depth = 0);

/*
{
  "責務": { "synthetic_prior_score": "合成の ML prior の点数を、盤面と手だけから固定の関数で求める（学習済みの重みは使わない）" },
  "処理": [
    "辺（角以外）の手は加点、角の隣の X 打ち（斜め隣）の手は減点する",
    "それ以外の手は 0 点。盤の一辺だけに依存し、乱数や状態を使わない"
  ],
  "引数": {
    "board": "盤面（着手前。一辺の大きさだけを使う）",
    "move": "点数を付ける手"
  },
  "戻り値": { "long long": "合成 prior の点数。大きいほど先に読む" },
  "副作用": "なし",
  "補足": ["接続の経路（use_prior の加点）を確かめるための合成値。学習済みの prior の代わりではない"]
}
*/
[[nodiscard]] long long synthetic_prior_score(const Board& board, Position move);

/*
{
  "責務": { "is_tt_move_trusted": "置換表の件の最善手を並べ替えに使ってよいか判定する（stale_tt_filter の判定）" },
  "処理": [
    "stale_tt_filter が偽なら常に真",
    "真の時、現在の深さが件の深さ + stale_tt_depth_gap 以下なら真、超えるなら偽"
  ],
  "引数": {
    "config": "並べ替えの設定",
    "entry_depth": "置換表の件の残り深さ",
    "search_depth": "今回の探索の残り深さ"
  },
  "戻り値": { "bool": "並べ替えに使ってよければ真" },
  "副作用": "なし",
  "補足": ["打ち切りの判定には使わない。並べ替えの先頭の手だけを決める"]
}
*/
[[nodiscard]] bool is_tt_move_trusted(
    const MoveOrderingConfig& config,
    std::uint32_t entry_depth,
    std::uint32_t search_depth);

/*
{
  "責務": { "record_cutoff_heuristics": "枝刈りを起こした手を、history（残り深さの2乗の加点）と、その深さの killer（直近2個）へ記録する" },
  "処理": [
    "盤の一辺が違えば、状態を作り直す",
    "その手の履歴点に depth の2乗を足す。上限 kHistoryLimit を超えたら、全マスの履歴点を半分にする",
    "depth が kMaxKillerDepth 未満なら、その深さの killer を更新する（先頭と同じ手なら何もしない。違えば先頭を2番目へ送り、この手を先頭にする）"
  ],
  "引数": {
    "heuristics": "書く先。null なら何もしない",
    "board": "盤面（盤の一辺を使う）",
    "move": "枝刈りを起こした手",
    "depth": "その節の残り深さ"
  },
  "戻り値": { "void": "なし" },
  "副作用": { "heuristics": "履歴点と killer が変わる" },
  "補足": ["整数だけで更新するため、同じ入力の探索は同じ結果になる（決定的）"]
}
*/
void record_cutoff_heuristics(SearchHeuristics* heuristics, const Board& board, Position move, std::size_t depth);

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
