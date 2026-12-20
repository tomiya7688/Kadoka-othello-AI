#pragma once

#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "run_process_and_wait": "実行ファイルと引数の配列を shell を介さず直接起動し、終了を待って終了コードを返す（#27）" },
  "処理": [
    "POSIX では fork の前に argv を組み立て、子で execvp する",
    "Windows では実行ファイルと各引数を個別に引用して CreateProcessA へ渡す",
    "親は子の終了を待ち、終了コードを返す"
  ],
  "引数": {
    "executable": "起動する実行ファイルのパス。shell の検索を通さず、そのまま渡す",
    "arguments": "実行ファイルへ渡す引数。各要素が1つの引数になり、空白・引用符・$()・& 等も解釈されない"
  },
  "戻り値": { "exit_code": "子プロセスの終了コード。シグナルで終わった時は 128 + シグナル番号。起動できなかった時は 127" },
  "副作用": "子プロセスを1つ起動し、終了するまで待つ",
  "エラー": {
    "std::runtime_error": "fork・wait・パイプ等の OS 呼び出しが失敗した時（プロセスが起動できなかった場合は例外にせず 127 を返す）"
  },
  "補足": [
    "shell を経由しないため、引数の引用・展開による意図しない実行は起きない",
    "実行ファイルが見つからない場合は、POSIX では子が 127 で終了し、Windows では生成失敗として 127 を返す"
  ]
}
*/
int run_process_and_wait(
    const std::string& executable,
    const std::vector<std::string>& arguments);

}  // namespace kadoka::othello
