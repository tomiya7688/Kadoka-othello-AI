#pragma once

#include <chrono>
#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "ProcessTimeoutError": "run_process_and_wait_with_timeout が制限時間内に終わらなかった子プロセスを強制終了・回収した後に投げる例外（#55）" },
  "補足": ["例外を投げる時点で子プロセスは終了済みで、回収（reap）も完了している"]
}
*/
class ProcessTimeoutError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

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

/*
{
  "責務": { "run_process_and_wait_with_timeout": "run_process_and_wait と同じ起動方式で、制限時間を超えた子プロセスを強制終了して回収する（#55）" },
  "処理": [
    "制限時間が 0 以下なら、制限なしの run_process_and_wait と同じ動きをする",
    "POSIX では fork 後の親が waitpid(WNOHANG) を短い間隔で繰り返し、終了または期限切れを確かめる",
    "期限切れの時は SIGKILL を送り、blocking の waitpid で子を回収してから ProcessTimeoutError を投げる",
    "Windows では WaitForSingleObject に制限時間を渡し、期限切れなら TerminateProcess のうえで有限時間の待機を行う"
  ],
  "引数": {
    "executable": "起動する実行ファイルのパス",
    "arguments": "実行ファイルへ渡す引数の配列。各要素が1つの引数になる",
    "timeout": "子プロセスに許す最大の実行時間。0 以下は無制限"
  },
  "戻り値": { "exit_code": "子プロセスの終了コード。シグナル終了は 128 + シグナル番号。起動不能は 127" },
  "副作用": "期限切れの時は子プロセスを強制終了し、回収する",
  "エラー": {
    "ProcessTimeoutError": "制限時間内に終わらず、強制終了・回収した時",
    "std::runtime_error": "fork・wait・強制終了等の OS 呼び出しが失敗した時"
  },
  "補足": [
    "強制終了するのは直接の子プロセスだけで、その子が作った孫プロセスは対象外",
    "POSIX の待機は 5ms 間隔の確認で、制限時間の精度はおおむね 5ms 程度"
  ]
}
*/
int run_process_and_wait_with_timeout(
    const std::string& executable,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds timeout);

}  // namespace kadoka::othello
