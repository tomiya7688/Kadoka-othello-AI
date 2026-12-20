#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/mobility_features.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::mobility;

namespace {

/*
{
  "責務": { "board_from_rows": "文字列の行（. 空き・B 黒・W 白）から正方盤を作る。行数が盤の一辺になる" }
}
*/
Board board_from_rows(const std::vector<std::string>& rows) {
    Board board(rows.size());
    for (std::size_t row = 0; row < rows.size(); ++row) {
        for (std::size_t col = 0; col < rows.size(); ++col) {
            Cell cell = Cell::Empty;
            if (rows[row][col] == 'B') {
                cell = Cell::Black;
            } else if (rows[row][col] == 'W') {
                cell = Cell::White;
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "initial_board": "中央 4 石の初期配置（白が左上寄りの対角、黒が右上寄りの対角）を一辺 size の盤に作る" },
  "引数": { "size": "盤の一辺（偶数）" }
}
*/
Board initial_board(std::size_t size) {
    Board board(size);
    const std::size_t h = size / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h, h}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    return board;
}

/*
{
  "責務": { "inverted": "盤面の黒と白を入れ替える（色反転の対称性の検査用）" }
}
*/
Board inverted(const Board& board) {
    Board result(board.size());
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position p{row, col};
            Cell cell = board.at(p);
            if (cell == Cell::Black) {
                cell = Cell::White;
            } else if (cell == Cell::White) {
                cell = Cell::Black;
            }
            result.set(p, cell);
        }
    }
    return result;
}

/*
{
  "責務": { "transformed": "盤面を転置、または 180 度回転した盤を作る（対称性の検査用）" },
  "引数": {
    "board": "変換元の盤面",
    "transpose": "true なら転置、false なら 180 度回転"
  }
}
*/
Board transformed(const Board& board, bool transpose) {
    const std::size_t n = board.size();
    Board result(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const Position target = transpose ? Position{col, row} : Position{n - 1 - row, n - 1 - col};
            result.set(target, board.at(Position{row, col}));
        }
    }
    return result;
}

/*
{
  "責務": { "same_position_mobility": "2 つの PositionMobility の全フィールドが一致するかを返す（浮動小数点は厳密一致で比べる。同じ計算式なので誤差は出ない）" },
  "引数": { "lhs": "比較する値", "rhs": "比較する値" },
  "戻り値": "全フィールドが一致する時 true"
}
*/
bool same_position_mobility(const PositionMobility& lhs, const PositionMobility& rhs) {
    return lhs.board_area == rhs.board_area &&
           lhs.own_mobility == rhs.own_mobility &&
           lhs.opp_mobility == rhs.opp_mobility &&
           lhs.mobility_diff == rhs.mobility_diff &&
           lhs.own_potential == rhs.own_potential &&
           lhs.opp_potential == rhs.opp_potential &&
           lhs.potential_diff == rhs.potential_diff &&
           lhs.own_pass_risk == rhs.own_pass_risk &&
           lhs.opp_pass_risk == rhs.opp_pass_risk;
}

/*
{
  "責務": { "require_throws": "関数が std::invalid_argument を投げることを検査する（投げなければ失敗）" },
  "引数": { "action": "検査する処理" }
}
*/
void require_throws(const std::function<void()>& action) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 6x6 の検査局面（黒番）。Python の参照実装で求めた値を固定する。
// 黒 9 手・白 7 手（手番側の合法手が多い）。潜在 mobility は黒 11・白 15 で、潜在差は -4 になる。
const std::vector<std::string> kReversedFixture{
    "......",
    "...B..",
    "WWWBW.",
    "..BBB.",
    ".BWBB.",
    "..W.B.",
};

// 6x6 の検査局面（黒番）。白の合法手はちょうど 1 手（強制手の圧力）。黒 10 手。
const std::vector<std::string> kForcedFixture{
    "......",
    "W..WW.",
    ".WWW..",
    ".WBW..",
    "WBBBW.",
    ".BBBB.",
};

// 6x6 の局面（黒番）。黒が (1,0) に打つと、白の合法手が 0 になり、黒がまた打てる（pass 強制）。
const std::vector<std::string> kPassForcingFixture{
    "WWWWWB",
    ".WBWWB",
    "WBWWWB",
    "BBBBW.",
    "BBWWWW",
    "WBWW.B",
};

/*
{
  "責務": { "test_initial_position_by_board_size": "6x6・8x8・10x10 の初期配置で、raw 値と正規化値が盤面のマス数に従うことを検査する" },
  "処理": "初期配置は黒白とも合法手 4 手、潜在 mobility は 10 ずつになる。正規化は raw を一辺の二乗で割った値と一致する"
}
*/
void test_initial_position_by_board_size() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        const Board board = initial_board(size);
        const PositionMobility m = position_mobility(board, Player::Black);
        KADOKA_REQUIRE(m.board_area == size * size);
        KADOKA_REQUIRE(m.own_mobility == 4);
        KADOKA_REQUIRE(m.opp_mobility == 4);
        KADOKA_REQUIRE(m.mobility_diff == 0);
        KADOKA_REQUIRE(m.own_potential == 10);
        KADOKA_REQUIRE(m.opp_potential == 10);
        KADOKA_REQUIRE(m.potential_diff == 0);
        KADOKA_REQUIRE(std::abs(m.own_mobility_normalized - 4.0 / static_cast<double>(size * size)) < 1e-12);
        KADOKA_REQUIRE(std::abs(m.mobility_diff_normalized) < 1e-12);
        KADOKA_REQUIRE(!m.own_pass_risk);
        KADOKA_REQUIRE(!m.opp_pass_risk);
    }
}

/*
{
  "責務": { "test_mobility_and_potential_reversed": "実際の合法手数と潜在 mobility の優劣が逆になる局面で、両方の差が別々に求まり逆符号になることを検査する" }
}
*/
void test_mobility_and_potential_reversed() {
    const Board board = board_from_rows(kReversedFixture);
    const PositionMobility m = position_mobility(board, Player::Black);
    KADOKA_REQUIRE(m.own_mobility == 9);
    KADOKA_REQUIRE(m.opp_mobility == 7);
    KADOKA_REQUIRE(m.mobility_diff == 2);
    KADOKA_REQUIRE(m.own_potential == 11);
    KADOKA_REQUIRE(m.opp_potential == 15);
    KADOKA_REQUIRE(m.potential_diff == -4);
    KADOKA_REQUIRE(m.mobility_diff > 0 && m.potential_diff < 0);
    KADOKA_REQUIRE(std::abs(m.mobility_diff_normalized - 2.0 / 36.0) < 1e-12);
    KADOKA_REQUIRE(std::abs(m.potential_diff_normalized - (-4.0 / 36.0)) < 1e-12);
}

/*
{
  "責務": { "test_forced_pressure_position": "相手の合法手が 1 手だけの局面で、相手の手数が 1 として観測されることを検査する" }
}
*/
void test_forced_pressure_position() {
    const Board board = board_from_rows(kForcedFixture);
    const PositionMobility m = position_mobility(board, Player::Black);
    KADOKA_REQUIRE(m.own_mobility == 10);
    KADOKA_REQUIRE(m.opp_mobility == 1);
    KADOKA_REQUIRE(m.own_potential == 18);
    KADOKA_REQUIRE(m.opp_potential == 5);
    KADOKA_REQUIRE(m.potential_diff == 13);
    KADOKA_REQUIRE(!m.own_pass_risk);
    KADOKA_REQUIRE(!m.opp_pass_risk);
}

/*
{
  "責務": { "test_zero_mobility_and_pass": "手番側に合法手が無い時は pass risk が立ち、相手の合法手数は別に数えられることを検査する" },
  "処理": "4x4 の局面 WB.B（黒番）は黒が打てず、白は (0,2) の 1 手だけ打てる"
}
*/
void test_zero_mobility_and_pass() {
    const Board board = board_from_rows({"WB.B", "BBBB", "BBBB", "BBBB"});

    const PositionMobility black = position_mobility(board, Player::Black);
    KADOKA_REQUIRE(black.own_mobility == 0);
    KADOKA_REQUIRE(black.opp_mobility == 1);
    KADOKA_REQUIRE(black.own_pass_risk);
    KADOKA_REQUIRE(!black.opp_pass_risk);
    KADOKA_REQUIRE(black.own_potential == 0);
    KADOKA_REQUIRE(black.opp_potential == 1);
    KADOKA_REQUIRE(black.potential_diff == -1);

    const PositionMobility white = position_mobility(board, Player::White);
    KADOKA_REQUIRE(white.own_mobility == 1);
    KADOKA_REQUIRE(white.opp_mobility == 0);
    KADOKA_REQUIRE(!white.own_pass_risk);
    KADOKA_REQUIRE(white.opp_pass_risk);
}

/*
{
  "責務": { "test_pass_forcing_separate_from_mobility": "相手を pass させる手と、相手の合法手が 0 だが手番側も打てない手を区別して観測できることを検査する" },
  "処理": "4x4 の WB.B で白が (0,2) を打つと、盤が埋まり黒も白も打てない。opp_pass_after は真だが pass_forcing は偽になる"
}
*/
void test_pass_forcing_separate_from_mobility() {
    const Board board = board_from_rows({"WB.B", "BBBB", "BBBB", "BBBB"});
    const MoveMobility m = move_mobility(board, Player::White, Position{0, 2});
    KADOKA_REQUIRE(m.flipped_count == 1);
    KADOKA_REQUIRE(m.opp_mobility_after == 0);
    KADOKA_REQUIRE(m.own_mobility_after == 0);
    KADOKA_REQUIRE(m.opp_pass_after);
    KADOKA_REQUIRE(!m.pass_forcing);
    KADOKA_REQUIRE(!m.forced_move_pressure);
}

/*
{
  "責務": { "test_pass_forcing_move": "相手を pass させ、手番側がまだ打てる手で pass_forcing が真になることを検査する" }
}
*/
void test_pass_forcing_move() {
    const Board board = board_from_rows(kPassForcingFixture);
    const MoveMobility m = move_mobility(board, Player::Black, Position{1, 0});
    KADOKA_REQUIRE(m.flipped_count == 2);
    KADOKA_REQUIRE(m.opp_mobility_after == 0);
    KADOKA_REQUIRE(m.own_mobility_after == 2);
    KADOKA_REQUIRE(m.opp_pass_after);
    KADOKA_REQUIRE(m.pass_forcing);
    KADOKA_REQUIRE(!m.forced_move_pressure);
    KADOKA_REQUIRE(m.potential_diff_after == 0);
}

/*
{
  "責務": { "test_forced_move_pressure_after_move": "候補手の後に相手の合法手がちょうど 1 手になる時、強制手の圧力が立つことを検査する" },
  "処理": "4x4 の局面（黒番）で黒 (2,0) の後、白の合法手は 1 手（Python 参照で確認済み）。pass は強制されない"
}
*/
void test_forced_move_pressure_after_move() {
    const Board board = board_from_rows({"..B.", ".W..", ".BW.", ".B.W"});
    const MoveMobility m = move_mobility(board, Player::Black, Position{2, 0});
    KADOKA_REQUIRE(m.flipped_count == 1);
    KADOKA_REQUIRE(m.opp_mobility_after == 1);
    KADOKA_REQUIRE(m.own_mobility_after == 2);
    KADOKA_REQUIRE(m.forced_move_pressure);
    KADOKA_REQUIRE(!m.opp_pass_after);
    KADOKA_REQUIRE(!m.pass_forcing);
    KADOKA_REQUIRE(m.own_potential_after == 4);
    KADOKA_REQUIRE(m.opp_potential_after == 8);
    KADOKA_REQUIRE(m.potential_diff_after == -4);
}

/*
{
  "責務": { "test_symmetry": "盤の転置と 180 度回転で、局面の mobility と候補手の結果が変わらないことを検査する" }
}
*/
void test_symmetry() {
    const Board base = board_from_rows(kReversedFixture);
    const PositionMobility expected = position_mobility(base, Player::Black);
    for (const bool transpose : {true, false}) {
        const Board moved = transformed(base, transpose);
        KADOKA_REQUIRE(same_position_mobility(expected, position_mobility(moved, Player::Black)));
    }

    // 候補手の結果も対称に移る。転置では (1,0) が (0,1) へ移る。
    const Board pass_board = board_from_rows(kPassForcingFixture);
    const MoveMobility original = move_mobility(pass_board, Player::Black, Position{1, 0});
    const Board transposed = transformed(pass_board, true);
    const MoveMobility mirrored = move_mobility(transposed, Player::Black, Position{0, 1});
    KADOKA_REQUIRE(original.opp_mobility_after == mirrored.opp_mobility_after);
    KADOKA_REQUIRE(original.own_mobility_after == mirrored.own_mobility_after);
    KADOKA_REQUIRE(original.pass_forcing == mirrored.pass_forcing);
    KADOKA_REQUIRE(original.potential_diff_after == mirrored.potential_diff_after);
}

/*
{
  "責務": { "test_color_inversion": "黒白を入れ替え、手番も入れ替えた同じ局面では、自分と相手の値・差が変わらないことを検査する（手番側から見た評価は色に依存しない）" }
}
*/
void test_color_inversion() {
    const Board board = board_from_rows(kReversedFixture);
    const PositionMobility original = position_mobility(board, Player::Black);
    const PositionMobility flipped = position_mobility(inverted(board), Player::White);
    KADOKA_REQUIRE(same_position_mobility(original, flipped));
    KADOKA_REQUIRE(std::abs(flipped.potential_diff_normalized - original.potential_diff_normalized) < 1e-12);

    const Position move{1, 2};
    const MoveMobility move_original = move_mobility(board, Player::Black, move);
    const MoveMobility move_flipped = move_mobility(inverted(board), Player::White, move);
    KADOKA_REQUIRE(move_original.opp_mobility_after == move_flipped.opp_mobility_after);
    KADOKA_REQUIRE(move_original.own_potential_after == move_flipped.own_potential_after);
    KADOKA_REQUIRE(move_original.pass_forcing == move_flipped.pass_forcing);
}

/*
{
  "責務": { "test_normalization_three_sizes": "6x6・8x8・10x10 で、同じ raw 値が盤面のマス数に応じて別の正規化値になることを検査する" }
}
*/
void test_normalization_three_sizes() {
    const std::vector<std::size_t> sizes{6, 8, 10};
    double previous = 1.0;
    for (const std::size_t size : sizes) {
        const PositionMobility m = position_mobility(initial_board(size), Player::Black);
        const double expected = 4.0 / static_cast<double>(size * size);
        KADOKA_REQUIRE(std::abs(m.own_mobility_normalized - expected) < 1e-12);
        KADOKA_REQUIRE(m.own_mobility_normalized < previous);
        previous = m.own_mobility_normalized;
    }
}

/*
{
  "責務": { "test_invalid_inputs_are_errors": "合法でない候補手・盤外の候補手は std::invalid_argument を投げ、盤面を変えないことを検査する" }
}
*/
void test_invalid_inputs_are_errors() {
    const Board board = board_from_rows({"....", ".WB.", ".BW.", "...."});
    // (0,0) は黒の合法手ではない（対角に白が 2 つ続くが、その先が空き）。
    require_throws([&] { static_cast<void>(move_mobility(board, Player::Black, Position{0, 0})); });
    // 既に石がある所は合法手ではない。
    require_throws([&] { static_cast<void>(move_mobility(board, Player::Black, Position{1, 1})); });
    // 盤外は合法手ではない。
    require_throws([&] { static_cast<void>(move_mobility(board, Player::Black, Position{4, 0})); });

    const std::size_t before = board.count(Cell::Empty);
    KADOKA_REQUIRE(before == 12);
}

/*
{
  "責務": { "test_deterministic_and_nonmutating": "同じ入力に同じ結果を返し、入力の盤面を変えないことを検査する" }
}
*/
void test_deterministic_and_nonmutating() {
    const Board board = board_from_rows(kPassForcingFixture);
    const std::size_t empties_before = board.count(Cell::Empty);
    const MoveMobility first = move_mobility(board, Player::Black, Position{1, 0});
    const MoveMobility second = move_mobility(board, Player::Black, Position{1, 0});
    KADOKA_REQUIRE(first.opp_mobility_after == second.opp_mobility_after);
    KADOKA_REQUIRE(first.own_potential_after == second.own_potential_after);
    KADOKA_REQUIRE(first.pass_forcing == second.pass_forcing);
    KADOKA_REQUIRE(board.count(Cell::Empty) == empties_before);
    KADOKA_REQUIRE(board.at(Position{1, 0}) == Cell::Empty);
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"initial_position_by_board_size", test_initial_position_by_board_size},
        {"mobility_and_potential_reversed", test_mobility_and_potential_reversed},
        {"forced_pressure_position", test_forced_pressure_position},
        {"zero_mobility_and_pass", test_zero_mobility_and_pass},
        {"pass_forcing_separate_from_mobility", test_pass_forcing_separate_from_mobility},
        {"pass_forcing_move", test_pass_forcing_move},
        {"forced_move_pressure_after_move", test_forced_move_pressure_after_move},
        {"symmetry", test_symmetry},
        {"color_inversion", test_color_inversion},
        {"normalization_three_sizes", test_normalization_three_sizes},
        {"invalid_inputs_are_errors", test_invalid_inputs_are_errors},
        {"deterministic_and_nonmutating", test_deterministic_and_nonmutating},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
