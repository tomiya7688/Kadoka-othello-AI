#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/package_loader.hpp"

namespace kadoka::othello {

struct CreatorPosition {
    Board board;
    Player player{Player::Black};
    std::size_t ply{};
    RulesetIdentity rules;

    explicit CreatorPosition(std::size_t board_size = 8)
        : board(board_size) {}
};

struct AICreatorRunResult {
    std::string model_id;
    AIInspection inspection;
    double elapsed_us{};
};

struct AIBenchmarkResult {
    std::string model_id;
    std::size_t iterations{};
    double total_us{};
    double average_us{};
    double min_us{};
    double max_us{};
};

struct BatchAnalysisItem {
    std::string position_path;
    CreatorPosition position;
    AICreatorRunResult result;

    BatchAnalysisItem(
        std::string path,
        CreatorPosition loaded_position,
        AICreatorRunResult run_result)
        : position_path(std::move(path)),
          position(std::move(loaded_position)),
          result(std::move(run_result)) {}
};

[[nodiscard]] CreatorPosition load_creator_position(const std::string& path);
[[nodiscard]] std::vector<std::string> load_position_list(const std::string& path);

/*
{
  "責務": { "run_creator_inference": "1 つの局面で AI を 1 回推論する。1 回分の実体を作って使う（#444）" },
  "引数": {
    "package": "読み込み済みの AI package",
    "position": "推論する局面",
    "seed": "実体に渡す seed"
  },
  "戻り値": { "AICreatorRunResult": "推論の結果と経過時間" }
}
*/
[[nodiscard]] AICreatorRunResult run_creator_inference(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::uint64_t seed);

/*
{
  "責務": { "benchmark_creator_ai": "同じ局面で AI の推論時間を繰り返し計る。実体は 1 つを使い回す（#444）" },
  "引数": {
    "package": "読み込み済みの AI package",
    "position": "計る局面",
    "iterations": "繰り返し数。0 は不可",
    "seed": "実体に渡す seed"
  },
  "戻り値": { "AIBenchmarkResult": "平均・最小・最大の経過時間" }
}
*/
[[nodiscard]] AIBenchmarkResult benchmark_creator_ai(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::size_t iterations,
    std::uint64_t seed);

/*
{
  "責務": { "compare_creator_ais": "複数の package に同じ局面を推論させて比べる（#444）" },
  "処理": ["i 番目の package には base_seed + i を seed として渡す。従来の CLI と同じ"],
  "引数": {
    "packages": "読み込み済みの AI package 一覧",
    "position": "比べる局面",
    "base_seed": "先頭の package の seed"
  },
  "戻り値": { "vector<AICreatorRunResult>": "package の順の結果" }
}
*/
[[nodiscard]] std::vector<AICreatorRunResult> compare_creator_ais(
    const std::vector<LoadedAIPackage>& packages,
    const CreatorPosition& position,
    std::uint64_t base_seed);

/*
{
  "責務": { "run_batch_analysis": "複数の局面を 1 つの対局の実体で順に推論する（#444）" },
  "処理": ["局面をまたいで実体を共有する。記憶を持つ AI は前の局面の影響を受けるため、実体は 1 回だけ作る"],
  "引数": {
    "package": "読み込み済みの AI package",
    "position_paths": "局面ファイルのパス一覧",
    "seed": "実体に渡す seed"
  },
  "戻り値": { "vector<BatchAnalysisItem>": "局面ごとの結果" }
}
*/
[[nodiscard]] std::vector<BatchAnalysisItem> run_batch_analysis(
    const LoadedAIPackage& package,
    const std::vector<std::string>& position_paths,
    std::uint64_t seed);

}  // namespace kadoka::othello
