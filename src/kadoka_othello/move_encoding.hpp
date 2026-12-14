#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 手の表現の識別名（行と列の組を、盤面の行優先の添字で表す版）
inline constexpr std::string_view kMoveEncodingRowMajorV1 = "kadoka.move.row_major.v1";

/*
{
  "責務": { "MoveEncoding": "盤面の大きさごとの手の表現の契約。policy の添字と手（行・列）を1対1に対応させる（#407）" },
  "フィールド": {
    "name": "手の表現の識別名（kadoka.move.row_major.v1 のみ）",
    "board_size": "盤面の一辺。6・8・10 のいずれか"
  },
  "補足": ["添字は盤面の行優先（index = row * board_size + col）。Pass は盤面の升の数の添字に置く"]
}
*/
struct MoveEncoding {
    std::string name;
    std::size_t board_size{8};
};

/*
{
  "責務": { "validate_move_encoding": "手の表現の契約が、使える名前と盤面の大きさを持つかを確かめる（#407）" },
  "処理": [
    "name が kadoka.move.row_major.v1 であること",
    "board_size が 6・8・10 のいずれかであること。他の大きさは別の契約として拒否する"
  ],
  "引数": { "encoding": "確かめる契約" },
  "エラー": { "invalid_argument": "名前または盤面の大きさが対応しない時" }
}
*/
void validate_move_encoding(const MoveEncoding& encoding);

/*
{
  "責務": { "policy_size": "policy の長さ（盤面の升の数 + Pass の 1 つ）を返す（#407）" },
  "引数": { "encoding": "契約（検査済みであること）" },
  "戻り値": { "size_t": "board_size * board_size + 1" }
}
*/
[[nodiscard]] std::size_t policy_size(const MoveEncoding& encoding);

/*
{
  "責務": { "pass_index": "Pass を表す policy の添字を返す（#407）" },
  "戻り値": { "size_t": "board_size * board_size（最後の添字）" }
}
*/
[[nodiscard]] std::size_t pass_index(const MoveEncoding& encoding);

/*
{
  "責務": { "encode_move": "盤面の位置を policy の添字にする（#407）" },
  "処理": ["位置が盤面の内側にあることを確かめ、row * board_size + col を返す"],
  "引数": {
    "encoding": "契約",
    "move": "手の位置"
  },
  "戻り値": { "size_t": "policy の添字（0 以上 board_size * board_size 未満）" },
  "エラー": { "invalid_argument": "位置が盤面の外の時" }
}
*/
[[nodiscard]] std::size_t encode_move(const MoveEncoding& encoding, Position move);

/*
{
  "責務": { "decode_move": "policy の添字を手の位置に戻す。Pass の添字は空を返す（#407）" },
  "処理": [
    "添字が policy の長さを超えたら拒否する",
    "Pass の添字なら空を返す。そうでなければ行と列に戻す"
  ],
  "引数": {
    "encoding": "契約",
    "index": "policy の添字"
  },
  "戻り値": { "optional<Position>": "手の位置。Pass なら空" },
  "エラー": { "invalid_argument": "添字が policy の範囲の外の時" }
}
*/
[[nodiscard]] std::optional<Position> decode_move(const MoveEncoding& encoding, std::size_t index);

/*
{
  "責務": { "legal_policy_mask": "合法手の集合から、policy の合法性マスクを作る（#407）" },
  "処理": [
    "合法手が1つ以上あれば、その添字だけを立てる",
    "合法手が無ければ、Pass の添字だけを立てる（pass は合法手と同じ扱い）",
    "盤面の外の手は拒否する"
  ],
  "引数": {
    "encoding": "契約",
    "legal_moves": "手番の合法手"
  },
  "戻り値": { "vector<bool>": "policy の長さのマスク" },
  "エラー": { "invalid_argument": "盤面の外の手がある時" }
}
*/
[[nodiscard]] std::vector<bool> legal_policy_mask(
    const MoveEncoding& encoding,
    const std::vector<Position>& legal_moves);

}  // namespace kadoka::othello
