#include "kadoka_othello/ai.hpp"

#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <stdexcept>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {
namespace {

// 符号・空白・接頭辞を許さず、桁の並びだけを受理する（stoull は "-1" を折り返すため使わない）
std::uint64_t parse_u64_metric(
    std::string_view key,
    std::string_view value) {
    std::uint64_t parsed = 0;
    const char* first = value.data();
    const char* last = value.data() + value.size();
    const auto result = std::from_chars(first, last, parsed, 10);
    if (value.empty() || result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) +
            " must be an unsigned integer");
    }
    return parsed;
}

// 有限の数だけを受理する（nan・inf は計測値として扱わない）
double parse_double_metric(
    std::string_view key,
    std::string_view value) {
    std::size_t consumed = 0;
    double parsed = 0.0;
    try {
        parsed = std::stod(std::string(value), &consumed);
    } catch (const std::logic_error&) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) +
            " must be numeric");
    }
    if (consumed != value.size() || !std::isfinite(parsed)) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) +
            " must be a finite number");
    }
    return parsed;
}

}  // namespace

void apply_standard_ai_metric(
    AIOutput& output,
    std::string_view key,
    std::string_view value) {
    if (key == "nodes") {
        output.metrics.nodes = parse_u64_metric(key, value);
    } else if (key == "simulations") {
        output.metrics.simulations = parse_u64_metric(key, value);
    } else if (key == "depth") {
        const std::uint64_t depth = parse_u64_metric(key, value);
        if (depth > std::numeric_limits<std::size_t>::max()) {
            throw std::out_of_range("AI metric depth is too large");
        }
        output.metrics.depth = static_cast<std::size_t>(depth);
    } else if (key == "search_effort") {
        const double effort = parse_double_metric(key, value);
        if (effort < 0.0) {
            throw std::invalid_argument("AI metric search_effort must not be negative");
        }
        output.metrics.search_effort = effort;
    }
}

AIInspection IAIEngine::inspect(const AIInput& input) {
    AIInspection inspection;
    inspection.output = think(input);
    return inspection;
}

void IAIEngine::start_game(const MatchAIContext& context) {
    // 既定の実体は対局の状態を持たないので、開始の通知は何もしない
    static_cast<void>(context);
}

void IAIEngine::end_game() {
    // 既定の実体は対局の終わりに解放する資源を持たない
}

RandomAI::RandomAI(std::uint64_t seed)
    : rng_(seed == 0 ? std::random_device{}() : seed) {}

std::string RandomAI::id() const {
    return "kadoka.random";
}

AIOutput RandomAI::think(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("RandomAI requires board input");
    }
    const std::vector<Position> legal_moves =
        rules::legal_moves(*input.board, input.side_to_move);
    if (legal_moves.empty()) {
        throw std::invalid_argument("RandomAI requires at least one legal move");
    }

    std::uniform_int_distribution<std::size_t> pick(0, legal_moves.size() - 1);
    return AIOutput{legal_moves[pick(rng_)]};
}

AIInspection RandomAI::inspect(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("RandomAI requires board input");
    }
    const std::vector<Position> legal_moves =
        rules::legal_moves(*input.board, input.side_to_move);
    if (legal_moves.empty()) {
        throw std::invalid_argument("RandomAI requires at least one legal move");
    }

    std::uniform_int_distribution<std::size_t> pick(0, legal_moves.size() - 1);
    AIInspection inspection;
    inspection.output = AIOutput{legal_moves[pick(rng_)]};
    inspection.diagnostics.push_back({"engine", id()});
    inspection.diagnostics.push_back({"strategy", "uniform_random_legal_move"});
    inspection.diagnostics.push_back({"legal_move_count", std::to_string(legal_moves.size())});
    const double policy = 1.0 / static_cast<double>(legal_moves.size());
    for (const Position move : legal_moves) {
        inspection.candidates.push_back({move, 0.0, policy});
    }
    return inspection;
}

AIOutput invoke_ai(
    AIPackage package,
    const AIInput& input) {
    if (package.engine == nullptr) {
        throw std::invalid_argument("AI package requires engine");
    }
    return package.engine->think(input);
}

AIInspection inspect_ai(
    AIPackage package,
    const AIInput& input) {
    if (package.engine == nullptr) {
        throw std::invalid_argument("AI package requires engine");
    }
    return package.engine->inspect(input);
}

}  // namespace kadoka::othello
