#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/path_heads.hpp"
#include "simple_learning/state_representation.hpp"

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

// 2 つの入力ベクトルが同じ値（ビット一致に近い比較）かを返す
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

// 先頭から n 個を取り出す（局面の入力の部分との比較に使う）
std::vector<float> head_of(const std::vector<float>& values, std::size_t n) {
    return std::vector<float>(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(n));
}

// 局面の入力（position-only の正解）を既存の encode_position から取る
std::vector<float> position_input(const Board& board, Player side) {
    const EncodedPosition encoded = encode_position(board, side);
    return std::vector<float>(encoded.input.begin(), encoded.input.end());
}

void test_dimensions_match_representation() {
    KADOKA_REQUIRE(state_input_size(StateRepresentation::kPositionOnly) == kInputSize);
    KADOKA_REQUIRE(state_input_size(StateRepresentation::kPositionOnly) == 301);
    KADOKA_REQUIRE(state_input_size(StateRepresentation::kHistoryAware) == kHistoryAwareInputSize);
    KADOKA_REQUIRE(kHistoryAwareInputSize == 305);

    const Board board = start_board();
    const PathHistory history{44, 45};
    KADOKA_REQUIRE(encode_state_input(board, Player::Black).size() == 301);
    KADOKA_REQUIRE(encode_state_input(board, Player::Black, history, StateRepresentation::kPositionOnly).size() == 301);
    KADOKA_REQUIRE(encode_state_input(board, Player::Black, history, StateRepresentation::kHistoryAware).size() == 305);
}

void test_position_only_is_unchanged_and_default() {
    const Board board = start_board();
    const std::vector<float> expected = position_input(board, Player::Black);

    // 既定の引数（履歴なし・position-only）は既存の入力と一致する
    KADOKA_REQUIRE(same_vector(encode_state_input(board, Player::Black), expected));
    KADOKA_REQUIRE(same_vector(
        encode_state_input(board, Player::Black, {}, StateRepresentation::kPositionOnly), expected));

    // 手番が違えば、既存の入力と同じく別の入力になる（視点の側が入る）
    KADOKA_REQUIRE(!same_vector(encode_state_input(board, Player::White), expected));
}

void test_position_only_ignores_history() {
    const Board board = start_board();
    const std::vector<float> base = encode_state_input(board, Player::Black, {}, StateRepresentation::kPositionOnly);
    const std::vector<PathHistory> histories{{44}, {44, kPassIndex}, {19, 20, 21, 22}};
    for (const PathHistory& history : histories) {
        KADOKA_REQUIRE(same_vector(
            encode_state_input(board, Player::Black, history, StateRepresentation::kPositionOnly), base));
    }
}

void test_history_aware_keeps_position_prefix_and_appends_path_features() {
    const Board board = start_board();
    const std::vector<float> expected_prefix = position_input(board, Player::Black);

    // 空の経路は、局面の入力の後ろに 0 が 4 個並ぶ
    const std::vector<float> empty_history =
        encode_state_input(board, Player::Black, {}, StateRepresentation::kHistoryAware);
    KADOKA_REQUIRE(same_vector(head_of(empty_history, kInputSize), expected_prefix));
    for (std::size_t index = kInputSize; index < kHistoryAwareInputSize; ++index) {
        KADOKA_REQUIRE(empty_history[index] == 0.0f);
    }

    // 経路の後ろの 4 次元は encode_path_features と一致する
    const PathHistory history{44, kPassIndex};
    const std::vector<float> with_history =
        encode_state_input(board, Player::Black, history, StateRepresentation::kHistoryAware);
    const PathFeatures path = encode_path_features(history);
    KADOKA_REQUIRE(same_vector(head_of(with_history, kInputSize), expected_prefix));
    for (std::size_t index = 0; index < kPathFeatureSize; ++index) {
        KADOKA_REQUIRE(with_history[kInputSize + index] == path[index]);
    }
}

void test_history_changes_history_aware_input_only_when_present() {
    const Board board = start_board();
    const std::vector<float> position_only = encode_state_input(board, Player::Black);
    const std::vector<float> empty_aware =
        encode_state_input(board, Player::Black, {}, StateRepresentation::kHistoryAware);
    const std::vector<float> one_move =
        encode_state_input(board, Player::Black, {44}, StateRepresentation::kHistoryAware);

    // 空の経路と経路ありでは history-aware の入力が変わる
    KADOKA_REQUIRE(!same_vector(empty_aware, one_move));
    // 経路なしの history-aware は、局面の部分だけなら position-only と同じ
    KADOKA_REQUIRE(same_vector(head_of(empty_aware, kInputSize), position_only));
}

void test_same_board_different_history_is_distinguished() {
    const Board board = start_board();
    // 同じ盤面・同じ手番。長さ・直前の手が違う経路は、history-aware で区別できる
    const std::vector<float> a =
        encode_state_input(board, Player::Black, {44}, StateRepresentation::kHistoryAware);
    const std::vector<float> b =
        encode_state_input(board, Player::Black, {45}, StateRepresentation::kHistoryAware);
    const std::vector<float> c =
        encode_state_input(board, Player::Black, {44, 45}, StateRepresentation::kHistoryAware);
    KADOKA_REQUIRE(!same_vector(a, b));
    KADOKA_REQUIRE(!same_vector(a, c));
    KADOKA_REQUIRE(!same_vector(b, c));

    // 同じ盤面なので、どれも局面の部分（先頭 301）は同じ
    KADOKA_REQUIRE(same_vector(head_of(a, kInputSize), head_of(c, kInputSize)));

    // position-only では、どの経路でも同じ入力（区別できない）
    KADOKA_REQUIRE(same_vector(
        encode_state_input(board, Player::Black, {44}, StateRepresentation::kPositionOnly),
        encode_state_input(board, Player::Black, {45}, StateRepresentation::kPositionOnly)));
}

void test_encoding_is_deterministic() {
    const Board board = start_board();
    const PathHistory history{44, 45, kPassIndex};
    for (StateRepresentation representation :
         {StateRepresentation::kPositionOnly, StateRepresentation::kHistoryAware}) {
        const std::vector<float> first = encode_state_input(board, Player::White, history, representation);
        const std::vector<float> second = encode_state_input(board, Player::White, history, representation);
        KADOKA_REQUIRE(same_vector(first, second));
    }
}

void test_representation_name_round_trips() {
    for (StateRepresentation representation :
         {StateRepresentation::kPositionOnly, StateRepresentation::kHistoryAware}) {
        const std::string name(state_representation_name(representation));
        KADOKA_REQUIRE(parse_state_representation(name) == representation);
    }
    KADOKA_REQUIRE(state_representation_name(StateRepresentation::kPositionOnly) ==
                   kStateRepresentationPositionOnlyV1);
    KADOKA_REQUIRE(state_representation_name(StateRepresentation::kHistoryAware) ==
                   kStateRepresentationHistoryAwareV1);

    bool rejected = false;
    try {
        (void)parse_state_representation("kadoka.unknown.v9");
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_invalid_inputs_are_rejected() {
    // 盤面の一辺が 10 でない時は、どちらの表現でも拒否する
    const Board small(8);
    for (StateRepresentation representation :
         {StateRepresentation::kPositionOnly, StateRepresentation::kHistoryAware}) {
        bool rejected = false;
        try {
            (void)encode_state_input(small, Player::Black, {}, representation);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    // history-aware は範囲外の経路の添字を拒否する（position-only は経路を読まない）
    const Board board = start_board();
    bool rejected = false;
    try {
        (void)encode_state_input(board, Player::Black, {kPassIndex + 1}, StateRepresentation::kHistoryAware);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_dimensions_match_representation();
        test_position_only_is_unchanged_and_default();
        test_position_only_ignores_history();
        test_history_aware_keeps_position_prefix_and_appends_path_features();
        test_history_changes_history_aware_input_only_when_present();
        test_same_board_different_history_is_distinguished();
        test_encoding_is_deterministic();
        test_representation_name_round_trips();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "simple learning state representation tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning state representation tests passed\n";
    return 0;
}
