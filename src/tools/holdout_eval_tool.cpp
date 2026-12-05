// exact holdout の局面（BoardState JSONL）で、厳密読みの最善手と参照教師の手を照合する開発用ツール。
// データのパスは引数で受け、リポジトリ内のデータは参照しない。

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/holdout_eval.hpp"

namespace holdout = kadoka::othello::holdout;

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
              << "  --limit N          先頭 N 局面だけ評価する（0 なら全件。既定 0）\n";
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
void print_summary(const std::string& prefix, const holdout::HoldoutSummary& summary) {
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
              << prefix << "regret_max=" << summary.regret_max << '\n'
              << prefix << "exact_nodes=" << summary.exact_nodes << '\n'
              << prefix << "exact_ms_total=" << summary.exact_ms_total << '\n'
              << prefix << "exact_ms_max=" << summary.exact_ms_max << '\n';
    std::cout.unsetf(std::ios::fixed);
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
    return 0;
}
