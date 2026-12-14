#pragma once

#include <cstddef>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/game_record.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "PositionSourceOptions": "Board State の逐次読みで局面を絞り込む条件を保持する（#203）" },
  "フィールド": {
    "board_sizes": "残す盤面の一辺の一覧。空なら全サイズを残す。値は 6・8・10 のみ",
    "variant": "残す勝敗規則。未指定なら全規則を残す"
  },
  "補足": ["規則の絞り込みは BoardState の rules.variant で判定する"]
}
*/
struct PositionSourceOptions {
    std::vector<std::size_t> board_sizes;
    std::optional<GameVariant> variant;
};

/*
{
  "責務": { "PositionSourceItem": "逐次読みで1局面ぶん取り出した結果を保持する（#203）" },
  "フィールド": {
    "position_id": "局面の識別子。game_id と ply を @ で連結した文字列（例: 01ARZ...@12）",
    "record": "元の BoardState。pass も ply を1つ消費した局面としてそのまま入る"
  },
  "補足": ["pass は GameAux 側でのみ判別できるため、この構造体では ply の連続として扱う"]
}
*/
struct PositionSourceItem {
    std::string position_id;
    BoardStateRecord record;
};

/*
{
  "責務": { "PositionSourceStats": "逐次読みの集計結果を保持する（#203）" },
  "フィールド": {
    "lines": "読んだ行数（空行を除く）",
    "accepted": "絞り込みを通って visitor に渡した局面数",
    "filtered_out": "絞り込みで捨てた局面数",
    "games": "読んだ対局の数"
  }
}
*/
struct PositionSourceStats {
    std::size_t lines{};
    std::size_t accepted{};
    std::size_t filtered_out{};
    std::size_t games{};
};

/*
{
  "責務": { "stream_position_source": "Board State JSONL を1行ずつ読み、条件に合う局面を visitor へ渡す（#203）" },
  "処理": [
    "1行ごとに parse し、visitor へ渡したら次の行へ進む。全局面をメモリに載せない",
    "options の盤面サイズと規則で絞り込み、捨てた数を数える",
    "同じ game_id の局面は連続して並んでいることを要求する。閉じた対局の game_id が戻ってきたら不正として扱う",
    "同じ対局の中では ply が厳密に増えることを要求する（pass も ply を1つ消費するため増える）"
  ],
  "引数": {
    "board_state_input": "Board State JSONL の入力",
    "options": "絞り込みの条件",
    "visitor": "局面を1つずつ受け取る関数。引数は PositionSourceItem の右辺値"
  },
  "戻り値": { "PositionSourceStats": "読んだ行数・採用数・除外数・対局数" },
  "副作用": ["visitor を呼ぶ。入力ストリームを最後まで読む"],
  "エラー": {
    "invalid_argument": "board_sizes に 6・8・10 以外の値がある",
    "runtime_error": "行の parse に失敗した（行番号を含む）・game_id が連続しない・ply が増えない"
  },
  "補足": [
    "メモリ使用量は1行・現在の対局の末尾 ply・閉じた対局の game_id の集合で決まり、局面数に比例しない",
    "閉じた対局の game_id が後で再び現れる入力は、対局が連続していないため拒否する"
  ]
}
*/
PositionSourceStats stream_position_source(
    std::istream& board_state_input,
    const PositionSourceOptions& options,
    const std::function<void(PositionSourceItem&&)>& visitor);

/*
{
  "責務": { "is_supported_position_source_board_size": "盤面サイズが対象の 6・8・10 かを判定する（#203）" },
  "引数": { "board_size": "判定する一辺の長さ" },
  "戻り値": { "bool": "6・8・10 のいずれかなら true" }
}
*/
[[nodiscard]] bool is_supported_position_source_board_size(
    std::size_t board_size) noexcept;

}  // namespace kadoka::othello
