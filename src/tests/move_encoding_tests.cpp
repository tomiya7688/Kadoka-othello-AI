#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/move_encoding.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/mlp10.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

MoveEncoding encoding_for(std::size_t board_size) {
    return MoveEncoding{std::string(kMoveEncodingRowMajorV1), board_size};
}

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

// 全ての升で、添字と手の位置が1対1に対応し、Pass は升の数の添字だけになる（#407）
void test_encode_decode_is_bijective_for_every_board_size() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        const MoveEncoding encoding = encoding_for(size);
        KADOKA_REQUIRE(policy_size(encoding) == size * size + 1);
        KADOKA_REQUIRE(pass_index(encoding) == size * size);
        for (std::size_t row = 0; row < size; ++row) {
            for (std::size_t col = 0; col < size; ++col) {
                const std::size_t index = encode_move(encoding, Position{row, col});
                const std::optional<Position> back = decode_move(encoding, index);
                KADOKA_REQUIRE(back.has_value());
                KADOKA_REQUIRE(back->row == row && back->col == col);
            }
        }
        KADOKA_REQUIRE(!decode_move(encoding, pass_index(encoding)).has_value());
    }
}

// 固定の添字（golden）。盤面の大きさを変えたら、この値も変わる（#407）
void test_golden_indices() {
    const MoveEncoding ten = encoding_for(10);
    KADOKA_REQUIRE(encode_move(ten, Position{0, 0}) == 0);
    KADOKA_REQUIRE(encode_move(ten, Position{0, 1}) == 1);
    KADOKA_REQUIRE(encode_move(ten, Position{9, 9}) == 99);
    KADOKA_REQUIRE(pass_index(ten) == 100);
    KADOKA_REQUIRE(encode_move(encoding_for(8), Position{7, 7}) == 63);
    KADOKA_REQUIRE(pass_index(encoding_for(6)) == 36);
}

// 合法性マスクは、合法手だけを立てる。合法手が無ければ Pass だけを立てる（#407）
void test_legal_mask_contract() {
    const MoveEncoding eight = encoding_for(8);
    const std::vector<bool> mask = legal_policy_mask(eight, {Position{2, 3}, Position{4, 5}});
    KADOKA_REQUIRE(mask.size() == 65);
    KADOKA_REQUIRE(mask[2 * 8 + 3]);
    KADOKA_REQUIRE(mask[4 * 8 + 5]);
    KADOKA_REQUIRE(!mask[pass_index(eight)]);
    int set_count = 0;
    for (const bool bit : mask) set_count += bit ? 1 : 0;
    KADOKA_REQUIRE(set_count == 2);

    const std::vector<bool> passing = legal_policy_mask(eight, {});
    KADOKA_REQUIRE(passing[pass_index(eight)]);
    KADOKA_REQUIRE(std::count(passing.begin(), passing.end(), true) == 1);
}

// 盤面の外の位置・添字・対応しない盤面・名前は拒否する（#407）
void test_wrong_board_size_and_bounds_are_rejected() {
    expect_invalid([] { validate_move_encoding(encoding_for(7)); });
    expect_invalid([] { validate_move_encoding(encoding_for(9)); });
    expect_invalid([] { validate_move_encoding(MoveEncoding{"kadoka.move.other.v1", 8}); });
    expect_invalid([] { static_cast<void>(encode_move(encoding_for(8), Position{8, 0})); });
    expect_invalid([] { static_cast<void>(decode_move(encoding_for(8), 65)); });
    expect_invalid([] { static_cast<void>(legal_policy_mask(encoding_for(8), {Position{0, 9}})); });
}

// 全ての対称変換で、変換後の升の添字は1対1のまま（升の全てが1回ずつ現れ、Pass は残る）（#407）
void test_symmetry_keeps_move_indices_bijective() {
    const BoardSymmetry symmetries[] = {
        BoardSymmetry::Identity,       BoardSymmetry::Rotate90,       BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270,      BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose,      BoardSymmetry::AntiTranspose,
    };
    for (const std::size_t size : {6u, 8u, 10u}) {
        const MoveEncoding encoding = encoding_for(size);
        for (const BoardSymmetry symmetry : symmetries) {
            std::vector<bool> seen(policy_size(encoding), false);
            for (std::size_t row = 0; row < size; ++row) {
                for (std::size_t col = 0; col < size; ++col) {
                    const Position moved = map_position_under_symmetry(symmetry, Position{row, col}, size);
                    const std::size_t index = encode_move(encoding, moved);
                    // 同じ添字が2つの升に割り当たらないこと
                    KADOKA_REQUIRE(!seen[index]);
                    seen[index] = true;
                    KADOKA_REQUIRE(decode_move(encoding, index).has_value());
                }
            }
            // 升の全てが1回ずつ現れ、Pass の添字だけが残る
            KADOKA_REQUIRE(!seen[pass_index(encoding)]);
        }
    }
}

// 学習の policy の添字（simple_learning）と、手の表現の契約（10x10）が同じ対応になる（#407）
void test_simple_learning_policy_matches_move_encoding() {
    const MoveEncoding encoding = encoding_for(10);
    KADOKA_REQUIRE(simple_learning::kPolicySize == policy_size(encoding));
    KADOKA_REQUIRE(simple_learning::kPassIndex == pass_index(encoding));
    for (std::size_t index = 0; index < simple_learning::kPassIndex; ++index) {
        const Position learned = simple_learning::index_to_square(index);
        const std::optional<Position> contract = decode_move(encoding, index);
        KADOKA_REQUIRE(contract.has_value());
        KADOKA_REQUIRE(contract->row == learned.row && contract->col == learned.col);
        KADOKA_REQUIRE(encode_move(encoding, learned) == index);
    }
}

// 学習側の合法性マスクと、手の表現の契約の合法性マスクが、初期局面と途中の局面で一致する（#407）
void test_legal_mask_agrees_with_learning_encoder() {
    const MoveEncoding encoding = encoding_for(10);
    Board board(10);
    board.reset();
    Player side = Player::Black;
    for (int step = 0; step < 12; ++step) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        const simple_learning::EncodedPosition learned = simple_learning::encode_position(board, side);
        const std::vector<bool> contract = legal_policy_mask(encoding, moves);
        KADOKA_REQUIRE(contract.size() == learned.legal.size());
        for (std::size_t index = 0; index < contract.size(); ++index) {
            KADOKA_REQUIRE(contract[index] == learned.legal[index]);
        }
        if (moves.empty()) {
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, moves.front(), side);
        side = opponent(side);
    }
}

}  // namespace

int main() {
    try {
        test_encode_decode_is_bijective_for_every_board_size();
        test_golden_indices();
        test_legal_mask_contract();
        test_symmetry_keeps_move_indices_bijective();
        test_simple_learning_policy_matches_move_encoding();
        test_legal_mask_agrees_with_learning_encoder();
        test_wrong_board_size_and_bounds_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "move encoding tests: OK\n";
    return 0;
}
