#include "kadoka_othello/ai_creator.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>


namespace kadoka::othello {
namespace {

Player parse_player(const std::string& value) {
    if (value == "black" || value == "Black" || value == "B") return Player::Black;
    if (value == "white" || value == "White" || value == "W") return Player::White;
    throw std::invalid_argument("player must be black or white");
}

Cell parse_cell(char value) {
    if (value == '.' || value == '0') return Cell::Empty;
    if (value == 'B' || value == 'b' || value == '1') return Cell::Black;
    if (value == 'W' || value == 'w' || value == '2') return Cell::White;
    throw std::invalid_argument("unsupported board cell character");
}

}  // namespace

CreatorPosition load_creator_position(const std::string& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("failed to open position file: " + path);

    std::size_t size = 0;
    std::string player_text;
    std::size_t ply = 0;
    input >> size >> player_text >> ply;
    if (!input || size < 4 || size % 2 != 0) throw std::runtime_error("invalid position header");

    CreatorPosition position(size);
    position.player = parse_player(player_text);
    position.ply = ply;

    for (std::size_t row = 0; row < size; ++row) {
        std::string line;
        input >> line;
        if (line.size() != size) throw std::runtime_error("invalid board row length");
        for (std::size_t col = 0; col < size; ++col) {
            position.board.set({row, col}, parse_cell(line[col]));
        }
    }
    return position;
}

std::vector<std::string> load_position_list(const std::string& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("failed to open position list: " + path);
    std::vector<std::string> paths;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty() || line[0] == '#') continue;
        paths.push_back(line);
    }
    return paths;
}

namespace {

/*
{
  "責務": { "infer_with_engine": "与えられた実体で 1 局面を推論し、経過時間と一緒に返す（#444）" },
  "引数": {
    "engine": "推論に使う実体。呼び出し側が対局の単位で管理する",
    "model_id": "結果に記録する AI の識別子",
    "position": "推論する局面"
  },
  "戻り値": { "AICreatorRunResult": "推論の結果と経過時間" }
}
*/
AICreatorRunResult infer_with_engine(
    IAIEngine& engine,
    const std::string& model_id,
    const CreatorPosition& position) {
    const AIInput input{&position.board, position.player, {}, position.rules};
    const auto start = std::chrono::steady_clock::now();
    AIInspection inspection = inspect_ai(AIPackage{&engine}, input);
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_us = std::chrono::duration<double, std::micro>(end - start).count();
    return AICreatorRunResult{model_id, std::move(inspection), elapsed_us};
}

}  // namespace

AICreatorRunResult run_creator_inference(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::uint64_t seed) {
    // 1 回の推論は 1 つの実体で行う
    const auto engine = package.create_match_instance(MatchAIContext{"", package.manifest.id, seed});
    return infer_with_engine(*engine, package.manifest.id, position);
}

AIBenchmarkResult benchmark_creator_ai(
    const LoadedAIPackage& package,
    const CreatorPosition& position,
    std::size_t iterations,
    std::uint64_t seed) {
    if (iterations == 0) throw std::invalid_argument("benchmark iterations must be greater than zero");
    // 計測中は同じ実体を使い回す。実体の作成時間は計測に含めない
    const auto engine = package.create_match_instance(MatchAIContext{"", package.manifest.id, seed});
    const AIInput input{&position.board, position.player, {}, position.rules};
    double total = 0.0;
    double minimum = std::numeric_limits<double>::max();
    double maximum = 0.0;
    for (std::size_t i = 0; i < iterations; ++i) {
        const auto start = std::chrono::steady_clock::now();
        static_cast<void>(inspect_ai(AIPackage{engine.get()}, input));
        const auto end = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double, std::micro>(end - start).count();
        total += elapsed;
        minimum = std::min(minimum, elapsed);
        maximum = std::max(maximum, elapsed);
    }
    return AIBenchmarkResult{package.manifest.id, iterations, total,
        total / static_cast<double>(iterations), minimum, maximum};
}

std::vector<AICreatorRunResult> compare_creator_ais(
    const std::vector<LoadedAIPackage>& packages,
    const CreatorPosition& position,
    std::uint64_t base_seed) {
    std::vector<AICreatorRunResult> results;
    results.reserve(packages.size());
    for (std::size_t i = 0; i < packages.size(); ++i) {
        results.push_back(run_creator_inference(packages[i], position, base_seed + i));
    }
    return results;
}

std::vector<BatchAnalysisItem> run_batch_analysis(
    const LoadedAIPackage& package,
    const std::vector<std::string>& position_paths,
    std::uint64_t seed) {
    std::vector<BatchAnalysisItem> items;
    items.reserve(position_paths.size());
    // バッチは 1 つの対局として扱い、局面をまたいで同じ実体を使う
    const auto engine = package.create_match_instance(MatchAIContext{"", package.manifest.id, seed});
    for (const auto& path : position_paths) {
        CreatorPosition position = load_creator_position(path);
        AICreatorRunResult result = infer_with_engine(*engine, package.manifest.id, position);
        items.emplace_back(path, std::move(position), std::move(result));
    }
    return items;
}

}  // namespace kadoka::othello
