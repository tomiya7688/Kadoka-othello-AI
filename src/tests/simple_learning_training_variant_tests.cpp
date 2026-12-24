#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/path_history.hpp"
#include "simple_learning/state_representation.hpp"
#include "simple_learning/training_variant.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace {

// 初期配置の 10x10 盤面
Board start_board() {
    Board board(kBoardSize10);
    board.reset();
    return board;
}

// 着手の step を作る
PathStep move_step(std::size_t row, std::size_t col) {
    PathStep step;
    step.pass = false;
    step.position = Position{row, col};
    return step;
}

// pass の step を作る
PathStep pass_step() {
    PathStep step;
    step.pass = true;
    return step;
}

// 2 つの入力ベクトルが同じ値かを返す
bool same_vector(const std::vector<float>& lhs, const std::vector<float>& rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t index = 0; index < lhs.size(); ++index) {
        if (lhs[index] != rhs[index]) {
            return false;
        }
    }
    return true;
}

// 入力ベクトルの [begin, end) の区間が全部 0 かを返す
bool all_zero(const std::vector<float>& values, std::size_t begin, std::size_t end) {
    for (std::size_t index = begin; index < end; ++index) {
        if (values[index] != 0.0f) {
            return false;
        }
    }
    return true;
}

// 開始局面の合法手の先頭を求める（黒番）
Position first_legal_move(const Board& board, Player side) {
    const std::vector<Position> moves = rules::legal_moves(board, side);
    KADOKA_REQUIRE(!moves.empty());
    return moves.front();
}

void test_names_round_trip_and_unknown_is_rejected() {
    const TrainingVariant all[] = {
        TrainingVariant::kPositionOnly,
        TrainingVariant::kPositionLastN,
        TrainingVariant::kPositionRouteIdentity,
    };
    for (TrainingVariant variant : all) {
        const std::string name(training_variant_name(variant));
        KADOKA_REQUIRE(parse_training_variant(name) == variant);
    }
    KADOKA_REQUIRE(training_variant_name(TrainingVariant::kPositionOnly) == kTrainingVariantPositionOnlyV1);

    bool rejected = false;
    try {
        static_cast<void>(parse_training_variant("kadoka.simple_learning.variant.unknown.v1"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_combination_rules() {
    // position-only と route identity は last_n = 0 だけ
    validate_training_variant(TrainingVariant::kPositionOnly, 0);
    validate_training_variant(TrainingVariant::kPositionRouteIdentity, 0);

    bool rejected = false;
    try {
        validate_training_variant(TrainingVariant::kPositionOnly, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // last-N は 1 以上 16 以下
    validate_training_variant(TrainingVariant::kPositionLastN, 1);
    validate_training_variant(TrainingVariant::kPositionLastN, kTrainingVariantLastNMax);
    for (std::size_t bad : {std::size_t{0}, kTrainingVariantLastNMax + 1}) {
        bool bad_rejected = false;
        try {
            validate_training_variant(TrainingVariant::kPositionLastN, bad);
        } catch (const std::invalid_argument&) {
            bad_rejected = true;
        }
        KADOKA_REQUIRE(bad_rejected);
    }
}

void test_input_sizes() {
    KADOKA_REQUIRE(training_variant_input_size(TrainingVariant::kPositionOnly, 0) == 301);
    KADOKA_REQUIRE(training_variant_input_size(TrainingVariant::kPositionOnly, 0) == state_input_size(StateRepresentation::kPositionOnly));
    KADOKA_REQUIRE(training_variant_input_size(TrainingVariant::kPositionRouteIdentity, 0) == 301 + 64);
    KADOKA_REQUIRE(training_variant_input_size(TrainingVariant::kPositionLastN, 1) == 301 + 102);
    KADOKA_REQUIRE(training_variant_input_size(TrainingVariant::kPositionLastN, 4) == 301 + 4 * 102);
}

void test_position_only_is_the_existing_input() {
    const Board board = start_board();
    const PathHistoryRecord record = make_empty_path_history(10, Player::Black);
    const std::vector<float> encoded =
        encode_training_variant_input(board, Player::Black, record, TrainingVariant::kPositionOnly, 0);
    const std::vector<float> expected = encode_state_input(board, Player::Black);
    KADOKA_REQUIRE(same_vector(encoded, expected));
}

void test_last_n_layout_and_padding() {
    const Board board = start_board();
    const Position move = first_legal_move(board, Player::Black);
    PathHistoryRecord record = make_empty_path_history(10, Player::Black);
    append_path_step(record, move_step(move.row, move.col));

    const std::vector<float> input =
        encode_training_variant_input(board, Player::Black, record, TrainingVariant::kPositionLastN, 3);
    KADOKA_REQUIRE(input.size() == 301 + 3 * 102);

    // 先頭 301 は局面の入力そのもの
    const std::vector<float> position = encode_state_input(board, Player::Black);
    KADOKA_REQUIRE(same_vector(std::vector<float>(input.begin(), input.begin() + 301), position));

    // 1 手目は枠 0 に入る。マスの one-hot と「自分」の印が立つ
    const std::size_t slot = 301;
    const std::size_t cell = move.row * 10 + move.col;
    KADOKA_REQUIRE(input[slot + cell] == 1.0f);
    KADOKA_REQUIRE(input[slot + 100] == 0.0f);   // pass の印は立たない
    KADOKA_REQUIRE(input[slot + 101] == 1.0f);   // 黒（局面の手番）が指した

    // 残りの枠（2 手ぶん）は 0 で埋める
    KADOKA_REQUIRE(all_zero(input, slot + 102, input.size()));
}

void test_last_n_marks_side_and_pass() {
    const Board board = start_board();
    const Position move = first_legal_move(board, Player::Black);
    PathHistoryRecord record = make_empty_path_history(10, Player::Black);
    append_path_step(record, move_step(move.row, move.col));  // 黒
    append_path_step(record, pass_step());                    // 白の pass

    // 白の視点: 直近 2 手。枠 0 は黒の着手（自分ではない）、枠 1 は白の pass（自分）
    const std::vector<float> input =
        encode_training_variant_input(board, Player::White, record, TrainingVariant::kPositionLastN, 2);
    const std::size_t slot0 = 301;
    const std::size_t slot1 = 301 + 102;
    const std::size_t cell = move.row * 10 + move.col;
    KADOKA_REQUIRE(input[slot0 + cell] == 1.0f);
    KADOKA_REQUIRE(input[slot0 + 101] == 0.0f);
    KADOKA_REQUIRE(input[slot1 + 100] == 1.0f);  // pass の印
    KADOKA_REQUIRE(input[slot1 + 101] == 1.0f);
}

void test_route_identity_tail() {
    const Board board = start_board();
    const Position move = first_legal_move(board, Player::Black);

    PathHistoryRecord empty = make_empty_path_history(10, Player::Black);
    PathHistoryRecord one = make_empty_path_history(10, Player::Black);
    append_path_step(one, move_step(move.row, move.col));
    PathHistoryRecord again = one;

    const std::vector<float> a =
        encode_training_variant_input(board, Player::Black, empty, TrainingVariant::kPositionRouteIdentity, 0);
    const std::vector<float> b =
        encode_training_variant_input(board, Player::Black, one, TrainingVariant::kPositionRouteIdentity, 0);
    const std::vector<float> c =
        encode_training_variant_input(board, Player::Black, again, TrainingVariant::kPositionRouteIdentity, 0);

    KADOKA_REQUIRE(a.size() == 365);
    // 先頭の局面の入力は同じ。経路の同一性の部分が違う
    KADOKA_REQUIRE(same_vector(std::vector<float>(a.begin(), a.begin() + 301),
                               std::vector<float>(b.begin(), b.begin() + 301)));
    KADOKA_REQUIRE(!same_vector(a, b));
    // 同じ経路なら同じ入力（決定的）
    KADOKA_REQUIRE(same_vector(b, c));
    // 経路の同一性のビットは 0 か 1 だけ
    for (std::size_t index = 301; index < b.size(); ++index) {
        KADOKA_REQUIRE(b[index] == 0.0f || b[index] == 1.0f);
    }
}

void test_same_position_different_route_is_distinguished_by_variant() {
    // 同じ局面でも、position-only は経路を見ず、last-N と route identity は経路で違う入力になる
    const Board board = start_board();
    const Position move = first_legal_move(board, Player::Black);
    PathHistoryRecord with_move = make_empty_path_history(10, Player::Black);
    append_path_step(with_move, move_step(move.row, move.col));
    const PathHistoryRecord empty = make_empty_path_history(10, Player::Black);

    const std::vector<float> only_a =
        encode_training_variant_input(board, Player::Black, empty, TrainingVariant::kPositionOnly, 0);
    const std::vector<float> only_b =
        encode_training_variant_input(board, Player::Black, with_move, TrainingVariant::kPositionOnly, 0);
    KADOKA_REQUIRE(same_vector(only_a, only_b));

    const std::vector<float> last_a =
        encode_training_variant_input(board, Player::Black, empty, TrainingVariant::kPositionLastN, 2);
    const std::vector<float> last_b =
        encode_training_variant_input(board, Player::Black, with_move, TrainingVariant::kPositionLastN, 2);
    KADOKA_REQUIRE(!same_vector(last_a, last_b));
}

void test_metadata_json_is_fixed() {
    KADOKA_REQUIRE(training_variant_metadata_json(TrainingVariant::kPositionOnly, 0) ==
                   "{\"variant\":\"kadoka.simple_learning.variant.position_only.v1\",\"last_n\":0,\"input_size\":301,\"route_identity\":\"none\"}");
    KADOKA_REQUIRE(training_variant_metadata_json(TrainingVariant::kPositionLastN, 4) ==
                   "{\"variant\":\"kadoka.simple_learning.variant.position_last_n.v1\",\"last_n\":4,\"input_size\":709,\"route_identity\":\"none\"}");
    KADOKA_REQUIRE(training_variant_metadata_json(TrainingVariant::kPositionRouteIdentity, 0) ==
                   "{\"variant\":\"kadoka.simple_learning.variant.position_route_identity.v1\",\"last_n\":0,\"input_size\":365,\"route_identity\":\"full\"}");
}

void test_invalid_inputs_are_rejected() {
    const Board board = start_board();
    const PathHistoryRecord record = make_empty_path_history(10, Player::Black);

    bool rejected = false;
    try {
        static_cast<void>(encode_training_variant_input(board, Player::Black, record, TrainingVariant::kPositionLastN, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    try {
        const PathHistoryRecord eight = make_empty_path_history(8, Player::Black);
        static_cast<void>(encode_training_variant_input(board, Player::Black, eight, TrainingVariant::kPositionOnly, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_names_round_trip_and_unknown_is_rejected();
        test_combination_rules();
        test_input_sizes();
        test_position_only_is_the_existing_input();
        test_last_n_layout_and_padding();
        test_last_n_marks_side_and_pass();
        test_route_identity_tail();
        test_same_position_different_route_is_distinguished_by_variant();
        test_metadata_json_is_fixed();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "simple learning training variant tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning training variant tests passed\n";
    return 0;
}
