#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/cli_number.hpp"
#include "kadoka_othello/hot_path_latency.hpp"

/*
{
  "責務": { "main": "固定 benchmark corpus で latency（p50・p95・p99・max）と throughput の profile を作り、基準があれば warm p95 の regression を判定する（Issue #99）" },
  "処理": [
    "argv[1] の corpus を読み、argv[2] の回数で measure_latency_profile を実行する（1 以上の整数）",
    "結果を serialize_latency_profile の JSON にして argv[3] のファイルへ書く",
    "argv[4] があれば基準の profile を読み、argv[5]（省略時 kDefaultP95MaxRatio）を上限比として compare_p95_regression で判定する",
    "判定の結果を JSON にして標準出力へ書く。不合格なら終了コード 3 を返す"
  ],
  "引数": {
    "argv[1]": "corpus ファイル（例: evaluation/benchmark-corpus/benchmark_corpus_v1.json）",
    "argv[2]": "1 局面あたりの warm 計測回数（1 以上）",
    "argv[3]": "profile の出力先ファイル",
    "argv[4]": "基準の profile（任意）",
    "argv[5]": "p95 の上限比（任意。1 より大きく有限）"
  },
  "戻り値": { "int": "成功・全行合格なら 0、引数や入出力の誤りなら 1 以上、p95 の regression で不合格なら 3" },
  "副作用": "出力先のファイルを作る。基準がある時は判定の JSON を標準出力へ書く"
}
*/
int main(int argc, char** argv) {
    if (argc < 4 || argc > 6) {
        std::cerr << "usage: kadoka_hot_path_latency_tool <corpus.json> <repeat> <profile.json> [<baseline.json> [<max_ratio>]]\n";
        return 2;
    }

    try {
        const std::size_t repeat =
            kadoka::othello::cli::parse_size_strict("repeat", argv[2], 1, kadoka::othello::cli::kSizeMax);

        double max_ratio = kadoka::othello::benchmark::kDefaultP95MaxRatio;
        if (argc == 6) {
            max_ratio = kadoka::othello::cli::parse_finite_double_strict("max_ratio", argv[5], 0.0, 1.0e300);
        }

        std::ifstream in(argv[1], std::ios::binary);
        if (!in) {
            std::cerr << "corpus を開けない: " << argv[1] << '\n';
            return 1;
        }
        std::ostringstream buffer;
        buffer << in.rdbuf();

        const auto entries = kadoka::othello::benchmark::parse_benchmark_corpus(buffer.str());
        const auto report = kadoka::othello::benchmark::measure_latency_profile(entries, repeat);

        std::ofstream out(argv[3], std::ios::binary);
        out << kadoka::othello::benchmark::serialize_latency_profile(report);
        if (!out) {
            std::cerr << "出力に失敗: " << argv[3] << '\n';
            return 1;
        }
        out.close();

        if (argc >= 5) {
            std::ifstream base(argv[4], std::ios::binary);
            if (!base) {
                std::cerr << "基準を開けない: " << argv[4] << '\n';
                return 1;
            }
            std::ostringstream base_buffer;
            base_buffer << base.rdbuf();
            const auto baseline_rows = kadoka::othello::benchmark::parse_latency_profile_rows(base_buffer.str());
            const auto result = kadoka::othello::benchmark::compare_p95_regression(report, baseline_rows, max_ratio);
            std::cout << kadoka::othello::benchmark::serialize_regression_result(result);
            if (!result.passed) {
                return 3;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
