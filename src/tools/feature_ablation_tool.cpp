#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/feature_ablation.hpp"

/*
{
  "責務": { "main": "handcrafted feature ablation を既定の条件で実行し、JSON と Markdown 要約を出力する CLI（Issue #188）" },
  "処理": ["引数の解釈と実行は kadoka::othello::ablation::run_ablation_cli に任せる"],
  "引数": {
    "--out": "JSON の出力先（省略時は標準出力）",
    "--summary": "Markdown 要約の出力先（省略時は書かない）",
    "--min-mean-abs-delta": "material と判定する平均の絶対差の閾値（既定 0.001）",
    "--min-sign-flip-rate": "material と判定する符号変化の割合の閾値（既定 0.01）",
    "--with-feature-only": "one-feature-only の設定も評価する"
  },
  "戻り値": { "int": "0: 成功、1: 実行時の失敗、2: 引数の誤り" },
  "副作用": "出力先のファイルを作る、または標準出力へ書く。エラーは標準エラー出力へ書く"
}
*/
int main(int argc, char** argv) {
    // 引数の先頭（プログラム名）を除いて渡す
    const std::vector<std::string> args(argv + 1, argv + argc);
    return kadoka::othello::ablation::run_ablation_cli(args, std::cout, std::cerr);
}
