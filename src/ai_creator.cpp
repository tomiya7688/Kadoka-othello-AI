#include "kadoka_othello/ai_creator.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>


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

/*
{
  "責務": { "load_creator_position": "局面ファイルを読んで CreatorPosition を作る（#150）" },
  "処理": ["ファイル全体を読み、parse_creator_position_text に渡す"],
  "引数": { "path": "局面ファイルのパス" },
  "戻り値": { "CreatorPosition": "読み込んだ局面" },
  "例外": "ファイルが開けない時は runtime_error。形式が不正な時は parse_creator_position_text と同じ",
  "副作用": "ファイルを読む"
}
*/
CreatorPosition load_creator_position(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("failed to open position file: " + path);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return parse_creator_position_text(buffer.str());
}

/*
{
  "責務": { "parse_creator_position_text": "局面の文字列を CreatorPosition にする。canonical な CoreState JSON を正本とする（#150）" },
  "処理": [
    "先頭の空白を除いた最初の文字が '{' なら canonical JSON として parse_core_state_json で読む",
    "それ以外は legacy の import adapter で読む"
  ],
  "引数": { "text": "局面の文字列" },
  "戻り値": { "CreatorPosition": "読み込んだ局面" },
  "例外": "空の入力や形式が不正な時は invalid_argument",
  "副作用": "なし"
}
*/
CreatorPosition parse_creator_position_text(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) throw std::invalid_argument("position text is empty");
    if (text[first] == '{') {
        return creator_position_from_core_state(parse_core_state_json(text));
    }
    return import_legacy_position_text(text);
}

/*
{
  "責務": { "import_legacy_position_text": "旧い text 形式を CoreState に正規化して局面にする（import adapter・#150）" },
  "処理": [
    "header の size・player・ply を読む。size は 4 以上の偶数",
    "盤面の行を読み、セルを Cell に変換して Board を作る",
    "Board から make_core_state で CoreState を作り、creator_position_from_core_state へ渡す"
  ],
  "引数": { "text": "legacy text の局面" },
  "戻り値": { "CreatorPosition": "読み込んだ局面。ply は header の値" },
  "例外": "header・盤面の行の長さ・セルの文字が不正な時は invalid_argument",
  "副作用": "なし"
}
*/
CreatorPosition import_legacy_position_text(std::string_view text) {
    std::istringstream input{std::string(text)};
    std::size_t size = 0;
    std::string player_text;
    std::size_t ply = 0;
    input >> size >> player_text >> ply;
    if (!input || size < 4 || size % 2 != 0) throw std::invalid_argument("invalid position header");

    const Player player = parse_player(player_text);
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        std::string line;
        input >> line;
        if (line.size() != size) throw std::invalid_argument("invalid board row length");
        for (std::size_t col = 0; col < size; ++col) {
            board.set({row, col}, parse_cell(line[col]));
        }
    }

    CoreStateView view;
    view.board = &board;
    view.side_to_move = player;
    return creator_position_from_core_state(make_core_state(view), ply);
}

/*
{
  "責務": { "creator_position_from_core_state": "CoreState から CreatorPosition を作る（#150）" },
  "処理": ["盤面は board_from_core_state、手番・規則・時間は CoreState からそのまま写す"],
  "引数": { "state": "正規化済みの CoreState", "ply": "手数" },
  "戻り値": { "CreatorPosition": "解析用の局面" },
  "例外": "盤面が不正な時は board_from_core_state と同じ例外",
  "副作用": "なし"
}
*/
CreatorPosition creator_position_from_core_state(const CoreState& state, std::size_t ply) {
    CreatorPosition position(state.board_size);
    position.board = board_from_core_state(state);
    position.player = state.side_to_move;
    position.ply = ply;
    position.rules = state.rules;
    position.time = state.time;
    return position;
}

/*
{
  "責務": { "creator_position_from_board_state": "BoardState から局面を作る（#150）" },
  "処理": ["record の CoreState と ply を creator_position_from_core_state へ渡す"],
  "引数": { "record": "Game Record v1 の BoardState" },
  "戻り値": { "CreatorPosition": "局面" },
  "副作用": "なし"
}
*/
CreatorPosition creator_position_from_board_state(const BoardStateRecord& record) {
    return creator_position_from_core_state(record.state, record.ply);
}

/*
{
  "責務": { "core_state_from_creator_position": "CreatorPosition を CoreState にする（#150）" },
  "処理": ["盤面・手番・時間・規則を CoreStateView にまとめて make_core_state で作る"],
  "引数": { "position": "変換する局面" },
  "戻り値": { "CoreState": "CoreState" },
  "副作用": "なし"
}
*/
CoreState core_state_from_creator_position(const CreatorPosition& position) {
    CoreStateView view;
    view.board = &position.board;
    view.side_to_move = position.player;
    view.time = position.time;
    view.rules = position.rules;
    return make_core_state(view);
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
    const AIInput input{&position.board, position.player, position.time, position.rules};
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
    const AIInput input{&position.board, position.player, position.time, position.rules};
    double total = 0.0;
    double minimum = std::numeric_limits<double>::max();
    double maximum = 0.0;
    for (std::size_t i = 0; i < iterations; ++i) {
        // 反復ごとに新しい実体で計る（cold）。前の反復の記憶や乱数の進みを持ち越さない
        // 実体の作成時間は計測に含めない
        const auto engine = package.create_match_instance(MatchAIContext{"", package.manifest.id, seed});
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
    // 独立局面の解析として扱う。局面ごとに新しい実体を作り、全局面へ同じ seed を渡す
    // 単体解析 run_creator_inference と同じ結果になり、局面の並び順にも依存しない
    for (const auto& path : position_paths) {
        CreatorPosition position = load_creator_position(path);
        AICreatorRunResult result = run_creator_inference(package, position, seed);
        items.emplace_back(path, std::move(position), std::move(result));
    }
    return items;
}

}  // namespace kadoka::othello
