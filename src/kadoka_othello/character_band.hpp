#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "CharacterRatings": "character 比較に使う参照 AI の強さ（rating）を保持する。単位は League の rating と同じ尺度" },
  "フィールド": {
    "random": "Random AI の rating（最も弱い基準）",
    "maru": "Obake Maru の rating（character の下限）",
    "kadoka": "Obake Kadoka の rating（character の上限に近い基準）",
    "evaluate": "Evaluate AI の rating（強い基準。target は必ずこれより下）"
  },
  "補足": ["参照値は League の測定結果から作る。測定が無い間は gate を実行できない"]
}
*/
struct CharacterRatings {
    double random{};
    double maru{};
    double kadoka{};
    double evaluate{};
};

/*
{
  "責務": { "CharacterBandOptions": "target-band gate の調整値（#299）" },
  "フィールド": {
    "random_radius": "Random の rating からの許容距離。この範囲内を Random 近傍とみなす",
    "board_size": "測定した盤面の大きさ。6・8・10 のいずれか（10x10 の character slice の入口）"
  }
}
*/
struct CharacterBandOptions {
    double random_radius{50.0};
    std::size_t board_size{8};
};

/*
{
  "責務": { "CharacterBandReport": "gate の判定結果を保持する（#296・#299）" },
  "フィールド": {
    "passed": "すべての条件を満たせば true",
    "distance_from_random": "target と Random の rating の差の絶対値。判定に失敗しても必ず記録する",
    "reasons": "失敗した条件の名前の一覧。合格なら空",
    "band_lower": "判定した帯の下端の rating（target band metadata。Maru の rating、または Random - 半径）",
    "band_upper": "判定した帯の上端の rating（target band metadata。Evaluate の rating、または Random + 半径）"
  },
  "補足": ["reasons の名前は設計書 doc/obake-maru.md の表と一致させる", "band_lower と band_upper は、判定が不合格でも必ず記録する"]
}
*/
struct CharacterBandReport {
    bool passed{false};
    double distance_from_random{};
    std::vector<std::string> reasons;
    double band_lower{};
    double band_upper{};
};

/*
{
  "責務": { "check_maru_kadoka_evaluate_band": "target が Maru より上で Evaluate より下にあるかを判定する（#296）" },
  "処理": [
    "target と Random の距離を記録する",
    "target が maru より大きいことを確かめる（不足は too_weak_for_band）",
    "target が evaluate より小さいことを確かめる（超過は over_strength で reject）",
    "Maru・Kadoka・Evaluate の順序が崩れていれば reference_order_broken を加える"
  ],
  "引数": {
    "target": "判定する character の rating",
    "ratings": "参照 AI の rating",
    "options": "盤面の大きさなどの調整値"
  },
  "戻り値": { "CharacterBandReport": "判定結果" },
  "エラー": "board_size が 6・8・10 以外の時は unsupported_board_size を reasons に入れて不合格にする（例外は投げない）",
  "副作用": "なし"
}
*/
[[nodiscard]] CharacterBandReport check_maru_kadoka_evaluate_band(
    double target,
    const CharacterRatings& ratings,
    const CharacterBandOptions& options = {});

/*
{
  "責務": { "check_random_neighborhood_below_kadoka": "target が Random 近傍かつ Kadoka 未満にあるかを判定する（#299）" },
  "処理": [
    "target と Random の距離を記録する",
    "target が kadoka 未満であることを確かめる（以上は over_strength で reject）",
    "target が random - random_radius 以上であることを確かめる（未満は too_weak で reject）",
    "target が random + random_radius 以下であることを確かめる（超過は outside_random_neighborhood で reject）"
  ],
  "引数": {
    "target": "判定する character の rating",
    "ratings": "参照 AI の rating",
    "options": "Random 近傍の半径と盤面の大きさ"
  },
  "戻り値": { "CharacterBandReport": "判定結果" },
  "エラー": "board_size が 6・8・10 以外の時は unsupported_board_size を reasons に入れて不合格にする（例外は投げない）",
  "副作用": "なし",
  "補足": ["10x10 の character slice は board_size を 10 にして同じ関数を呼ぶ（入口のみ。測定は保留）"]
}
*/
[[nodiscard]] CharacterBandReport check_random_neighborhood_below_kadoka(
    double target,
    const CharacterRatings& ratings,
    const CharacterBandOptions& options = {});

}  // namespace kadoka::othello
