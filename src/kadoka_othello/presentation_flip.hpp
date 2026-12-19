#pragma once

#include <cstddef>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::presentation {

/*
{
  "責務": { "FlipKey": "1 枚の石が裏返る時刻と位置（#133）" },
  "フィールド": {
    "square": "裏返る石の位置",
    "time": "1 手の演出の中で裏返り始める時刻（石を置く時刻より後）"
  }
}
*/
struct FlipKey {
    Position square{};
    double time{};
};

/*
{
  "責務": { "FlipSchedule": "1 手の反転の時刻表。石を置く時刻と、裏返る石の列を持つ（#133）" },
  "フィールド": {
    "placed": "石を置いた位置",
    "placement_time": "石を置く同期点の時刻。Board への反映はこの時点の段階で行う",
    "flips": "裏返る石の列。時刻の昇順、同じ時刻は行・列の昇順"
  },
  "補足": ["同じ方向の石は近い順に裏返り、方向どうしは並行して裏返る"]
}
*/
struct FlipSchedule {
    Position placed{};
    double placement_time{};
    std::vector<FlipKey> flips;
};

/*
{
  "責務": { "changed_squares": "反映の前後の盤面を比べ、石を置いた位置以外で色が変わった位置を返す（#133）" },
  "処理": [
    "before と after の各マスを比べ、色が変わったマスを集める",
    "石を置いた位置は含めない（置く石は裏返りではない）"
  ],
  "引数": {
    "before": "反映の前の盤面",
    "after": "反映の後の盤面",
    "placed": "石を置いた位置"
  },
  "戻り値": { "vector<Position>": "裏返った位置（行・列の昇順）" },
  "エラー": "盤の大きさが違う時、または placed が盤の外の時は std::invalid_argument"
}
*/
[[nodiscard]] std::vector<Position> changed_squares(const Board& before, const Board& after, Position placed);

/*
{
  "責務": { "build_flip_schedule": "反映の前後の盤面から、石を置く時刻の後に裏返る時刻表を作る（#133）" },
  "処理": [
    "裏返る各石について、石を置いた位置からの方向と距離を求める",
    "時刻は placement_time + step × 距離。方向ごとに近い石から順に裏返る",
    "方向どうしは同じ時刻から並行して進む（多方向の反転）"
  ],
  "引数": {
    "before": "反映の前の盤面",
    "after": "反映の後の盤面",
    "placed": "石を置いた位置",
    "placement_time": "石を置く同期点の時刻（0 から 1）",
    "step": "1 枚ごとの時間の間隔（正の値）"
  },
  "戻り値": { "FlipSchedule": "時刻表" },
  "エラー": "裏返る石が石を置いた位置から直線上にない時、step が正でない時、時刻が範囲外の時は std::invalid_argument"
}
*/
[[nodiscard]] FlipSchedule build_flip_schedule(
    const Board& before,
    const Board& after,
    Position placed,
    double placement_time,
    double step);

}  // namespace kadoka::othello::presentation
