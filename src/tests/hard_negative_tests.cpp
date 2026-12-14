#include "kadoka_othello/hard_negative.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

#include <cstddef>
#include <stdexcept>
#include <vector>

using namespace kadoka::othello;

namespace {

// 上辺 row=0 を [. . W B W . ...] にする。左端の角は空で、黒は (0,1) を指すと白の角を開く
Board make_top_row_board(std::size_t size) {
    Board board(size);
    board.set(Position{0, 2}, Cell::White);
    board.set(Position{0, 3}, Cell::Black);
    board.set(Position{0, 4}, Cell::White);
    return board;
}

bool contains(const std::vector<Position>& moves, Position move) {
    for (const Position m : moves) {
        if (m == move)
            return true;
    }
    return false;
}

void test_move_that_opens_corner_is_dangerous() {
    // 8x8: row0 = [. . W B W . . .]。黒が (0,1) を指すと (0,2) が黒になり、白が (0,0) の角を取れる
    Board board = make_top_row_board(8);
    KADOKA_REQUIRE(gives_opponent_new_corner(board, Player::Black, Position{0, 1}));

    // (0,5) は左端の角に影響しない安全な手
    KADOKA_REQUIRE(!gives_opponent_new_corner(board, Player::Black, Position{0, 5}));
}

void test_dangerous_list_is_derived_from_legal_moves() {
    Board board = make_top_row_board(8);
    const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(contains(legal, Position{0, 1}));
    KADOKA_REQUIRE(contains(legal, Position{0, 5}));

    const std::vector<Position> dangerous = dangerous_looking_moves(board, Player::Black, legal);
    KADOKA_REQUIRE(dangerous.size() == 1);
    KADOKA_REQUIRE(dangerous[0] == (Position{0, 1}));
}

void test_corner_already_open_is_not_a_new_danger() {
    // 8x8: row0 = [. B W . W . . .]。白は既に (0,0) を取れる。黒が (0,3) を指しても新たな角は増えない
    Board board(8);
    board.set(Position{0, 1}, Cell::Black);
    board.set(Position{0, 2}, Cell::White);
    board.set(Position{0, 4}, Cell::White);
    KADOKA_REQUIRE(rules::is_legal_move(board, Position{0, 0}, Player::White));
    KADOKA_REQUIRE(!gives_opponent_new_corner(board, Player::Black, Position{0, 3}));
}

void test_illegal_move_is_not_dangerous() {
    Board board = make_top_row_board(8);
    KADOKA_REQUIRE(!rules::is_legal_move(board, Position{0, 0}, Player::Black));
    KADOKA_REQUIRE(!gives_opponent_new_corner(board, Player::Black, Position{0, 0}));
}

void test_same_rule_on_six_by_six_board() {
    // 6x6: 角は (0,0)・(0,5)・(5,0)・(5,5)。上辺の形は 8x8 と同じ
    Board board = make_top_row_board(6);
    KADOKA_REQUIRE(gives_opponent_new_corner(board, Player::Black, Position{0, 1}));
    KADOKA_REQUIRE(!gives_opponent_new_corner(board, Player::Black, Position{0, 5}));
}

void test_duplicate_legal_moves_are_rejected() {
    Board board = make_top_row_board(8);
    bool thrown = false;
    try {
        (void)dangerous_looking_moves(board, Player::Black, {Position{0, 1}, Position{0, 1}});
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

} // namespace

int main() {
    test_move_that_opens_corner_is_dangerous();
    test_dangerous_list_is_derived_from_legal_moves();
    test_corner_already_open_is_not_a_new_danger();
    test_illegal_move_is_not_dangerous();
    test_same_rule_on_six_by_six_board();
    test_duplicate_legal_moves_are_rejected();
    return 0;
}
