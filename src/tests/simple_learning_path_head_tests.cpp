#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/path_heads.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace {

// 盤面を転置（D4 の Transpose）した盤面を作る。family が同じ局面の検査に使う
Board transpose_board(const Board& board) {
    const std::size_t n = board.size();
    Board out(n);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            out.set(Position{row, col}, Cell::Empty);
        }
    }
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            const Position from{row, col};
            out.set(map_position_under_symmetry(BoardSymmetry::Transpose, from, n), board.at(from));
        }
    }
    return out;
}

// 開始局面（10x10）。同じ盤面の異なる経路を作る元になる
Board start_board() {
    Board board(kBoardSize10);
    board.reset();
    return board;
}

// 手番の合法手のうち先頭を最善手にする（make_training_example は合法な添字を要求する）
std::vector<std::size_t> first_legal_best(const Board& board, Player side) {
    const std::vector<Position> moves = rules::legal_moves(board, side);
    return {moves.front().row * kBoardSize10 + moves.front().col};
}

// 同じ盤面・同じ手番に、異なる経路と異なる目標（履歴で揺れる教師）を付けた fixture
std::vector<PathExample> same_board_fixture() {
    const Board board = start_board();
    const std::vector<std::size_t> best = first_legal_best(board, Player::Black);
    std::vector<PathExample> examples;
    examples.push_back(make_path_example(board, Player::Black, best, 0.8, {}));
    examples.push_back(make_path_example(board, Player::Black, best, -0.8, {44, 55}));
    examples.push_back(make_path_example(board, Player::Black, best, 0.0, {kPassIndex, 55, kPassIndex}));
    return examples;
}

// 同じ family の群（同じ盤面、転置した盤面）と、手番だけが違う別 family の 1 例を含む fixture
std::vector<PathExample> mixed_fixture() {
    const Board board = start_board();
    const Board flipped = transpose_board(board);
    std::vector<PathExample> examples = same_board_fixture();
    examples.push_back(make_path_example(flipped, Player::Black, first_legal_best(flipped, Player::Black), 0.3, {33}));
    examples.push_back(make_path_example(flipped, Player::Black, first_legal_best(flipped, Player::Black), -0.3, {}));
    examples.push_back(make_path_example(board, Player::White, first_legal_best(board, Player::White), 0.1, {55}));
    return examples;
}

// 経路の特徴の順序に依らない比較用の合計（並べ替えの検査）
double path_sum(const std::vector<PathExample>& examples) {
    double sum = 0.0;
    for (const PathExample& example : examples) {
        for (float value : example.path) {
            sum += static_cast<double>(value);
        }
    }
    return sum;
}

// 経路の特徴を1次元に並べたもの（並べ替えの検査で、要素の多重集合を比べる）
std::vector<float> path_values(const std::vector<PathExample>& examples) {
    std::vector<float> values;
    for (const PathExample& example : examples) {
        values.insert(values.end(), example.path.begin(), example.path.end());
    }
    return values;
}

void test_path_features_are_encoded_from_history_only() {
    const PathFeatures empty = encode_path_features({});
    for (float value : empty) {
        KADOKA_REQUIRE(value == 0.0f);
    }
    const PathFeatures features = encode_path_features({44, kPassIndex});
    KADOKA_REQUIRE(std::abs(features[0] - 0.02f) < 1e-6f);
    KADOKA_REQUIRE(std::abs(features[1] - 0.1f) < 1e-6f);
    KADOKA_REQUIRE(features[2] == 1.0f);
    KADOKA_REQUIRE(std::abs(features[3] - 1.0f) < 1e-6f);
    bool rejected = false;
    try {
        (void)encode_path_features({kPassIndex + 1});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_family_id_is_shared_by_transposed_positions_and_splits_sides() {
    const Board board = start_board();
    const std::uint64_t id = transposition_family_id(board, Player::Black);
    KADOKA_REQUIRE(id == transposition_family_id(transpose_board(board), Player::Black));
    KADOKA_REQUIRE(id != transposition_family_id(board, Player::White));
}

void test_transposition_group_collects_same_family_with_different_histories() {
    const std::vector<PathExample> examples = mixed_fixture();
    const auto groups = group_by_transposition(examples);
    // 転置した盤面は D4 で同じ family なので、同じ盤面の 3 例と合わせて 5 例の群になる。手番が違う 1 例は別の群
    KADOKA_REQUIRE(groups.size() == 2);
    std::vector<std::size_t> sizes;
    for (const auto& [family_id, members] : groups) {
        (void)family_id;
        sizes.push_back(members.size());
    }
    KADOKA_REQUIRE((sizes[0] == 5 && sizes[1] == 1) || (sizes[0] == 1 && sizes[1] == 5));
    const TranspositionStats stats = transposition_stats(examples, std::vector<double>(examples.size(), 0.0));
    KADOKA_REQUIRE(stats.multi_history_group_count == 1);
}

void test_state_value_is_path_invariant_and_residual_is_path_only() {
    const std::vector<PathExample> examples = same_board_fixture();
    const Network network = initialize_network(7);
    // 同じ盤面なら、経路が違っても State の value は同じ（ビット一致）
    const double first = state_value(network, examples[0]);
    for (const PathExample& example : examples) {
        KADOKA_REQUIRE(state_value(network, example) == first);
    }
    // 残差が無ければ path-aware の value も State と同じ
    const PathResidualHead zero{};
    for (const PathExample& example : examples) {
        KADOKA_REQUIRE(path_aware_value(network, zero, example) == state_value(network, example));
    }
    // 残差があれば経路で value が変わる
    PathResidualHead head;
    head.weight = {0.5f, 0.0f, 0.0f, 0.0f};
    head.bias = 0.0f;
    KADOKA_REQUIRE(path_aware_value(network, head, examples[1]) != path_aware_value(network, head, examples[0]));
}

void test_residual_training_keeps_state_fixed_and_reduces_transposition_variance() {
    const std::vector<PathExample> examples = same_board_fixture();
    const Network network = initialize_network(11);

    PathHeadOptions plain;
    plain.learning_rate = 0.05f;
    plain.epochs = 300;
    plain.path_penalty = 0.0f;
    plain.consistency_weight = 0.0f;
    PathResidualHead free_head;
    const PathHeadReport free_report = train_path_residual(network, examples, free_head, plain);

    // 同じ盤面は State が一致するので、学習前の群内のばらつきは 0
    KADOKA_REQUIRE(free_report.before.multi_history_group_count == 1);
    KADOKA_REQUIRE(free_report.before.mean_variance == 0.0);
    // 目標が履歴で揺れるので、一致の罰則が無いと学習後は群内のばらつきが残る
    KADOKA_REQUIRE(free_report.after.mean_variance > 0.0);

    PathHeadOptions consistent = plain;
    consistent.consistency_weight = 5.0f;
    PathResidualHead tied_head;
    const PathHeadReport tied_report = train_path_residual(network, examples, tied_head, consistent);
    KADOKA_REQUIRE(tied_report.after.mean_variance < free_report.after.mean_variance);

    KADOKA_REQUIRE(free_report.epoch_loss.size() == plain.epochs);
    KADOKA_REQUIRE(free_report.epoch_loss.back() <= free_report.epoch_loss.front());
}

void test_residual_training_is_deterministic() {
    const std::vector<PathExample> examples = mixed_fixture();
    const Network network = initialize_network(3);
    PathHeadOptions options;
    options.epochs = 20;
    options.path_penalty = 0.1f;
    options.consistency_weight = 1.0f;
    PathResidualHead first;
    PathResidualHead second;
    (void)train_path_residual(network, examples, first, options);
    (void)train_path_residual(network, examples, second, options);
    KADOKA_REQUIRE(first.bias == second.bias);
    for (std::size_t k = 0; k < kPathFeatureSize; ++k) {
        KADOKA_REQUIRE(first.weight[k] == second.weight[k]);
    }
}

void test_history_dropout_is_seeded_and_zeroes_paths() {
    std::vector<PathExample> all = mixed_fixture();
    std::vector<PathExample> none = mixed_fixture();
    std::vector<PathExample> copy = mixed_fixture();
    KADOKA_REQUIRE(apply_history_dropout(all, 5, 1.0) == all.size());
    for (const PathExample& example : all) {
        for (float value : example.path) {
            KADOKA_REQUIRE(value == 0.0f);
        }
    }
    KADOKA_REQUIRE(apply_history_dropout(none, 5, 0.0) == 0);
    KADOKA_REQUIRE(path_values(none) == path_values(copy));
    // 同じ seed なら同じ例が落ちる
    std::vector<PathExample> again = mixed_fixture();
    std::vector<PathExample> once = mixed_fixture();
    (void)apply_history_dropout(again, 9, 0.5);
    (void)apply_history_dropout(once, 9, 0.5);
    KADOKA_REQUIRE(path_values(again) == path_values(once));

    bool rejected = false;
    try {
        (void)apply_history_dropout(again, 9, 1.5);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

void test_history_shuffle_control_permutes_paths_only() {
    std::vector<PathExample> examples = mixed_fixture();
    const std::vector<PathExample> original = mixed_fixture();
    const double before_sum = path_sum(examples);
    shuffle_path_histories(examples, 21);
    // 経路の多重集合は同じ。盤面・family・目標は動かない
    KADOKA_REQUIRE(std::abs(path_sum(examples) - before_sum) < 1e-9);
    bool moved = false;
    for (std::size_t index = 0; index < examples.size(); ++index) {
        KADOKA_REQUIRE(examples[index].family_id == original[index].family_id);
        KADOKA_REQUIRE(examples[index].state.value_target == original[index].state.value_target);
        KADOKA_REQUIRE(examples[index].state.input == original[index].state.input);
        if (examples[index].path != original[index].path) {
            moved = true;
        }
    }
    KADOKA_REQUIRE(moved);
}

void test_invalid_inputs_are_rejected() {
    const Network network = initialize_network(1);
    PathResidualHead head;
    PathHeadOptions options;
    const std::vector<PathExample> examples = same_board_fixture();

    auto expect_throw = [&](auto&& action) {
        bool thrown = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            thrown = true;
        }
        KADOKA_REQUIRE(thrown);
    };
    expect_throw([&] { (void)train_path_residual(network, {}, head, options); });
    PathHeadOptions zero_rate = options;
    zero_rate.learning_rate = 0.0f;
    expect_throw([&] { (void)train_path_residual(network, examples, head, zero_rate); });
    PathHeadOptions no_epoch = options;
    no_epoch.epochs = 0;
    expect_throw([&] { (void)train_path_residual(network, examples, head, no_epoch); });
    PathHeadOptions negative = options;
    negative.consistency_weight = -1.0f;
    expect_throw([&] { (void)train_path_residual(network, examples, head, negative); });
    expect_throw([&] { (void)transposition_stats(examples, {0.0}); });
}

}  // namespace

int main() {
    try {
        test_path_features_are_encoded_from_history_only();
        test_family_id_is_shared_by_transposed_positions_and_splits_sides();
        test_transposition_group_collects_same_family_with_different_histories();
        test_state_value_is_path_invariant_and_residual_is_path_only();
        test_residual_training_keeps_state_fixed_and_reduces_transposition_variance();
        test_residual_training_is_deterministic();
        test_history_dropout_is_seeded_and_zeroes_paths();
        test_history_shuffle_control_permutes_paths_only();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "simple learning path head tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning path head tests passed\n";
    return 0;
}
