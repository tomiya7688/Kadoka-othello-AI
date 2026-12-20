#include <fstream>
#include <iostream>
#include <string>

#include "kadoka_othello/benchmark_corpus.hpp"

/*
{
  "責務": { "main": "固定 benchmark corpus を生成し、検査してから JSON として出す（Issue #187）" },
  "処理": [
    "generate_benchmark_corpus で局面を作り、verify_benchmark_corpus で確かめる",
    "引数に出力先があればそのファイルへ、無ければ標準出力へ書く"
  ],
  "引数": { "argv[1]": "出力先のファイル（省略時は標準出力）" },
  "戻り値": { "int": "成功なら 0、失敗なら 1" },
  "副作用": "出力先のファイルを作る、または標準出力へ書く"
}
*/
int main(int argc, char** argv) {
    try {
        const auto entries = kadoka::othello::benchmark::generate_benchmark_corpus();
        kadoka::othello::benchmark::verify_benchmark_corpus(entries);
        const std::string text = kadoka::othello::benchmark::serialize_benchmark_corpus(entries);
        if (argc >= 2) {
            std::ofstream out(argv[1], std::ios::binary);
            out << text;
            if (!out) {
                std::cerr << "出力に失敗: " << argv[1] << '\n';
                return 1;
            }
        } else {
            std::cout << text;
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
