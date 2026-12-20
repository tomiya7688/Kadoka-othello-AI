#pragma once

// 盤面・手番・パス状態の Zobrist hash。盤面の一辺ごとに鍵を分け、6・8・10 の盤面を混同しないようにする。
// hash は決定的（同じ入力なら同じ値）で、プロセスをまたいでも変わらない。

#include <cstddef>
#include <cstdint>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::zobrist {

/*
{
  "責務": { "zobrist_hash": "盤面・手番・直前のパスの有無から、置換表で使う 64 bit の hash を作る" },
  "処理": [
    "黒石・白石のマスごとの鍵を、盤面の一辺を含めて xor する",
    "手番の鍵と、盤面の一辺の鍵を xor する",
    "直前の手がパスだった時は、パスの鍵を xor する（パス直後の局面は終局判定が変わるため別の鍵にする）"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "uint64_t": "局面の hash。空きマスは寄与しない" },
  "副作用": "なし",
  "補足": [
    "呼び出しごとに盤面を全マス走査する。増分更新はしない（単純さを優先する）",
    "同じ盤面でも盤面の一辺が違えば hash は違う"
  ]
}
*/
[[nodiscard]] std::uint64_t zobrist_hash(const Board& board, Player side_to_move, bool previous_pass);

}  // namespace kadoka::othello::zobrist
