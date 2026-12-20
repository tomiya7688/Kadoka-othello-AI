#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 参照実装: 8 方向に、相手の石を挟んで自分の石で終わる手を、マスごとに直接調べる（#390）
std::vector<Position> reference_legal_moves(const Board& board, Player side) {
    const std::size_t size = board.size();
    const Cell own = side == Player::Black ? Cell::Black : Cell::White;
    const Cell other = side == Player::Black ? Cell::White : Cell::Black;
    std::vector<Position> moves;
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            if (board.at(Position{row, col}) != Cell::Empty) continue;
            bool legal = false;
            for (int dr = -1; dr <= 1 && !legal; ++dr) {
                for (int dc = -1; dc <= 1 && !legal; ++dc) {
                    if (dr == 0 && dc == 0) continue;
                    int r = static_cast<int>(row) + dr;
                    int c = static_cast<int>(col) + dc;
                    bool seen_other = false;
                    while (r >= 0 && c >= 0 && r < static_cast<int>(size) && c < static_cast<int>(size)) {
                        const Cell cell = board.at(Position{static_cast<std::size_t>(r), static_cast<std::size_t>(c)});
                        if (cell == other) {
                            seen_other = true;
                        } else {
                            if (cell == own && seen_other) legal = true;
                            break;
                        }
                        r += dr;
                        c += dc;
                    }
                }
            }
            if (legal) moves.push_back(Position{row, col});
        }
    }
    return moves;
}

// 参照実装: マスに打った時に裏返る石を、方向ごとに直接集める（#22）
std::vector<Position> reference_flips(const Board& board, Position position, Player side) {
    const std::size_t size = board.size();
    const Cell own = side == Player::Black ? Cell::Black : Cell::White;
    const Cell other = side == Player::Black ? Cell::White : Cell::Black;
    std::vector<Position> flips;
    if (board.at(position) != Cell::Empty) return flips;
    for (int dr = -1; dr <= 1; ++dr) {
        for (int dc = -1; dc <= 1; ++dc) {
            if (dr == 0 && dc == 0) continue;
            std::vector<Position> line;
            int r = static_cast<int>(position.row) + dr;
            int c = static_cast<int>(position.col) + dc;
            while (r >= 0 && c >= 0 && r < static_cast<int>(size) && c < static_cast<int>(size)) {
                const Position current{static_cast<std::size_t>(r), static_cast<std::size_t>(c)};
                const Cell cell = board.at(current);
                if (cell == other) {
                    line.push_back(current);
                } else {
                    if (cell == own) flips.insert(flips.end(), line.begin(), line.end());
                    break;
                }
                r += dr;
                c += dc;
            }
        }
    }
    return flips;
}

// 盤面と手番が同じなら、合法手の集合は一致する（順序は問わない）
void expect_same_moves(const Board& board, Player side) {
    std::vector<Position> expected = reference_legal_moves(board, side);
    std::vector<Position> actual = rules::legal_moves(board, side);
    const auto key = [](const Position& p) { return p.row * 100 + p.col; };
    std::sort(expected.begin(), expected.end(), [&](const Position& a, const Position& b) { return key(a) < key(b); });
    std::sort(actual.begin(), actual.end(), [&](const Position& a, const Position& b) { return key(a) < key(b); });
    KADOKA_REQUIRE(expected.size() == actual.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        KADOKA_REQUIRE(expected[i] == actual[i]);
    }

    // 全マスについて、合法判定（is_legal_move）と裏返る石の位置（flips_for_move）も参照実装と一致する
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position position{row, col};
            const std::vector<Position> expected_flips = reference_flips(board, position, side);
            const std::vector<Position> actual_flips = rules::flips_for_move(board, position, side);
            KADOKA_REQUIRE(expected_flips.size() == actual_flips.size());
            for (std::size_t i = 0; i < expected_flips.size(); ++i) {
                KADOKA_REQUIRE(expected_flips[i] == actual_flips[i]);
            }
            KADOKA_REQUIRE(rules::is_legal_move(board, position, side) == !expected_flips.empty());
        }
    }
}

// 6・8・10 の盤面で、途中の全ての局面（パスを含む）で参照実装と一致する（#390）
void test_parity_over_random_games() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        for (std::uint64_t seed = 1; seed <= 3; ++seed) {
            Board board(size);
            board.reset();
            Player side = Player::Black;
            std::uint64_t state = seed * 2654435761ULL;
            for (int ply = 0; ply < 200; ++ply) {
                expect_same_moves(board, side);
                const std::vector<Position> moves = reference_legal_moves(board, side);
                if (moves.empty()) {
                    // パスが必要な局面: 手番を変えても合法手が無ければ終局
                    const Player other = opponent(side);
                    if (reference_legal_moves(board, other).empty()) break;
                    side = other;
                    continue;
                }
                state = state * 6364136223846793005ULL + 1442695040888963407ULL;
                rules::apply_move(board, moves[(state >> 33) % moves.size()], side);
                side = opponent(side);
            }
        }
    }
}

}  // namespace

int main() {
    try {
        test_parity_over_random_games();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "legal move parity tests: OK\n";
    return 0;
}
