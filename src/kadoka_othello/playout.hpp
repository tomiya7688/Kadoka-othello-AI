#pragma once

#include <cstddef>
#include <cstdint>
#include <random>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::playout {

/*
{
  "責務": { "PlayoutStats": "1つの候補手（または1つの視点）について、playout の成績を集計して保持する（#139）" },
  "フィールド": {
    "playouts": "実行した playout の数",
    "wins": "視点側が勝った playout の数",
    "losses": "視点側が負けた playout の数",
    "draws": "引き分けの playout の数",
    "disc_diff_sum": "視点側から見た終局石差（黒白差の符号付き）の総和"
  },
  "補足": [
    "wins + losses + draws は playouts と常に一致する",
    "石差は勝率の主評価には混ぜず、同点時の tie-break にだけ使う"
  ]
}
*/
struct PlayoutStats {
    std::uint64_t playouts{0};
    std::uint64_t wins{0};
    std::uint64_t losses{0};
    std::uint64_t draws{0};
    std::int64_t disc_diff_sum{0};

    // 勝率を返す。引き分けは 0.5 勝として数える。playout が無い時は 0
    [[nodiscard]] double win_rate() const noexcept;
    // 平均終局石差を返す。playout が無い時は 0
    [[nodiscard]] double mean_disc_diff() const noexcept;
};

/*
{
  "責務": { "record_playout": "1回の playout の終局結果を、視点側の成績へ加算する（#139）" },
  "処理": [
    "勝敗は decide_winner で決め、視点側（root）の勝ち・負け・引き分けを数える",
    "石差は視点側から見た符号で disc_diff_sum へ加える",
    "playouts を1増やす"
  ],
  "引数": {
    "stats": "加算先の成績",
    "result": "playout の終局結果（石数と勝者）",
    "root": "成績の視点となる手番",
    "variant": "勝敗規則の種類（ミゼールでは勝者の判定が反転する）"
  },
  "副作用": "stats を更新する",
  "補足": ["勝者の判定は GameResult.winner を使わず、石数と規則から再判定する（規則の不一致を防ぐため）"]
}
*/
void record_playout(
    PlayoutStats& stats,
    const GameResult& result,
    Player root,
    GameVariant variant) noexcept;

/*
{
  "責務": { "run_random_playout": "盤面を複製し、両者が合法手を持たなくなるまで一様ランダムに手を打って終局させる（#139）" },
  "処理": [
    "現在の手番に合法手があれば、その中から一様ランダムに1手選んで打つ",
    "合法手が無ければパスし、相手番へ移る",
    "両者が続けてパスした時、または盤が埋まった時に終局とする",
    "終局時の石数と decide_winner による勝者を返す"
  ],
  "引数": {
    "board": "playout の出発局面（呼び出し側の盤面は変更しない）",
    "to_move": "出発局面の手番",
    "variant": "勝敗規則の種類",
    "rng": "乱数源。同じ状態から同じ seed なら同じ終局になる"
  },
  "戻り値": { "GameResult": "終局時の黒白の石数と勝者" },
  "副作用": "rng の内部状態を進める。盤面の複製を1つ作る",
  "エラー": { "なし": "不正な盤面はコアの規則関数が例外を投げる" },
  "補足": ["合法手の生成と着手は rules の共通実装を使い、評価関数や定石は使わない"]
}
*/
GameResult run_random_playout(
    const Board& board,
    Player to_move,
    GameVariant variant,
    std::mt19937_64& rng);

}  // namespace kadoka::othello::playout
