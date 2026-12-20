#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/search_ablation.hpp"

namespace ab = kadoka::othello::search_ablation;

/*
{
  "責務": { "parse_mode": "引数の文字列を計測条件に変える" },
  "処理": ["fixed_depth・fixed_node・fixed_time のいずれかを返す。それ以外は例外にする"],
  "引数": { "text": "引数の値" },
  "戻り値": { "BenchmarkMode": "計測条件" },
  "エラー": { "invalid_argument": "知らない名前の時" },
  "副作用": "なし"
}
*/
ab::BenchmarkMode parse_mode(const std::string& text) {
    if (text == "fixed_depth") return ab::BenchmarkMode::FixedDepth;
    if (text == "fixed_node") return ab::BenchmarkMode::FixedNode;
    if (text == "fixed_time") return ab::BenchmarkMode::FixedTime;
    throw std::invalid_argument("未知の mode: " + text);
}

/*
{
  "責務": { "main": "固定 benchmark corpus の上で、TT on/off の ablation を3つの計測条件で走らせ、JSON 報告を出す（Issue #189）" },
  "処理": [
    "corpus を生成して検査する",
    "引数で選んだ計測条件（既定は3つすべて）ごとに、tt_on と tt_off を同じ条件で計測する",
    "fixed_depth では、置換表の有無で値と最善手が一致するかを確かめる。一致しなければ失敗",
    "tt_off を基準に tt_on を閾値で比べ、悪化があれば失敗",
    "報告を JSON で出力先へ書く（無ければ標準出力）"
  ],
  "引数": {
    "--mode": "fixed_depth・fixed_node・fixed_time。省略時は3つすべて",
    "--depth": "読みの深さ（既定 3）",
    "--max-nodes": "fixed_node の総ノード上限（既定 200000）",
    "--max-time-ms": "fixed_time の1局面あたりの時間上限（既定 50）",
    "--repeats": "繰り返し数（既定 3）",
    "--tt-entries": "置換表の要求件数（既定 65536）",
    "--max-nodes-ratio": "fixed_depth の許すノード数の倍率（既定 1.05）",
    "--max-depth-drop": "fixed_node・fixed_time の許す平均完了深さの低下（既定 0.25）",
    "--out": "報告の出力先ファイル"
  },
  "戻り値": { "int": "成功なら 0、正しさ違反・悪化・入出力の失敗なら 1" },
  "副作用": "出力先のファイルを作る、または標準出力へ書く"
}
*/
int main(int argc, char** argv) {
    try {
        std::vector<ab::BenchmarkMode> modes{ab::BenchmarkMode::FixedDepth, ab::BenchmarkMode::FixedNode,
                                             ab::BenchmarkMode::FixedTime};
        ab::RunOptions options;
        ab::RegressionThreshold threshold;
        std::string out_path;
        for (int i = 1; i + 1 < argc; i += 2) {
            const std::string key = argv[i];
            const std::string value = argv[i + 1];
            if (key == "--mode") modes = {parse_mode(value)};
            else if (key == "--depth") options.depth = std::stoull(value);
            else if (key == "--max-nodes") options.max_nodes = std::stoull(value);
            else if (key == "--max-time-ms") options.max_time_ms = std::stoull(value);
            else if (key == "--repeats") options.repeats = std::stoull(value);
            else if (key == "--tt-entries") options.tt_entries = std::stoull(value);
            else if (key == "--max-nodes-ratio") threshold.max_nodes_ratio = std::stod(value);
            else if (key == "--max-depth-drop") threshold.max_depth_drop = std::stod(value);
            else if (key == "--out") out_path = value;
            else throw std::invalid_argument("未知の引数: " + key);
        }

        const auto entries = kadoka::othello::benchmark::generate_benchmark_corpus();
        kadoka::othello::benchmark::verify_benchmark_corpus(entries);

        std::vector<ab::BenchmarkRun> runs;
        std::vector<std::string> failures;
        for (const ab::BenchmarkMode mode : modes) {
            options.mode = mode;
            const ab::AblationConfig tt_on{"tt_on", true};
            const ab::AblationConfig tt_off{"tt_off", false};
            ab::BenchmarkRun on = ab::run_benchmark(entries, tt_on, options);
            ab::BenchmarkRun off = ab::run_benchmark(entries, tt_off, options);
            if (mode == ab::BenchmarkMode::FixedDepth) {
                for (const std::string& p : ab::check_tt_correctness(on.metrics, off.metrics)) {
                    failures.push_back(ab::mode_name(mode) + ": " + p);
                }
            }
            for (const std::string& v : ab::check_regression(off.summary, on.summary, threshold)) {
                failures.push_back(ab::mode_name(mode) + ": " + v);
            }
            runs.push_back(std::move(off));
            runs.push_back(std::move(on));
        }

        const std::string report = ab::serialize_report(runs, ab::unsupported_switches());
        if (out_path.empty()) {
            std::cout << report;
        } else {
            std::ofstream out(out_path, std::ios::binary);
            out << report;
            if (!out) {
                std::cerr << "出力に失敗: " << out_path << '\n';
                return 1;
            }
        }
        for (const std::string& f : failures) {
            std::cerr << "失敗: " << f << '\n';
        }
        return failures.empty() ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
