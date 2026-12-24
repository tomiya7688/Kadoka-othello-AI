// スライムの記憶の専用 benchmark を実行し、決定的な JSON で書き出すツール（#146）
// 使い方: kadoka_slime_benchmark <node-count> <seed> <probes> <out.json|-> [signal-delay] [thinking-deadline]
// 外部データは使わず、固定の合成局面だけで計測する。同じ引数なら同じ JSON になる。

#include <cstddef>
#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/slime_benchmark.hpp"

namespace {

/*
{
  "責務": { "parse_unsigned": "引数の文字列を非負の整数にする" },
  "引数": { "text": "数字だけの引数", "name": "エラー表示に使う引数の名前" },
  "戻り値": { "uint64_t": "変換した値" },
  "エラー": { "std::invalid_argument": "数字以外を含む、または空の時" }
}
*/
std::uint64_t parse_unsigned(const std::string& text, const char* name) {
    if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos) {
        throw std::invalid_argument(std::string("slime benchmark: 非負の整数を指定してください: ") + name);
    }
    return std::stoull(text);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5 && argc != 6 && argc != 7) {
        std::cerr << "使い方: kadoka_slime_benchmark <node-count> <seed> <probes> <out.json|-> [signal-delay] [thinking-deadline]\n";
        return 2;
    }
    try {
        kadoka::othello::slime::MemoryProbeConfig config;
        config.node_count = static_cast<std::size_t>(parse_unsigned(argv[1], "node-count"));
        config.seed = parse_unsigned(argv[2], "seed");
        config.probes = static_cast<std::size_t>(parse_unsigned(argv[3], "probes"));
        if (argc >= 6) {
            config.timing.signal_delay_ticks = parse_unsigned(argv[5], "signal-delay");
        }
        if (argc == 7) {
            config.timing.thinking_deadline_ticks = parse_unsigned(argv[6], "thinking-deadline");
        }

        const std::string out_path = argv[4];
        const kadoka::othello::slime::MemoryBenchmarkReport report =
            kadoka::othello::slime::run_memory_probe_suite(config);
        if (out_path == "-") {
            kadoka::othello::slime::write_memory_benchmark_json(std::cout, config, report);
        } else {
            std::ofstream file(out_path, std::ios::binary);
            if (!file) {
                std::cerr << "出力を開けません: " << out_path << "\n";
                return 1;
            }
            kadoka::othello::slime::write_memory_benchmark_json(file, config, report);
        }
    } catch (const std::exception& error) {
        std::cerr << "slime benchmark failed: " << error.what() << "\n";
        return 1;
    }
    return 0;
}
