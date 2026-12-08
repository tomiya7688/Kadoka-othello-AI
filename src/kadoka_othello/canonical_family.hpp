#pragma once

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "CanonicalFamily": "D4 の正準形で同一視した局面の family と、元の局面からの変換を保持する（#3 の D4
canonical family）" }, "フィールド": { "canonical": "正準形の局面（手数・履歴を含まない）", "transform_from_raw":
"元の局面から正準形へ移すのに使った対称変換。盤面が対称な時は複数の変換が同じ正準形になる", "family_id": "正準形を
position_identity_hash で固定ハッシュにした値。同じ family は学習の train/validation に跨がせない（分割側で使う）",
    "canonicalization_version": "正準化規則の版（PositionIdentity の正準化規則と同じ版）"
  },
  "補足": [
    "規則と手番は同一性に含むため、色の入れ替えや別の規則は別の family になる",
    "盤面が対称な局面では正準形へ移す変換が一意ではない。手の対応づけは、どの変換を使っても正準形上の評価と一致すること（評価が
D4 不変の時）を検査する"
  ]
}
*/
struct CanonicalFamily {
    PositionIdentity canonical;
    BoardSymmetry transform_from_raw{BoardSymmetry::Identity};
    std::uint64_t family_id{};
    std::uint32_t canonicalization_version{1};
};

/*
{
  "責務": { "MoveValue": "手ごとの値（方策・評価など）を、着手位置と一緒に保持する。値の意味は呼び出し側が決める" },
  "フィールド": {
    "move": "対象の手の位置",
    "value": "その手に付く値。写像では変えない"
  }
}
*/
struct MoveValue {
    Position move{};
    double value{};
};

/*
{
  "責務": { "inverse_symmetry": "対称変換の逆変換を返す" },
  "引数": { "symmetry": "対称変換" },
  "戻り値": { "BoardSymmetry": "逆変換。90度回転の逆は270度回転、それ以外は自分自身が逆になる" }
}
*/
[[nodiscard]] BoardSymmetry inverse_symmetry(BoardSymmetry symmetry) noexcept;

/*
{
  "責務": { "board_symmetry_name": "対称変換を JSON などへ書く固定の識別子へ変換する" },
  "引数": { "symmetry": "対称変換" },
  "戻り値": { "string_view": "identity・rotate90・rotate180・rotate270・flip_horizontal・flip_vertical・transpose・anti_transpose のいずれか" }
}
*/
[[nodiscard]] std::string_view board_symmetry_name(BoardSymmetry symmetry) noexcept;

/*
{
  "責務": { "board_symmetry_from_name": "board_symmetry_name の識別子を対称変換へ戻す" },
  "引数": { "name": "識別子の文字列（大文字・別名は受け付けない）" },
  "戻り値": { "BoardSymmetry": "対応する対称変換" },
  "エラー": { "std::invalid_argument": "既知の識別子でない時（不正な対称変換を読まないため）" }
}
*/
[[nodiscard]] BoardSymmetry board_symmetry_from_name(std::string_view name);

/*
{
  "責務": { "make_canonical_family": "局面の同一性から D4 の正準形と family_id を作る" },
  "処理": [
    "canonicalize_position_identity で8通りの対称変換から正準形を選ぶ",
    "正準形を position_identity_hash で固定ハッシュにし family_id とする"
  ],
  "引数": { "identity": "元の局面（正方形盤面）" },
  "戻り値": { "CanonicalFamily": "正準形・元からの変換・family_id" },
  "補足": ["盤面の大きさが合わない時は apply_symmetry と同じく std::invalid_argument を投げる"]
}
*/
[[nodiscard]] CanonicalFamily make_canonical_family(const PositionIdentity& identity);

/*
{
  "責務": { "map_move_to_canonical": "元の局面の着手位置を正準形の着手位置へ移す" },
  "処理": ["元の局面から正準形へ使った変換で、着手位置を移す"],
  "引数": {
    "transform_from_raw": "元の局面から正準形へ移した変換（CanonicalFamily の同名フィールド）",
    "move": "元の局面の着手位置",
    "board_size": "正方形盤面の一辺"
  },
  "戻り値": { "Position": "正準形での着手位置" },
  "エラー": { "std::invalid_argument": "move が盤面の外にある時" }
}
*/
[[nodiscard]] Position map_move_to_canonical(BoardSymmetry transform_from_raw, Position move, std::size_t board_size);

/*
{
  "責務": { "map_move_from_canonical": "正準形の着手位置を元の局面の着手位置へ戻す" },
  "処理": ["map_move_to_canonical の逆写像を使う。戻した結果は元の局面の盤面上の位置になる"],
  "引数": {
    "transform_from_raw": "元の局面から正準形へ移した変換",
    "canonical_move": "正準形での着手位置",
    "board_size": "正方形盤面の一辺"
  },
  "戻り値": { "Position": "元の局面での着手位置" },
  "エラー": { "std::invalid_argument": "canonical_move が盤面の外にある時" }
}
*/
[[nodiscard]] Position map_move_from_canonical(BoardSymmetry transform_from_raw, Position canonical_move,
                                               std::size_t board_size);

/*
{
  "責務": { "map_move_values_to_canonical": "手ごとの値の列を、正準形の着手位置へ写す" },
  "処理": [
    "各要素の着手位置を map_move_to_canonical で移す",
    "値と並び順は変えない（方策・評価と手の対応を保つ）"
  ],
  "引数": {
    "transform_from_raw": "元の局面から正準形へ移した変換",
    "values": "元の局面の手ごとの値",
    "board_size": "正方形盤面の一辺"
  },
  "戻り値": { "std::vector<MoveValue>": "正準形での手ごとの値（入力と同じ順）" },
  "エラー": { "std::invalid_argument": "着手位置が盤面の外にある時" }
}
*/
[[nodiscard]] std::vector<MoveValue> map_move_values_to_canonical(BoardSymmetry transform_from_raw,
                                                                  const std::vector<MoveValue>& values,
                                                                  std::size_t board_size);

} // namespace kadoka::othello
