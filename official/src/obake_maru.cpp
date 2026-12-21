#include "kadoka_othello/obake_maru.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::othello {
namespace {

constexpr std::array<std::pair<int, int>, 8> kDirections{{
    {-1, -1}, {-1, 0}, {-1, 1},
    {0, -1},           {0, 1},
    {1, -1},  {1, 0},  {1, 1},
}};

bool in_bounds(const Board& board, int row, int col) noexcept {
    return row >= 0 && col >= 0 &&
           row < static_cast<int>(board.size()) &&
           col < static_cast<int>(board.size());
}

double read_number(const std::string& text, const std::string& key, double fallback) {
    const std::string token = "\"" + key + "\"";
    const std::size_t key_pos = text.find(token);
    if (key_pos == std::string::npos) return fallback;
    const std::size_t colon = text.find(':', key_pos + token.size());
    if (colon == std::string::npos) return fallback;
    std::size_t start = colon + 1;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    std::size_t end = start;
    while (end < text.size() &&
           (std::isdigit(static_cast<unsigned char>(text[end])) ||
            text[end] == '-' || text[end] == '+' || text[end] == '.' ||
            text[end] == 'e' || text[end] == 'E')) ++end;
    return end == start ? fallback : std::stod(text.substr(start, end - start));
}

}  // namespace

ObakeMaruAI::ObakeMaruAI(
    std::uint64_t seed,
    ObakeMaruConfig config)
    : config_(config),
      rng_(seed == 0 ? std::random_device{}() : seed) {
    config_.randomizer_temperature = std::max(config_.randomizer_temperature, 0.05);
    config_.exploration_floor = std::max(config_.exploration_floor, 0.0);
}

std::string ObakeMaruAI::id() const {
    return "kadoka.obake_maru";
}

AIOutput ObakeMaruAI::think(const AIInput& input) {
    if (input.board == nullptr) throw std::invalid_argument("ObakeMaruAI requires board input");

    const std::uint64_t hash = hash_board(*input.board);
    infer_last_result(hash);

    std::array<Candidate, 100> candidates{};
    const std::size_t count = collect_candidates(*input.board, candidates);
    if (count == 0) throw std::runtime_error("ObakeMaruAI found no empty square");

    const Position move = choose(candidates, count);
    remember(move, hash);
    return AIOutput{move};
}

AIInspection ObakeMaruAI::inspect(const AIInput& input) {
    if (input.board == nullptr) throw std::invalid_argument("ObakeMaruAI requires board input");

    const std::uint64_t hash = hash_board(*input.board);
    infer_last_result(hash);

    std::array<Candidate, 100> candidates{};
    const std::size_t count = collect_candidates(*input.board, candidates);
    if (count == 0) throw std::runtime_error("ObakeMaruAI found no empty square");

    double total = 0.0;
    for (std::size_t i = 0; i < count; ++i) total += candidates[i].weight;

    const Position move = choose(candidates, count);
    // remember の前に、今回の reject 推定を退避する（remember は推定を次の手のために消す）
    const bool rejected_this_turn = last_rejected_;
    remember(move, hash);

    AIInspection inspection;
    inspection.output = AIOutput{move};
    inspection.candidates.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        AICandidate candidate{
            candidates[i].move,
            candidates[i].score,
            total > 0.0 ? candidates[i].weight / total : 0.0,
        };
        // 局所評価は占有と色の混在だけで決まり、手番に依存しない（色対称）。符号の基準は持たない（doc/ai-protocol.md の producer 表）
        candidate.value_semantic = ScoreSemantic::Heuristic;
        candidate.value_perspective = ScorePerspective::None;
        inspection.candidates.push_back(candidate);
    }
    inspection.diagnostics.push_back({"engine", id()});
    inspection.diagnostics.push_back({"strategy", "simple_local_interest_plus_high_randomness"});
    inspection.diagnostics.push_back({"legal_moves_used", "false"});
    inspection.diagnostics.push_back({"memory_depth", "1"});
    inspection.diagnostics.push_back({"last_rejected", rejected_this_turn ? "true" : "false"});
    inspection.diagnostics.push_back({"attempt_count", std::to_string(telemetry_.attempts)});
    inspection.diagnostics.push_back({"rejected_count", std::to_string(telemetry_.rejected)});
    inspection.diagnostics.push_back({"rejected_retry_count", std::to_string(telemetry_.rejected_retry_count)});
    inspection.diagnostics.push_back({"distinct_squares", std::to_string(telemetry_.distinct_squares)});
    inspection.diagnostics.push_back({"diversity", std::to_string(telemetry_.diversity)});
    inspection.diagnostics.push_back({"role", "weak_character"});
    return inspection;
}

std::size_t ObakeMaruAI::collect_candidates(
    const Board& board,
    std::array<Candidate, 100>& candidates) const {
    if (board.size() * board.size() > candidates.size()) {
        throw std::invalid_argument("ObakeMaruAI supports boards up to 10x10");
    }

    std::size_t count = 0;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position move{row, col};
            if (board.at(move) != Cell::Empty) continue;
            const double score = evaluate_position(board, move);
            candidates[count++] = Candidate{move, score, to_weight(score, move)};
        }
    }
    return count;
}

double ObakeMaruAI::evaluate_position(const Board& board, Position move) const {
    int occupied = 0;
    int black = 0;
    int white = 0;

    for (const auto [dr, dc] : kDirections) {
        const int row = static_cast<int>(move.row) + dr;
        const int col = static_cast<int>(move.col) + dc;
        if (!in_bounds(board, row, col)) continue;
        const Cell cell = board.at({static_cast<std::size_t>(row), static_cast<std::size_t>(col)});
        if (cell == Cell::Black) { ++occupied; ++black; }
        if (cell == Cell::White) { ++occupied; ++white; }
    }

    double score = static_cast<double>(occupied) * config_.occupied_neighbor_weight;
    score += static_cast<double>(occupied * occupied) * config_.local_cluster_weight * 0.1;
    if (black > 0 && white > 0) score += config_.mixed_color_weight;

    const double center = (static_cast<double>(board.size()) - 1.0) * 0.5;
    const double distance =
        std::abs(static_cast<double>(move.row) - center) +
        std::abs(static_cast<double>(move.col) - center);
    score += std::max(0.0, center * 2.0 - distance) * config_.center_bias_weight;
    return score;
}

double ObakeMaruAI::to_weight(double score, Position move) const noexcept {
    const double scaled = std::clamp(score / config_.randomizer_temperature, -10.0, 10.0);
    double weight = std::exp(scaled) + config_.exploration_floor;
    if (has_memory_ && last_rejected_ && last_move_ == move) {
        weight *= config_.rejected_retry_penalty;
    }
    return std::max(weight, 0.000001);
}

std::uint64_t ObakeMaruAI::hash_board(const Board& board) const noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    hash ^= static_cast<std::uint64_t>(board.size());
    hash *= 1099511628211ULL;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            hash ^= static_cast<std::uint64_t>(board.at({row, col})) + 1ULL;
            hash *= 1099511628211ULL;
        }
    }
    return hash;
}

void ObakeMaruAI::infer_last_result(std::uint64_t current_hash) noexcept {
    if (!has_memory_) return;
    last_rejected_ = last_board_hash_ == current_hash;
}

/*
{
  "責務": { "choose": "候補の重みに比例した確率で一手を選ぶ" },
  "処理": [
    "重みの合計を求める",
    "mt19937_64 の出力の上位 53bit を 2^-53 倍して [0, 1) の一様な値を作り、合計を掛けて区間の位置にする",
    "候補を順に引いていき、位置が 0 以下になった候補を返す"
  ],
  "引数": {
    "candidates": "候補の手と重み（先頭 count 個を使う）",
    "count": "使う候補の数"
  },
  "戻り値": { "Position": "選ばれた手。位置が浮動小数の誤差で残った時は最後の候補" },
  "副作用": "rng_ の状態を一つ進める",
  "補足": [
    "std::uniform_real_distribution は処理系で結果が違うため使わない（Windows と POSIX で League の対局が食い違う）",
    "Linux の regression_10x10 の obake fixture は、この式に変えても一致したまま（再生成していない）"
  ]
}
*/
Position ObakeMaruAI::choose(
    const std::array<Candidate, 100>& candidates,
    std::size_t count) {
    double total = 0.0;
    for (std::size_t i = 0; i < count; ++i) total += candidates[i].weight;

    // 2^-53。53bit の整数を [0, 1) の double に変える係数（処理系に依らず同じ値になる）
    constexpr double kUnitScale = 1.0 / 9007199254740992.0;
    const double unit = static_cast<double>(rng_() >> 11) * kUnitScale;
    double cursor = unit * total;
    for (std::size_t i = 0; i < count; ++i) {
        cursor -= candidates[i].weight;
        if (cursor <= 0.0) return candidates[i].move;
    }
    return candidates[count - 1].move;
}

ObakeMaruTelemetry ObakeMaruAI::telemetry() const noexcept {
    return telemetry_;
}

void ObakeMaruAI::remember(Position move, std::uint64_t board_hash) noexcept {
    // 計測は記録の前の reject 推定で数える（remember の後では推定が消えている）
    ++telemetry_.attempts;
    if (has_memory_ && last_rejected_) {
        ++telemetry_.rejected;
        if (last_move_ == move) ++telemetry_.rejected_retry_count;
    }
    const std::size_t index = move.row * 10 + move.col;
    if (index < chosen_squares_.size() && !chosen_squares_[index]) {
        chosen_squares_[index] = true;
        ++telemetry_.distinct_squares;
    }
    telemetry_.diversity = telemetry_.attempts == 0
        ? 0.0
        : static_cast<double>(telemetry_.distinct_squares) / static_cast<double>(telemetry_.attempts);

    last_move_ = move;
    last_board_hash_ = board_hash;
    has_memory_ = true;
    last_rejected_ = false;
}

ObakeMaruConfig load_obake_maru_config(const std::string& path) {
    if (path.empty()) return {};
    std::ifstream input(path);
    if (!input) throw std::runtime_error("failed to open Obake Maru model config: " + path);

    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();

    ObakeMaruConfig config;
    config.occupied_neighbor_weight = read_number(text, "occupied_neighbor_weight", config.occupied_neighbor_weight);
    config.local_cluster_weight = read_number(text, "local_cluster_weight", config.local_cluster_weight);
    config.mixed_color_weight = read_number(text, "mixed_color_weight", config.mixed_color_weight);
    config.center_bias_weight = read_number(text, "center_bias_weight", config.center_bias_weight);
    config.exploration_floor = read_number(text, "exploration_floor", config.exploration_floor);
    config.randomizer_temperature = read_number(text, "randomizer_temperature", config.randomizer_temperature);
    config.rejected_retry_penalty = read_number(text, "rejected_retry_penalty", config.rejected_retry_penalty);
    return config;
}

}  // namespace kadoka::othello
