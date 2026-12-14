// exact holdout の局面（BoardState JSONL）で、厳密読みの最善手と参照教師の手を照合する開発用ツール。
// データのパスは引数で受け、リポジトリ内のデータは参照しない。

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/teacher_label.hpp"

namespace holdout = kadoka::othello::holdout;
namespace strong_search = kadoka::othello::strong_search;
using kadoka::othello::judge_strong_search;
using kadoka::othello::Position;
using kadoka::othello::StrongSearchJudgement;
using kadoka::othello::StrongSearchTrace;
using kadoka::othello::StrongSearchTraceIteration;
using kadoka::othello::strong_search_record_from_trace;

namespace {

/*
{
  "責務": { "usage": "使い方を標準エラーへ書く" },
  "処理": ["オプションと入力の形式を示す"],
  "引数": { "program": "実行ファイル名" }
}
*/
void usage(const char* program) {
    std::cerr << "使い方: " << program
              << " [--max-nodes N] [--teacher-depth D] [--limit N] BOARD_STATE_JSONL\n"
              << "  --max-nodes N      1局面の厳密読みのノード上限（既定 2000000）\n"
              << "  --teacher-depth D  参照教師の探索の深さ（既定 3）\n"
              << "  --limit N          先頭 N 局面だけ評価する（0 なら全件。既定 0）\n"
              << "  --strong-depth D   強い教師（反復深化）の最大の深さ。0 なら評価しない（既定 0）\n"
              << "  --strong-max-nodes N  強い教師の1局面のノード上限（既定 1000000）\n";
}

/*
{
  "責務": { "print_summary": "集計を key=value の行で標準出力へ書く" },
  "引数": {
    "prefix": "行の接頭辞（全体は空、残り空きマス数ごとは empties=k）",
    "summary": "書く集計"
  },
  "副作用": { "標準出力": "1行か複数行を書く" }
}
*/
void print_summary(
    const std::string& prefix,
    const holdout::HoldoutSummary& summary,
    bool include_exact = true) {
    std::cout << prefix << "positions=" << summary.positions << '\n'
              << prefix << "excluded_budget=" << summary.excluded_budget << '\n'
              << prefix << "excluded_no_move=" << summary.excluded_no_move << '\n'
              << prefix << "illegal_teacher=" << summary.illegal_teacher << '\n'
              << prefix << "evaluated=" << summary.evaluated << '\n'
              << prefix << "best_match=" << summary.best_match << '\n'
              << prefix << "best_match_rate=" << std::fixed << std::setprecision(6)
              << summary.best_match_rate() << '\n'
              << prefix << "wdl_match_rate=" << summary.wdl_match_rate() << '\n'
              << prefix << "regret_mean=" << summary.regret_mean() << '\n'
              << prefix << "regret_max=" << summary.regret_max << '\n';
    if (include_exact) {
        std::cout << prefix << "exact_nodes=" << summary.exact_nodes << '\n'
                  << prefix << "exact_ms_total=" << summary.exact_ms_total << '\n'
                  << prefix << "exact_ms_max=" << summary.exact_ms_max << '\n';
    }
    std::cout.unsetf(std::ios::fixed);
}

/*
{
  "責務": { "verdict_name": "T1 の判定結果を集計用の固定文字列へ変換する" },
  "引数": { "verdict": "判定結果" },
  "戻り値": { "string": "判定名（例: DepthTooShallow）" }
}
*/
std::string verdict_name(kadoka::othello::StrongSearchVerdict verdict) {
    using kadoka::othello::StrongSearchVerdict;
    switch (verdict) {
        case StrongSearchVerdict::Accepted: return "Accepted";
        case StrongSearchVerdict::NoDepth: return "NoDepth";
        case StrongSearchVerdict::DepthNotContiguous: return "DepthNotContiguous";
        case StrongSearchVerdict::DepthTooShallow: return "DepthTooShallow";
        case StrongSearchVerdict::BestMoveUnstable: return "BestMoveUnstable";
        case StrongSearchVerdict::PvInvalid: return "PvInvalid";
        case StrongSearchVerdict::NodesMissing: return "NodesMissing";
        case StrongSearchVerdict::RootValuesIncomplete: return "RootValuesIncomplete";
    }
    return "Unknown";
}

/*
{
  "責務": { "StrongStats": "強い教師の計算量と判定の集計を保持する（照合の集計とは別に持つ）" },
  "フィールド": {
    "nodes_total": "全局面の探索ノード数の合計",
    "ms_total": "全局面の探索の経過時間の合計（ミリ秒）",
    "ms_max": "1局面の探索の経過時間の最大（ミリ秒）",
    "no_completed": "完了した反復が1つも無かった局面数（教師の手が無い）",
    "completed_depth_sum": "完了した最後の深さの合計（平均の分子）",
    "completed_depth_min": "完了した最後の深さの最小",
    "completed_depth_max": "完了した最後の深さの最大",
    "verdicts": "T1 判定の理由ごとの局面数"
  }
}
*/
struct StrongStats {
    std::uint64_t nodes_total{};
    double ms_total{};
    double ms_max{};
    std::size_t no_completed{};
    std::uint64_t completed_depth_sum{};
    std::uint32_t completed_depth_min{0};
    std::uint32_t completed_depth_max{0};
    std::map<std::string, std::size_t> verdicts;
};

/*
{
  "責務": { "print_strong_stats": "強い教師の計算量と判定の集計を key=value で書く" },
  "引数": { "stats": "書く集計", "positions": "強い教師を計算した局面数" },
  "副作用": { "標準出力": "複数行を書く" }
}
*/
void print_strong_stats(const StrongStats& stats, std::size_t positions) {
    const std::size_t completed = positions - stats.no_completed;
    const double depth_mean = completed == 0
        ? 0.0
        : static_cast<double>(stats.completed_depth_sum) / static_cast<double>(completed);
    std::cout << "strong_search_nodes_total=" << stats.nodes_total << '\n'
              << "strong_search_ms_total=" << std::fixed << std::setprecision(3) << stats.ms_total << '\n'
              << "strong_search_ms_max=" << stats.ms_max << '\n'
              << "strong_no_completed_iteration=" << stats.no_completed << '\n'
              << "strong_completed_depth_mean=" << std::setprecision(3) << depth_mean << '\n'
              << "strong_completed_depth_min=" << stats.completed_depth_min << '\n'
              << "strong_completed_depth_max=" << stats.completed_depth_max << '\n';
    std::cout.unsetf(std::ios::fixed);
    for (const auto& [name, count] : stats.verdicts) {
        std::cout << "strong_verdict_" << name << "=" << count << '\n';
    }
}

}  // namespace

/*
{
  "責務": { "main": "holdout の局面ごとに厳密読みと参照教師を比べ、教師の精度の集計を標準出力へ書く" },
  "処理": [
    "引数を読み、ノード上限・教師の深さ・件数の上限を決める",
    "局面を1つずつ読み、solve_exact_root で厳密値を求め、経過時間を測る",
    "参照教師の手を選び、add_to_summary で全体と残り空きマス数ごとに集計する",
    "全体の集計と、残り空きマス数ごとの集計を key=value で書く"
  ],
  "引数": { "argc": "引数の数", "argv": "引数の並び（BOARD_STATE_JSONL を1つ）" },
  "戻り値": { "int": "成功なら 0。使い方の誤りや読めないファイルがあれば 1" },
  "副作用": { "標準出力": "集計を書く" }
}
*/
int main(int argc, char** argv) {
    std::uint64_t max_nodes = 2000000;
    std::size_t teacher_depth = 3;
    std::size_t limit = 0;
    std::size_t strong_depth = 0;
    std::uint64_t strong_max_nodes = 1000000;
    std::string input_path;

    try {
        for (int index = 1; index < argc; ++index) {
            const std::string arg = argv[index];
            if (arg == "--max-nodes" && index + 1 < argc) {
                max_nodes = std::stoull(argv[++index]);
            } else if (arg == "--teacher-depth" && index + 1 < argc) {
                teacher_depth = static_cast<std::size_t>(std::stoull(argv[++index]));
            } else if (arg == "--limit" && index + 1 < argc) {
                limit = static_cast<std::size_t>(std::stoull(argv[++index]));
            } else if (arg == "--strong-depth" && index + 1 < argc) {
                strong_depth = static_cast<std::size_t>(std::stoull(argv[++index]));
            } else if (arg == "--strong-max-nodes" && index + 1 < argc) {
                strong_max_nodes = std::stoull(argv[++index]);
            } else if (arg.rfind("--", 0) == 0) {
                usage(argv[0]);
                return 1;
            } else {
                input_path = arg;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "エラー: " << error.what() << '\n';
        return 1;
    }
    if (input_path.empty()) {
        usage(argv[0]);
        return 1;
    }

    std::ifstream input(input_path);
    if (!input) {
        std::cerr << "入力を開けません: " << input_path << '\n';
        return 1;
    }

    holdout::HoldoutSummary total;
    std::map<std::size_t, holdout::HoldoutSummary> by_empties;
    // 強い教師は照合の集計を別に持つ。厳密読みの時間とノード数は参照教師の側だけに数える
    holdout::HoldoutSummary strong_total;
    std::map<std::size_t, holdout::HoldoutSummary> strong_by_empties;
    StrongStats strong_stats;
    strong_search::StrongSearchOptions strong_options;
    strong_options.max_depth = static_cast<std::uint32_t>(strong_depth);
    strong_options.max_nodes = strong_max_nodes;
    try {
        std::string line;
        while (std::getline(input, line)) {
            if (line.empty()) continue;
            if (limit != 0 && total.positions >= limit) break;

            const kadoka::othello::BoardStateRecord record =
                kadoka::othello::parse_board_state_record_json(line);
            const std::size_t empties = holdout::count_empties(record.state);

            const auto started = std::chrono::steady_clock::now();
            const holdout::ExactRootResult exact =
                holdout::solve_exact_root(record.state, max_nodes);
            const auto finished = std::chrono::steady_clock::now();
            const double exact_ms =
                std::chrono::duration<double, std::milli>(finished - started).count();

            const auto teacher = holdout::reference_teacher_move(record.state, teacher_depth);
            holdout::add_to_summary(total, exact, teacher, exact_ms);
            holdout::add_to_summary(by_empties[empties], exact, teacher, exact_ms);

            if (strong_depth > 0) {
                const auto strong_started = std::chrono::steady_clock::now();
                const StrongSearchTrace trace =
                    strong_search::run_iterative_deepening(record.state, strong_options);
                const auto strong_finished = std::chrono::steady_clock::now();
                const double strong_ms = std::chrono::duration<double, std::milli>(
                    strong_finished - strong_started).count();

                const std::optional<Position> strong_move =
                    strong_search::last_completed_best_move(trace);
                if (!trace.iterations.empty()) {
                    strong_stats.nodes_total += trace.iterations.back().nodes.value_or(0);
                }
                strong_stats.ms_total += strong_ms;
                strong_stats.ms_max = std::max(strong_stats.ms_max, strong_ms);
                if (!strong_move) {
                    ++strong_stats.no_completed;
                } else {
                    // 完了した最後の深さを数える（判定の前に、深さの分布を見るため）
                    std::uint32_t completed_depth = 0;
                    for (const StrongSearchTraceIteration& iteration : trace.iterations) {
                        if (iteration.completed) completed_depth = iteration.depth;
                    }
                    strong_stats.completed_depth_sum += completed_depth;
                    strong_stats.completed_depth_min = strong_stats.completed_depth_min == 0
                        ? completed_depth
                        : std::min(strong_stats.completed_depth_min, completed_depth);
                    strong_stats.completed_depth_max =
                        std::max(strong_stats.completed_depth_max, completed_depth);
                }
                // 既存の判定経路（記録への変換と T1 の判定）に流す
                const StrongSearchJudgement judgement =
                    judge_strong_search(strong_search_record_from_trace(trace));
                ++strong_stats.verdicts[verdict_name(judgement.verdict)];

                // 厳密読みの時間・ノード数を強い教師の集計に入れないよう、0 にした結果を渡す
                holdout::ExactRootResult strong_exact = exact;
                strong_exact.nodes = 0;
                holdout::add_to_summary(strong_total, strong_exact, strong_move, 0.0);
                holdout::add_to_summary(strong_by_empties[empties], strong_exact, strong_move, 0.0);
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "エラー: " << error.what() << '\n';
        return 1;
    }

    std::cout << "max_nodes=" << max_nodes << '\n'
              << "teacher=reference_alpha_beta\n"
              << "teacher_depth=" << teacher_depth << '\n';
    print_summary("", total);
    for (const auto& [empties, summary] : by_empties) {
        print_summary("empties_" + std::to_string(empties) + "_", summary);
    }
    if (strong_depth > 0) {
        std::cout << "strong_teacher=iterative_deepening\n"
                  << "strong_max_depth=" << strong_depth << '\n'
                  << "strong_max_nodes=" << strong_max_nodes << '\n';
        print_summary("strong_", strong_total, false);
        print_strong_stats(strong_stats, total.positions);
        for (const auto& [empties, summary] : strong_by_empties) {
            print_summary("strong_empties_" + std::to_string(empties) + "_", summary, false);
        }
    }
    return 0;
}
