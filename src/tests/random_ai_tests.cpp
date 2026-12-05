#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "play_random_game": "RandomAI だけで 1 局を最後まで指し、指した手の列を返す（#291）" },
  "処理": [
    "合法手が無い側は pass で手番を渡す",
    "RandomAI の手が合法手に含まれることを確かめてから打つ",
    "終局まで繰り返す"
  ],
  "引数": {
    "board_size": "盤面の大きさ（6・8・10）",
    "seed": "RandomAI に渡す explicit seed"
  },
  "戻り値": { "vector<Position>": "指した手の列（pass は含まない）" },
  "エラー": "合法性の違反や打てない手があれば test requirement の例外"
}
*/
std::vector<Position> play_random_game(std::size_t board_size, std::uint64_t seed) {
    Game game(board_size);
    RandomAI random_ai(seed);
    std::vector<Position> moves;

    while (game.status() == GameStatus::Playing) {
        const std::vector<Position> legal = game.legal_moves();
        if (legal.empty()) {
            // 合法手が無い側は pass する。pass の扱いは Game の責務
            KADOKA_REQUIRE(game.pass());
            continue;
        }

        const AIOutput output = invoke_ai(
            AIPackage{&random_ai},
            AIInput{&game.board(), game.current_player(), {}});
        const auto selected = ai_output_selected_move(output);
        KADOKA_REQUIRE(selected.has_value());

        bool is_legal = false;
        for (const Position move : legal) {
            if (move == *selected) {
                is_legal = true;
                break;
            }
        }
        KADOKA_REQUIRE(is_legal);
        KADOKA_REQUIRE(game.play(*selected));
        moves.push_back(*selected);
    }
    return moves;
}

// 手の列が完全に同じかを返す
bool same_moves(const std::vector<Position>& left, const std::vector<Position>& right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (!(left[i] == right[i])) return false;
    }
    return true;
}

// 6・8・10 の全部で、RandomAI の手が常に合法で、局が最後まで進む
void test_legal_only_on_all_board_sizes() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        for (std::uint64_t seed = 1; seed <= 5; ++seed) {
            const std::vector<Position> moves = play_random_game(size, seed);
            // 盤面の全マスが埋まる前に終わることは無い（最低 1 手は打つ）
            KADOKA_REQUIRE(!moves.empty());
            KADOKA_REQUIRE(moves.size() <= size * size);
        }
    }
}

// 同じ seed なら同じ局になり、別の seed なら別の局になる
void test_fixed_seed_replays_same_game() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const std::vector<Position> first = play_random_game(size, 2026);
        const std::vector<Position> second = play_random_game(size, 2026);
        KADOKA_REQUIRE(same_moves(first, second));

        const std::vector<Position> other = play_random_game(size, 2027);
        KADOKA_REQUIRE(!same_moves(first, other));
    }
}

// 合法手が無い盤面では RandomAI は手を返さず、例外にする（pass は Game が扱う）
void test_no_legal_move_is_rejected() {
    // 全マスが黒の盤面は空きマスが無く、どちらの側にも合法手が無い
    Board full(8);
    for (std::size_t row = 0; row < full.size(); ++row) {
        for (std::size_t col = 0; col < full.size(); ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    RandomAI random_ai(3);
    bool threw = false;
    try {
        (void)random_ai.think(AIInput{&full, Player::Black, {}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

}  // namespace

int main() {
    try {
        test_legal_only_on_all_board_sizes();
        test_fixed_seed_replays_same_game();
        test_no_legal_move_is_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "random ai tests passed\n";
    return 0;
}
