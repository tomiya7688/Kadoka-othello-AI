#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/json_escape.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <charconv>
#include <iomanip>
#include <map>
#include <limits>
#include <optional>
#include <ostream>
#include <set>
#include <sstream>
#include <system_error>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "kadoka_othello/engine_pool.hpp"
#include "kadoka_othello/exact_handoff.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/hard_negative.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/relabel_checkpoint_file.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/teacher_label.hpp"

#include "kadoka_othello/relabel_internal.hpp"

namespace kadoka::othello {
namespace relabel_internal {

struct ExactSearchContext {
    std::uint64_t max_nodes{};
    std::uint64_t nodes{};
    std::chrono::steady_clock::time_point deadline;
    bool exhausted{false};
};

bool exact_budget_available(
    ExactSearchContext& context) {
    if (context.nodes >= context.max_nodes) {
        context.exhausted = true;
        return false;
    }
    if (std::chrono::steady_clock::now() >=
        context.deadline) {
        context.exhausted = true;
        return false;
    }
    return true;
}

int terminal_disc_difference(
    const Board& board,
    Player perspective) {
    return static_cast<int>(
               board.count(to_cell(perspective))) -
        static_cast<int>(
            board.count(to_cell(opponent(perspective))));
}

std::optional<int> exact_search(
    const Board& board,
    Player side_to_move,
    Player perspective,
    bool previous_pass,
    int alpha,
    int beta,
    ExactSearchContext& context) {
    if (!exact_budget_available(context)) {
        return std::nullopt;
    }
    ++context.nodes;

    const auto legal =
        rules::legal_moves(board, side_to_move);
    if (legal.empty()) {
        if (previous_pass ||
            !rules::has_legal_move(
                board,
                opponent(side_to_move))) {
            return terminal_disc_difference(
                board,
                perspective);
        }
        return exact_search(
            board,
            opponent(side_to_move),
            perspective,
            true,
            alpha,
            beta,
            context);
    }

    const bool maximizing =
        side_to_move == perspective;
    int best = maximizing
        ? std::numeric_limits<int>::min()
        : std::numeric_limits<int>::max();

    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(
                child,
                move,
                side_to_move)) {
            throw std::logic_error(
                "exact solver received illegal generated move");
        }

        const auto child_value = exact_search(
            child,
            opponent(side_to_move),
            perspective,
            false,
            alpha,
            beta,
            context);
        if (!child_value) return std::nullopt;

        if (maximizing) {
            best = std::max(best, *child_value);
            alpha = std::max(alpha, best);
        } else {
            best = std::min(best, *child_value);
            beta = std::min(beta, best);
        }
        if (beta <= alpha) break;
    }
    return best;
}

/*
{
  "責務": { "count_odd_empty_regions": "空きマスの4近傍の連結領域のうち、マス数が奇数の領域の数を数える（#207）" },
  "処理": [
    "盤面のサイズに依らず、空きマスだけを見て4近傍で塊を作る（石の色は見ない）",
    "塊のマス数が奇数なら数える"
  ],
  "引数": { "board": "数える盤面" },
  "戻り値": { "size_t": "奇数の空き領域の数" },
  "副作用": "なし",
  "補足": ["empty_region.hpp の分解は 8x8 専用のため、6x6・10x10 でも使えるようにこの関数で数える"]
}
*/
std::size_t count_odd_empty_regions(const Board& board) {
    const std::size_t side = board.size();
    std::vector<bool> visited(side * side, false);
    std::size_t odd_regions = 0;
    for (std::size_t row = 0; row < side; ++row) {
        for (std::size_t col = 0; col < side; ++col) {
            const std::size_t start = row * side + col;
            if (visited[start] ||
                board.at(Position{row, col}) != Cell::Empty) {
                continue;
            }
            // 深さ優先で4近傍の空きマスをたどり、塊のマス数を数える
            std::size_t size = 0;
            std::vector<Position> stack{Position{row, col}};
            visited[start] = true;
            while (!stack.empty()) {
                const Position current = stack.back();
                stack.pop_back();
                ++size;
                const std::array<std::pair<int, int>, 4> steps{{
                    {-1, 0}, {1, 0}, {0, -1}, {0, 1},
                }};
                for (const auto& [dr, dc] : steps) {
                    const long long nr = static_cast<long long>(current.row) + dr;
                    const long long nc = static_cast<long long>(current.col) + dc;
                    if (nr < 0 || nc < 0 ||
                        nr >= static_cast<long long>(side) ||
                        nc >= static_cast<long long>(side)) {
                        continue;
                    }
                    const Position next{
                        static_cast<std::size_t>(nr),
                        static_cast<std::size_t>(nc)};
                    const std::size_t index = next.row * side + next.col;
                    if (visited[index] ||
                        board.at(next) != Cell::Empty) {
                        continue;
                    }
                    visited[index] = true;
                    stack.push_back(next);
                }
            }
            if (size % 2 == 1) {
                ++odd_regions;
            }
        }
    }
    return odd_regions;
}

RelabelExactResult run_exact_relabel(
    const CoreState& state,
    const std::vector<Position>& legal_moves,
    std::uint64_t max_nodes,
    std::chrono::steady_clock::time_point deadline) {
    RelabelExactResult result;
    result.attempted = true;
    if (max_nodes == 0) {
        result.budget_exhausted = true;
        return result;
    }

    Board board = board_from_core_state(state);
    ExactSearchContext context{
        max_nodes,
        0,
        deadline,
        false,
    };

    if (legal_moves.empty()) {
        const auto value = exact_search(
            board,
            state.side_to_move,
            state.side_to_move,
            false,
            std::numeric_limits<int>::min() / 2,
            std::numeric_limits<int>::max() / 2,
            context);
        result.nodes = context.nodes;
        result.budget_exhausted = context.exhausted;
        if (value) {
            result.completed = true;
            result.final_disc_difference = *value;
        }
        return result;
    }

    bool complete = true;
    int best_value =
        std::numeric_limits<int>::min();
    std::optional<Position> best_move;

    for (const Position move : legal_moves) {
        if (!exact_budget_available(context)) {
            complete = false;
            break;
        }

        Board child = board;
        if (!rules::apply_move(
                child,
                move,
                state.side_to_move)) {
            throw std::logic_error(
                "exact solver candidate became illegal");
        }

        const auto value = exact_search(
            child,
            opponent(state.side_to_move),
            state.side_to_move,
            false,
            std::numeric_limits<int>::min() / 2,
            std::numeric_limits<int>::max() / 2,
            context);
        if (!value) {
            complete = false;
            break;
        }

        RelabelCandidateEvaluation candidate;
        candidate.move = move;
        candidate.value = exact_score(
            static_cast<double>(*value));
        candidate.exact = true;
        result.candidates.push_back(
            std::move(candidate));

        if (!best_move || *value > best_value) {
            best_value = *value;
            best_move = move;
        }
    }

    result.nodes = context.nodes;
    result.budget_exhausted =
        context.exhausted || !complete;
    result.completed =
        complete &&
        result.candidates.size() ==
            legal_moves.size();
    if (result.completed && best_move) {
        result.selected_move = best_move;
        result.final_disc_difference = best_value;
    }
    return result;
}


}  // namespace relabel_internal

}  // namespace kadoka::othello
