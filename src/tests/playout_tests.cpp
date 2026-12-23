#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <random>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/playout.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_filled_board": "指定の一辺の盤面を全マス同じ石で埋める（合成の局面、終局判定のテスト用）" },
  "引数": { "size": "盤面の一辺（偶数）", "cell": "全マスに置く石" },
  "戻り値": { "Board": "全マスが cell の盤面" }
}
*/
Board make_filled_board(std::size_t size, Cell cell) {
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "make_row_pass_board": "4x4 盤の上段に W B B . を置き、黒は合法手なし・白は (0,3) に打てる局面を作る（合成の局面、パス後に続く終局のテスト用）" },
  "処理": [
    "上段の左から W・B・B・空 を置き、残りは空にする",
    "黒は白石を挟めないので合法手が無い。白は (0,3) で黒2枚を返せる"
  ],
  "戻り値": { "Board": "黒番で最初にパスになる盤面" }
}
*/
Board make_row_pass_board() {
    Board board(4);
    // Board の生成・reset は中央に初期石を置くので、全マスを明示的に空にする
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            board.set(Position{row, col}, Cell::Empty);
        }
    }
    board.set(Position{0, 0}, Cell::White);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{0, 2}, Cell::Black);
    return board;
}

/*
{
  "責務": { "same_cells": "2つの盤面が全マスで同じ石を持つかを比べる（クローン元が変わっていないことの確認用）" },
  "引数": { "lhs": "比較する盤面", "rhs": "比較する盤面" },
  "戻り値": { "bool": "サイズと全マスが一致すれば true" }
}
*/
bool same_cells(const Board& lhs, const Board& rhs) {
    if (lhs.size() != rhs.size()) return false;
    for (std::size_t row = 0; row < lhs.size(); ++row) {
        for (std::size_t col = 0; col < lhs.size(); ++col) {
            if (lhs.at(Position{row, col}) != rhs.at(Position{row, col})) return false;
        }
    }
    return true;
}

// 全マスが埋まった盤面は、手番に関係なく即座に終局し、石数がそのまま結果になる（6・8・10 すべて）
void test_full_board_is_terminal_on_all_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board black_full = make_filled_board(size, Cell::Black);
        std::mt19937_64 rng(1);
        const GameResult result = playout::run_random_playout(
            black_full, Player::White, GameVariant::Standard, rng);
        KADOKA_REQUIRE(result.black_discs == size * size);
        KADOKA_REQUIRE(result.white_discs == 0);
        KADOKA_REQUIRE(result.winner == Winner::Black);
    }
}

// 同数で全マスが埋まった盤面は引き分けになる（標準・ミゼールのどちらも）
void test_equal_full_board_is_draw_in_both_variants() {
    Board board(6);
    for (std::size_t row = 0; row < 6; ++row) {
        for (std::size_t col = 0; col < 6; ++col) {
            board.set(Position{row, col}, (row + col) % 2 == 0 ? Cell::Black : Cell::White);
        }
    }
    for (const GameVariant variant : {GameVariant::Standard, GameVariant::Misere}) {
        std::mt19937_64 rng(2);
        const GameResult result = playout::run_random_playout(board, Player::Black, variant, rng);
        KADOKA_REQUIRE(result.black_discs == 18);
        KADOKA_REQUIRE(result.white_discs == 18);
        KADOKA_REQUIRE(result.winner == Winner::Draw);
    }
}

// 空きマスがあっても、白石が無ければ両者とも打てず、二連続パスで終局する（6・8・10 すべて）
void test_double_pass_terminal_with_empty_cells_on_all_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Board board = make_filled_board(size, Cell::Black);
        board.set(Position{0, 0}, Cell::Empty);
        const std::size_t black_expected = size * size - 1;
        std::mt19937_64 rng(3);
        const GameResult result = playout::run_random_playout(
            board, Player::Black, GameVariant::Standard, rng);
        KADOKA_REQUIRE(!rules::has_legal_move(board, Player::Black));
        KADOKA_REQUIRE(!rules::has_legal_move(board, Player::White));
        KADOKA_REQUIRE(result.black_discs == black_expected);
        KADOKA_REQUIRE(result.white_discs == 0);
        KADOKA_REQUIRE(result.winner == Winner::Black);
    }
}

// 黒が最初にパスし、白が打った後に両者とも打てなくなる局面の終局結果を固定する（パス後の続行）
void test_pass_then_white_move_then_double_pass() {
    const Board board = make_row_pass_board();
    KADOKA_REQUIRE(!rules::has_legal_move(board, Player::Black));
    KADOKA_REQUIRE(rules::has_legal_move(board, Player::White));

    // 乱数によらず結果が同じになることを、複数の seed で確かめる
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        std::mt19937_64 rng(seed);
        const GameResult result = playout::run_random_playout(
            board, Player::Black, GameVariant::Standard, rng);
        KADOKA_REQUIRE(result.black_discs == 0);
        KADOKA_REQUIRE(result.white_discs == 4);
        KADOKA_REQUIRE(result.winner == Winner::White);
    }

    // ミゼールでは石の少ない黒が勝つ（勝者の判定は規則だけで決まる）
    std::mt19937_64 misere_rng(7);
    const GameResult misere = playout::run_random_playout(
        board, Player::Black, GameVariant::Misere, misere_rng);
    KADOKA_REQUIRE(misere.winner == Winner::Black);
}

// 白番から始めた場合も、同じ局面は同じ終局に至る（手番の違いによる終局の取り違えがない）
void test_pass_fixture_from_white_to_move() {
    const Board board = make_row_pass_board();
    std::mt19937_64 rng(11);
    const GameResult result = playout::run_random_playout(
        board, Player::White, GameVariant::Standard, rng);
    KADOKA_REQUIRE(result.black_discs == 0);
    KADOKA_REQUIRE(result.white_discs == 4);
    KADOKA_REQUIRE(result.winner == Winner::White);
}

// playout は出発局面の盤面を変えない（クローンだけを動かす）
void test_playout_does_not_modify_source_board() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Board board(size);
        const std::size_t h = size / 2;
        board.set(Position{h - 1, h - 1}, Cell::White);
        board.set(Position{h - 1, h}, Cell::Black);
        board.set(Position{h, h - 1}, Cell::Black);
        board.set(Position{h, h}, Cell::White);
        const Board before = board;

        std::mt19937_64 rng(5);
        (void)playout::run_random_playout(board, Player::Black, GameVariant::Standard, rng);
        KADOKA_REQUIRE(same_cells(board, before));
    }
}

// 終局の石数は、出発局面の石数に打った手数を足したものを超えず、盤の広さを超えない（規則の整合の確認）
void test_final_disc_count_is_bounded_by_board_and_start() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Board board(size);
        const std::size_t h = size / 2;
        board.set(Position{h - 1, h - 1}, Cell::White);
        board.set(Position{h - 1, h}, Cell::Black);
        board.set(Position{h, h - 1}, Cell::Black);
        board.set(Position{h, h}, Cell::White);
        const std::size_t start_discs = 4;
        const std::size_t cells = size * size;

        for (std::uint64_t seed = 1; seed <= 30; ++seed) {
            std::mt19937_64 rng(seed);
            const GameResult result = playout::run_random_playout(
                board, Player::Black, GameVariant::Standard, rng);
            const std::size_t total = result.black_discs + result.white_discs;
            KADOKA_REQUIRE(total >= start_discs);
            KADOKA_REQUIRE(total <= cells);
        }
    }
}

// 同じ seed の playout は同じ終局石数と勝者になる（再現性）
void test_same_seed_gives_same_terminal_result() {
    const Board board = make_row_pass_board();
    for (std::uint64_t seed = 100; seed < 110; ++seed) {
        std::mt19937_64 first(seed);
        std::mt19937_64 second(seed);
        const GameResult a = playout::run_random_playout(board, Player::White, GameVariant::Standard, first);
        const GameResult b = playout::run_random_playout(board, Player::White, GameVariant::Standard, second);
        KADOKA_REQUIRE(a.black_discs == b.black_discs);
        KADOKA_REQUIRE(a.white_discs == b.white_discs);
        KADOKA_REQUIRE(a.winner == b.winner);
    }
}

// record_playout は終局の視点側の成績を正しく数える（パス後の終局の固定結果に対して）
void test_record_playout_on_pass_fixture() {
    GameResult result;
    result.black_discs = 0;
    result.white_discs = 4;
    result.winner = Winner::White;

    playout::PlayoutStats black_view;
    playout::record_playout(black_view, result, Player::Black, GameVariant::Standard);
    KADOKA_REQUIRE(black_view.playouts == 1);
    KADOKA_REQUIRE(black_view.losses == 1);
    KADOKA_REQUIRE(black_view.disc_diff_sum == -4);

    playout::PlayoutStats white_view;
    playout::record_playout(white_view, result, Player::White, GameVariant::Standard);
    KADOKA_REQUIRE(white_view.wins == 1);
    KADOKA_REQUIRE(white_view.disc_diff_sum == 4);
}

}  // namespace

int main() {
    try {
        test_full_board_is_terminal_on_all_sizes();
        test_equal_full_board_is_draw_in_both_variants();
        test_double_pass_terminal_with_empty_cells_on_all_sizes();
        test_pass_then_white_move_then_double_pass();
        test_pass_fixture_from_white_to_move();
        test_playout_does_not_modify_source_board();
        test_final_disc_count_is_bounded_by_board_and_start();
        test_same_seed_gives_same_terminal_result();
        test_record_playout_on_pass_fixture();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "playout tests passed\n";
    return 0;
}
