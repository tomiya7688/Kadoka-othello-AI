#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 正方形盤面の対称変換（D4 の8通り）。Identity は恒等変換。
enum class BoardSymmetry : std::uint8_t {
    Identity,
    Rotate90,
    Rotate180,
    Rotate270,
    FlipHorizontal,
    FlipVertical,
    Transpose,
    AntiTranspose,
};

/*
{
  "責務": { "PositionIdentity": "局面の同一性を、手順や履歴を含まずに表す（#458）" },
  "フィールド": {
    "rules": "勝敗規則の識別子",
    "board_size": "盤面の一辺",
    "side_to_move": "手番",
    "board": "盤面を行優先で並べた1文字ずつの列。. は空、B は黒、W は白"
  },
  "補足": [
    "手数・履歴・対局 ID は含めない",
    "色の入れ替えは対称変換に含めない（手番と色の意味が変わるため）"
  ]
}
*/
struct PositionIdentity {
    RulesetIdentity rules;
    std::size_t board_size{8};
    Player side_to_move{Player::Black};
    std::string board;
};

/*
{
  "責務": { "CanonicalPositionIdentity": "正準化した局面の同一性と、元の局面からの変換を保持する（#458）" },
  "フィールド": {
    "canonical": "正準化後の局面",
    "transform_from_raw": "元の局面から正準形へ移すのに使った対称変換",
    "canonicalization_version": "正準化規則の版"
  }
}
*/
struct CanonicalPositionIdentity {
    PositionIdentity canonical;
    BoardSymmetry transform_from_raw{BoardSymmetry::Identity};
    std::uint32_t canonicalization_version{1};
};

/*
{
  "責務": { "make_position_identity": "盤面・手番・規則から局面の同一性を作る" },
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "rules": "勝敗規則の識別子"
  },
  "戻り値": { "PositionIdentity": "局面の同一性" }
}
*/
[[nodiscard]] PositionIdentity make_position_identity(
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules);

/*
{
  "責務": { "serialize_position_identity": "局面の同一性を、固定の書式の文字列にする（ハッシュの入力）" },
  "引数": { "identity": "局面の同一性" },
  "戻り値": { "string": "kadoka.position.v1 の書式の文字列" }
}
*/
[[nodiscard]] std::string serialize_position_identity(const PositionIdentity& identity);

/*
{
  "責務": { "position_identity_hash": "局面の同一性の固定ハッシュ（FNV-1a 64 bit）を返す" },
  "処理": ["serialize_position_identity の結果を FNV-1a 64 bit でハッシュする"],
  "引数": { "identity": "局面の同一性" },
  "戻り値": { "uint64": "ハッシュ値。版が変わるまで変わらない" }
}
*/
[[nodiscard]] std::uint64_t position_identity_hash(const PositionIdentity& identity);

/*
{
  "責務": { "map_position_under_symmetry": "マスを対称変換で移した先のマスを返す（盤面の変換と同じ写像）" },
  "処理": ["apply_symmetry と同じ写像で、マス (row, col) の移動先を求める"],
  "引数": {
    "symmetry": "適用する対称変換",
    "position": "移す前のマス",
    "board_size": "正方形盤面の一辺"
  },
  "戻り値": { "Position": "移した後のマス" },
  "補足": ["着手位置の対応づけに使う。盤面が board_size の正方形であること"]
}
*/
[[nodiscard]] Position map_position_under_symmetry(BoardSymmetry symmetry, Position position,
                                                   std::size_t board_size) noexcept;

/*
{
  "責務": { "apply_symmetry": "局面の同一性に対称変換を適用する" },
  "処理": ["盤面の各マスを変換先へ移す。手番と規則は変えない"],
  "引数": {
    "identity": "変換する局面",
    "symmetry": "適用する対称変換"
  },
  "戻り値": { "PositionIdentity": "変換後の局面" }
}
*/
[[nodiscard]] PositionIdentity apply_symmetry(
    const PositionIdentity& identity,
    BoardSymmetry symmetry);

/*
{
  "責務": { "canonicalize_position_identity": "8通りの対称変換のうち、盤面の文字列が最小になるものを正準形にする" },
  "処理": [
    "8通りの対称変換をすべて試す",
    "盤面の文字列が最小のもの（同じ場合は Identity に近い順）を選ぶ"
  ],
  "引数": { "identity": "元の局面" },
  "戻り値": { "CanonicalPositionIdentity": "正準形と、元からの変換" }
}
*/
[[nodiscard]] CanonicalPositionIdentity canonicalize_position_identity(
    const PositionIdentity& identity);

/*
{
  "責務": { "canonical_first_occurrence": "対称変換で同じになる局面を重複とみなし、各局面の代表（最初に現れた位置）を返す（#458・dedup adapter）" },
  "処理": [
    "各局面を canonicalize_position_identity で正準形にし、serialize_position_identity の文字列を鍵にする",
    "同じ鍵の最初の位置を代表にする。各要素は、自分の代表の位置を返す（代表自身は自分の位置）"
  ],
  "引数": { "identities": "重複を調べる局面の並び" },
  "戻り値": { "vector<size_t>": "各要素の代表の位置。同じ位置なら初めての局面（重複ではない）" },
  "エラー": { "invalid_argument": "局面が正準化できない時（盤面の大きさや規則が不正）" }
}
*/
[[nodiscard]] std::vector<std::size_t> canonical_first_occurrence(
    const std::vector<PositionIdentity>& identities);

}  // namespace kadoka::othello
