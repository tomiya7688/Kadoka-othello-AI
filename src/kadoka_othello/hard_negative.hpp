#pragma once

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kHardNegativeCriterion = "opponent_corner_reply:v1";

// 危険そうな手と判定する下限。手を指した後に相手が新たに取れる角の数がこれ以上なら危険とする
inline constexpr std::size_t kHardNegativeMinNewCorners = 1;

/*
{
  "責務": {
    "gives_opponent_new_corner": "手を指すと相手が新たに角を取れるようになるかを判定する"
  },
  "引数": {
    "board": "手を指す前の盤面。変更しない",
    "player": "手を指す側",
    "move": "判定する手"
  },
  "戻り値": {
    "bool": "相手が新たに取れる角の数が kHardNegativeMinNewCorners 以上なら true"
  },
  "処理": [
    "相手が指す前に既に取れる角の集合を求める",
    "手を指した後の盤面で、相手が取れる角の集合を求める",
    "後の集合から前の集合を引いた数（新たに取れる角）を数える"
  ],
  "副作用": "なし",
  "補足": [
    "手が合法でなければ false を返す（危険な手として扱わない）",
    "角は盤の四隅。盤のサイズ（6・8・10）に合わせて求める",
    "盤面と手だけで決まり、学習器の評価には依らない。1手先の相手の角取りだけを見る"
  ]
}
*/
[[nodiscard]] bool gives_opponent_new_corner(const Board& board, Player player, Position move);

/*
{
  "責務": {
    "dangerous_looking_moves": "合法手のうち危険そうな手を位置の昇順で返す"
  },
  "引数": {
    "board": "手を指す前の盤面。変更しない",
    "player": "手を指す側",
    "legal": "判定の対象。合法手の一覧"
  },
  "戻り値": {
    "vector<Position>": "危険そうな手。位置の昇順、重複なし"
  },
  "エラー": "legal に重複がある場合は std::invalid_argument",
  "副作用": "なし",
  "補足": [
    "legal に含まれない手は判定しない",
    "判定基準は kHardNegativeCriterion の名前で coverage の決定と設計書に残す"
  ]
}
*/
[[nodiscard]] std::vector<Position> dangerous_looking_moves(const Board& board, Player player,
                                                            const std::vector<Position>& legal);

} // namespace kadoka::othello
