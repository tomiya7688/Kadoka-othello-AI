#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/cli_number.hpp"
#include "kadoka_othello/hot_path_benchmark.hpp"

/*
{
  "責務": { "main": "固定 benchmark corpus を読み、mobility と frontier の評価時間を測って JSON として出す（Issue #175・#176）" },
  "処理": [
    "argv[1] の corpus ファイルを読み、parse_benchmark_corpus で局面にする",
    "argv[2] の回数で measure_hot_path を実行する（厳密に 1 以上の整数として読む）",
    "結果を serialize_hot_path_report で JSON の文字列にし、argv[3] があればそのファイルへ、無ければ標準出力へ書く"
  ],
  "引数": {
    "argv[1]": "corpus ファイル（例: evaluation/benchmark-corpus/benchmark_corpus_v1.json）",
    "argv[2]": "1 局面あたりの計測回数（1 以上）",
    "argv[3]": "出力先のファイル（省略時は標準出力）"
  },
  "戻り値": { "int": "成功なら 0、引数の誤りや失敗なら 1 以上" },
  "副作用": "出力先のファイルを作る、または標準出力へ書く"
}
*/
int main(int argc, char** argv) {
    if (argc < 3 || argc > 4) {
        std::cerr << "usage: kadoka_hot_path_benchmark <corpus.json> <repeat> [output.json]\n";
        return 2;
    }

    try {
        const std::size_t repeat =
            kadoka::othello::cli::parse_size_strict("repeat", argv[2], 1, kadoka::othello::cli::kSizeMax);

        std::ifstream in(argv[1], std::ios::binary);
        if (!in) {
            std::cerr << "corpus を開けない: " << argv[1] << '\n';
            return 1;
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();

        const auto entries = kadoka::othello::benchmark::parse_benchmark_corpus(buffer.str());
        const auto report = kadoka::othello::benchmark::measure_hot_path(entries, repeat);
        const std::string text = kadoka::othello::benchmark::serialize_hot_path_report(report);

        if (argc == 4) {
            std::ofstream out(argv[3], std::ios::binary);
            out << text;
            if (!out) {
                std::cerr << "出力に失敗: " << argv[3] << '\n';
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
