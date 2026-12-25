#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/defensive_label.hpp"
#include "kadoka_othello/relabel.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "DefensiveLabelExport": "relabel 記録の列から作った防御型ラベルの行と、行を作らなかった数を保持する" },
  "フィールド": {
    "rows": "作れた行（記録の順、候補の順）",
    "skipped_t4": "教師が T4（候補が無く、防御型ラベルを作れない）だった記録の数",
    "skipped_without_regret": "regret が無くて行を作らなかった候補の数（記録の合計）"
  },
  "補足": ["行の数は rows の大きさに一致する"]
}
*/
struct DefensiveLabelExport {
    std::vector<DefensiveLabelRow> rows;
    std::size_t skipped_t4{0};
    std::size_t skipped_without_regret{0};
};

/*
{
  "責務": { "build_defensive_label_export": "relabel 記録の列を教師ラベルへ変換し、防御型ラベルの行を作る（ファイルへは書かない）" },
  "処理": [
    "記録ごとに build_teacher_label で教師ラベルを作る（label_id は relabel:<game_id>:<ply>）",
    "教師が T4 の記録は行を作らず skipped_t4 を数える",
    "それ以外は build_defensive_label_rows で行を作り、regret が無い候補の数を集計する"
  ],
  "引数": { "records": "relabel 記録の列（盤面サイズは 6・8・10 のいずれか）" },
  "戻り値": { "DefensiveLabelExport": "作った行と、飛ばした数" },
  "副作用": "なし（ファイルを読まず、書かない）",
  "エラー": { "invalid_argument": "記録の game_id が空、盤面サイズが 6・8・10 以外、または教師と防御型ラベルの検査に通らない時" },
  "補足": ["合成の記録だけを使うこと。学習データを入力にしない"]
}
*/
[[nodiscard]] DefensiveLabelExport build_defensive_label_export(
    const std::vector<RelabelRecord>& records);

/*
{
  "責務": { "write_defensive_label_jsonl": "防御型ラベルの行を JSON Lines として一時ファイル経由で書き出す" },
  "処理": [
    "path の後ろに .tmp を付けた一時ファイルへ、行ごとに defensive_label_row_to_json の結果と改行を書く",
    "書き終えたら一時ファイルを path へ置き換える（途中で失敗しても path は古いまま）"
  ],
  "引数": {
    "path": "書き出し先のファイルパス（空は不可）",
    "rows": "書く行の列（空なら空のファイルを作る）"
  },
  "副作用": "path を上書きする。一時ファイルは成功時に名前が変わって消える",
  "エラー": {
    "invalid_argument": "path が空、または行が検査に通らない時",
    "runtime_error": "一時ファイルの作成・書き込み・置き換えに失敗した時"
  }
}
*/
void write_defensive_label_jsonl(
    const std::string& path,
    const std::vector<DefensiveLabelRow>& rows);

}  // namespace kadoka::othello
