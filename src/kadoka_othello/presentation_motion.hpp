#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/presentation.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::presentation {

/*
{
  "責務": { "MotionKey": "演出の1つのキーフレーム。盤面の正規化座標と、1手の中の時刻を持つ（#132）" },
  "フィールド": {
    "x": "盤面の横方向（0 が左端、1 が右端）。盤の外は負・1 超も可",
    "y": "盤面の縦方向（0 が上端、1 が下端）",
    "time": "1 手の演出の中の時刻（0 から 1）"
  },
  "補足": ["盤の大きさに依らず正規化する。描画側が画面の大きさへ写す"]
}
*/
struct MotionKey {
    double x{};
    double y{};
    double time{};
};

/*
{
  "責務": { "MotionProfile": "キャラクターの基本モーションの時刻と高さ。キャラクターごとに差し替えられる（#132）" },
  "フィールド": {
    "enter_end": "移動を終えて、対象マスの上で構えるまでの時刻",
    "placement": "石を置く時刻（ApplyingBoard の同期点と同じ段階に対応する）",
    "leave_start": "退場を始める時刻。placement より後",
    "hover_height": "対象マスの上で構える高さ（盤面の一辺を 1 とする）"
  },
  "補足": ["0 < enter_end < placement < leave_start < 1 を満たす必要がある"]
}
*/
struct MotionProfile {
    double enter_end{0.4};
    double placement{0.6};
    double leave_start{0.75};
    double hover_height{0.08};
};

/*
{
  "責務": { "PlacementMotion": "1 手の着手モーション。キーフレーム列と石を置くキーフレームの位置を持つ（#132）" },
  "フィールド": {
    "keys": "時刻の昇順のキーフレーム。先頭は待機位置（t=0）、末尾は待機位置へ戻った位置（t=1）",
    "placement_index": "石を置くキーフレームの添字（対象マスの中心と一致する）",
    "character": "演出するキャラクターの名前"
  }
}
*/
struct PlacementMotion {
    std::vector<MotionKey> keys;
    std::size_t placement_index{};
    CharacterId character;
};

/*
{
  "責務": { "waiting_position": "キャラクターの待機位置（盤の外）を返す。黒は左、白は右（#132）" },
  "処理": [
    "黒（かどか）は盤の左外、白（まる）は盤の右外に待機する",
    "縦は盤の中央に置く"
  ],
  "引数": { "side": "着手する側" },
  "戻り値": { "MotionKey": "待機位置（time は 0）" }
}
*/
[[nodiscard]] MotionKey waiting_position(Player side) noexcept;

/*
{
  "責務": { "cell_center": "盤面の対象マスの中心を正規化座標で返す（盤の大きさに依らない）（#132）" },
  "処理": ["(col + 0.5) / size、(row + 0.5) / size を返す"],
  "引数": {
    "target": "対象マス（row・col）",
    "board_size": "盤面の一辺（1 以上。対象マスは盤の内側）"
  },
  "戻り値": { "MotionKey": "中心の座標（time は 0）" },
  "エラー": "board_size が 0、または対象マスが盤の外の時は std::invalid_argument"
}
*/
[[nodiscard]] MotionKey cell_center(Position target, std::size_t board_size);

/*
{
  "責務": { "build_placement_motion": "基本モーションから、待機 → 対象マスの上 → 石を置く → 退場 → 待機の列を作る（#132）" },
  "処理": [
    "t=0 は待機位置、enter_end で対象マスの上（高さ hover_height）",
    "placement で対象マスの中心に降りる（石を置く同期点）",
    "leave_start で対象マスの上へ戻り、t=1 で待機位置へ戻る"
  ],
  "引数": {
    "side": "着手する側（黒・白）",
    "character": "演出するキャラクターの名前",
    "target": "着手する対象マス",
    "board_size": "盤面の一辺",
    "profile": "基本モーションの時刻と高さ"
  },
  "戻り値": { "PlacementMotion": "キーフレーム列と石を置く位置" },
  "エラー": "profile の時刻が上の順序を満たさない、または盤の外の対象マス・盤の大きさ 0 の時は std::invalid_argument"
}
*/
[[nodiscard]] PlacementMotion build_placement_motion(
    Player side,
    const CharacterId& character,
    Position target,
    std::size_t board_size,
    const MotionProfile& profile);

}  // namespace kadoka::othello::presentation
