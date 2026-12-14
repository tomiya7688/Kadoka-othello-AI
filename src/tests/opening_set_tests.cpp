#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/opening_set.hpp"
#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

template <typename Callable>
void expect_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 初期局面から、エンジンの合法手の先頭を選んで n 手打った手順を作る（合法な手順の見本）
std::vector<Position> legal_line(std::size_t board_size, std::size_t plies) {
    Board board(board_size);
    board.reset();
    Player side = Player::Black;
    std::vector<Position> line;
    for (std::size_t ply = 0; ply < plies; ++ply) {
        const std::vector<Position> legal = rules::legal_moves(board, side);
        KADOKA_REQUIRE(!legal.empty());
        line.push_back(legal.front());
        rules::apply_move(board, legal.front(), side);
        side = opponent(side);
    }
    return line;
}

// 合法な手順だけからなる集合は通り、手順は色を入れ替えて対になる（#392）
void test_legal_openings_pair_with_swapped_colors() {
    OpeningSet set{"standard-openings", 1, {legal_line(8, 2), legal_line(8, 3)}};
    validate_opening_set(set, 8);
    const std::vector<PairedGame> schedule = paired_schedule(set);
    KADOKA_REQUIRE(schedule.size() == 4);
    KADOKA_REQUIRE(schedule[0].opening_index == 0 && schedule[0].first_is_black);
    KADOKA_REQUIRE(schedule[1].opening_index == 0 && !schedule[1].first_is_black);
    KADOKA_REQUIRE(schedule[2].opening_index == 1 && schedule[2].first_is_black);
    KADOKA_REQUIRE(schedule[3].opening_index == 1 && !schedule[3].first_is_black);
}

// 合法でない手（初期局面の隅）を含む手順は拒否する（#392・no illegal opening）
void test_illegal_opening_is_rejected() {
    OpeningSet set{"broken", 1, {legal_line(8, 2), {Position{0, 0}}}};
    expect_invalid([&] { validate_opening_set(set, 8); });
    expect_invalid([&] { static_cast<void>(opening_set_fingerprint(set, 8)); });
}

// 版・内容・盤面の大きさが違えば、別の fingerprint になる。同じなら同じ（#392）
void test_fingerprint_follows_version_and_content() {
    const OpeningSet set{"standard-openings", 1, {legal_line(8, 2)}};
    const std::string expected = opening_set_fingerprint(set, 8);
    KADOKA_REQUIRE(expected.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(opening_set_fingerprint(set, 8) == expected);
    OpeningSet newer = set;
    newer.version = 2;
    KADOKA_REQUIRE(opening_set_fingerprint(newer, 8) != expected);
    OpeningSet more = set;
    more.openings.push_back(legal_line(8, 3));
    KADOKA_REQUIRE(opening_set_fingerprint(more, 8) != expected);
    expect_invalid([&] { static_cast<void>(opening_set_fingerprint(set, 7)); });
    expect_invalid([&] { validate_opening_set(OpeningSet{"", 1, {}}, 8); });
}

}  // namespace

int main() {
    try {
        test_legal_openings_pair_with_swapped_colors();
        test_illegal_opening_is_rejected();
        test_fingerprint_follows_version_and_content();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "opening set tests: OK\n";
    return 0;
}
