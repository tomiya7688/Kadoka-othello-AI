#include "kadoka_othello/mobility_features.hpp"

#include <cstddef>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::mobility {

namespace {

/*
{
  "責務": { "count_empty_adjacent_to": "指定した色の石に 8 近傍で接する空きマスの unique 数を数える" },
  "処理": "盤面の各空きマスについて、8 近傍に target の色の石が 1 つでもあれば 1 と数える。同じマスは 1 回だけ数える",
  "引数": {
    "board": "数える盤面",
    "target": "接する相手の石の色（Black または White）"
  },
  "戻り値": "条件を満たす空きマスの数",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::size_t count_empty_adjacent_to(const Board& board, Cell target) {
    const auto size = static_cast<long long>(board.size());
    std::size_t count = 0;
    for (long long row = 0; row < size; ++row) {
        for (long long col = 0; col < size; ++col) {
            const Position position{static_cast<std::size_t>(row), static_cast<std::size_t>(col)};
            if (board.at(position) != Cell::Empty) {
                continue;
            }
            bool touches = false;
            for (long long dr = -1; dr <= 1 && !touches; ++dr) {
                for (long long dc = -1; dc <= 1 && !touches; ++dc) {
                    if (dr == 0 && dc == 0) {
                        continue;
                    }
                    const long long nr = row + dr;
                    const long long nc = col + dc;
                    if (nr < 0 || nc < 0 || nr >= size || nc >= size) {
                        continue;
                    }
                    const Position neighbor{static_cast<std::size_t>(nr), static_cast<std::size_t>(nc)};
                    if (board.at(neighbor) == target) {
                        touches = true;
                    }
                }
            }
            if (touches) {
                ++count;
            }
        }
    }
    return count;
}

/*
{
  "責務": { "signed_difference": "2 つの非負の数の差を符号付きで返す" },
  "処理": "lhs - rhs を long long で計算する（size_t の減算の桁あふれを避ける）",
  "引数": {
    "lhs": "被減数",
    "rhs": "減数"
  },
  "戻り値": "lhs - rhs",
  "副作用": "なし",
  "エラー": "なし"
}
*/
long long signed_difference(std::size_t lhs, std::size_t rhs) {
    return static_cast<long long>(lhs) - static_cast<long long>(rhs);
}

/*
{
  "責務": { "normalize": "raw 値を盤面のマス数で割り、盤面サイズによらない尺度にする" },
  "処理": "value を area で割る。area は 0 にならない（Board は 4 以上）",
  "引数": {
    "value": "raw 値",
    "area": "盤面のマス数"
  },
  "戻り値": "value / area",
  "副作用": "なし",
  "エラー": "area が 0 の時は 0 を返す（防御的な扱い）"
}
*/
double normalize(double value, std::size_t area) {
    if (area == 0) {
        return 0.0;
    }
    return value / static_cast<double>(area);
}

}  // namespace

PositionMobility position_mobility(const Board& board, Player side_to_move) {
    // 相手の色と、手番側・相手の石の色を揃えて数える。
    const Player opp = opponent(side_to_move);
    const Cell own_cell = to_cell(side_to_move);
    const Cell opp_cell = to_cell(opp);

    PositionMobility result;
    result.board_area = board.size() * board.size();
    result.own_mobility = rules::legal_moves(board, side_to_move).size();
    result.opp_mobility = rules::legal_moves(board, opp).size();
    result.mobility_diff = signed_difference(result.own_mobility, result.opp_mobility);
    result.own_mobility_normalized = normalize(static_cast<double>(result.own_mobility), result.board_area);
    result.opp_mobility_normalized = normalize(static_cast<double>(result.opp_mobility), result.board_area);
    result.mobility_diff_normalized = normalize(static_cast<double>(result.mobility_diff), result.board_area);

    // 手番側の潜在 mobility は相手の石に接する空き、相手の潜在は手番側の石に接する空き。
    result.own_potential = count_empty_adjacent_to(board, opp_cell);
    result.opp_potential = count_empty_adjacent_to(board, own_cell);
    result.potential_diff = signed_difference(result.own_potential, result.opp_potential);
    result.potential_diff_normalized = normalize(static_cast<double>(result.potential_diff), result.board_area);

    result.own_pass_risk = result.own_mobility == 0;
    result.opp_pass_risk = result.opp_mobility == 0;
    return result;
}

MoveMobility move_mobility(const Board& board, Player side_to_move, Position move) {
    if (!board.in_bounds(move)) {
        throw std::invalid_argument("候補手が盤面の外にあります");
    }
    if (!rules::is_legal_move(board, move, side_to_move)) {
        throw std::invalid_argument("候補手が合法手ではありません");
    }

    const Player opp = opponent(side_to_move);
    const std::size_t area = board.size() * board.size();

    // 候補手は board の copy に適用し、呼び出し元の盤面は変えない。
    Board after = board;
    const std::size_t flipped = rules::flips_for_move(board, move, side_to_move).size();
    if (!rules::apply_move(after, move, side_to_move)) {
        throw std::invalid_argument("候補手を適用できませんでした");
    }

    MoveMobility result;
    result.move = move;
    result.flipped_count = flipped;
    result.opp_mobility_after = rules::legal_moves(after, opp).size();
    result.opp_mobility_after_normalized = normalize(static_cast<double>(result.opp_mobility_after), area);
    result.own_mobility_after = rules::legal_moves(after, side_to_move).size();

    // 着手後の潜在 mobility。相手の潜在は手番側の石に接する空き、手番側の潜在は相手の石に接する空き。
    result.opp_potential_after = count_empty_adjacent_to(after, to_cell(side_to_move));
    result.own_potential_after = count_empty_adjacent_to(after, to_cell(opp));
    result.potential_diff_after = signed_difference(result.own_potential_after, result.opp_potential_after);
    result.potential_diff_after_normalized = normalize(static_cast<double>(result.potential_diff_after), area);

    result.forced_move_pressure = result.opp_mobility_after == 1;
    result.opp_pass_after = result.opp_mobility_after == 0;
    result.pass_forcing = result.opp_pass_after && result.own_mobility_after > 0;
    return result;
}

}  // namespace kadoka::othello::mobility
