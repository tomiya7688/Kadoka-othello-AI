#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/pure_tree.hpp"
#include "kadoka_othello/pure_tree_ai.hpp"
#include "kadoka_othello/rules.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 勝敗規則の識別子を作る（合成データ）
RulesetIdentity standard_rules(GameVariant variant = GameVariant::Standard) {
    RulesetIdentity rules;
    rules.variant = variant;
    return rules;
}

// 木の根に使う開始局面の同一性（合成データ）
PositionIdentity start_identity(std::size_t size, Player side = Player::Black, GameVariant variant = GameVariant::Standard) {
    Board board(size);
    board.reset();
    return make_position_identity(board, side, standard_rules(variant));
}

// 合法手を1手指した後の同一性（合成データ。手番は相手へ移る）
PositionIdentity after_move(const PositionIdentity& from, Position move, GameVariant variant = GameVariant::Standard) {
    Board board(from.board_size);
    for (std::size_t row = 0; row < from.board_size; ++row) {
        for (std::size_t col = 0; col < from.board_size; ++col) {
            const char c = from.board[row * from.board_size + col];
            board.set(Position{row, col}, c == 'B' ? Cell::Black : (c == 'W' ? Cell::White : Cell::Empty));
        }
    }
    const bool applied = rules::apply_move(board, move, from.side_to_move);
    if (!applied) {
        throw std::invalid_argument("test move must be legal");
    }
    const Player next = from.side_to_move == Player::Black ? Player::White : Player::Black;
    return make_position_identity(board, next, standard_rules(variant));
}

// 同じ局面を、盤面の1マス書き換えで作る（合成データ。未知局面を作るのに使う）
PositionIdentity with_cell(PositionIdentity base, std::size_t row, std::size_t col, char value) {
    base.board[row * base.board_size + col] = value;
    return base;
}

// 入力局面（CoreStateView）を作る。board は呼び出し側が生存期間を保証する
AIInput input_for(const Board& board, Player side, GameVariant variant = GameVariant::Standard) {
    AIInput input;
    input.board = &board;
    input.side_to_move = side;
    input.rules = standard_rules(variant);
    return input;
}

// 盤面を作る（合成データ）
Board board_from(const PositionIdentity& identity) {
    Board board(identity.board_size);
    for (std::size_t row = 0; row < identity.board_size; ++row) {
        for (std::size_t col = 0; col < identity.board_size; ++col) {
            const char c = identity.board[row * identity.board_size + col];
            board.set(Position{row, col}, c == 'B' ? Cell::Black : (c == 'W' ? Cell::White : Cell::Empty));
        }
    }
    return board;
}

// 開始局面の合法手それぞれに子を作り、訪問数を指定どおりに与えた木を作る（合成データ）
// visits_per_move[i] は legal[i] の子に加える対局数。結果は全て石差 +4（黒勝ち）とする
PureTree tree_with_visits(std::size_t size, const std::vector<std::size_t>& visits_per_move) {
    const PositionIdentity root = start_identity(size);
    Board board = board_from(root);
    const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(legal.size() == visits_per_move.size());
    PureTree tree(root);
    for (std::size_t i = 0; i < legal.size(); ++i) {
        const PureTreeNodeId child = tree.add_child(kPureTreeRootId, legal[i], after_move(root, legal[i]));
        for (std::size_t n = 0; n < visits_per_move[i]; ++n) {
            tree.record_result(child, 4);
        }
    }
    return tree;
}

// 木のある局面では、訪問数が最も多い子の手を指し、診断は tree を返す
void test_prefers_most_visited_child() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const PositionIdentity root = start_identity(size);
        Board board = board_from(root);
        const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
        KADOKA_REQUIRE(legal.size() >= 2);

        // 最後の合法手に最も多い訪問を与える
        std::vector<std::size_t> visits(legal.size(), 1);
        visits.back() = 5;
        PureTreeAI ai(tree_with_visits(size, visits), 7);

        const AIInput input = input_for(board, Player::Black);
        const AIOutput output = ai.think(input);
        const std::optional<Position> move = ai_output_selected_move(output);
        KADOKA_REQUIRE(move.has_value());
        KADOKA_REQUIRE(*move == legal.back());

        const AIInspection inspection = ai.inspect(input);
        KADOKA_REQUIRE(inspection.diagnostics.size() == 2);
        KADOKA_REQUIRE(inspection.diagnostics[0].key == "pure_tree.source");
        KADOKA_REQUIRE(inspection.diagnostics[0].value == "tree");
        // 一致したノード（根）の訪問数は、全ての子に与えた対局数の合計
        std::size_t root_visits = 0;
        for (const std::size_t count : visits) root_visits += count;
        KADOKA_REQUIRE(inspection.diagnostics[1].value == std::to_string(root_visits));
        KADOKA_REQUIRE(ai_output_selected_move(inspection.output) == move);
    }
}

// 木に無い局面（盤面を1マス変えた局面）は fallback になり、その手は合法手である
void test_unknown_position_uses_fallback() {
    const PureTree tree = tree_with_visits(8, std::vector<std::size_t>(4, 3));
    PureTreeAI ai(tree, 1);

    // 開始局面の1マスを変えた、木に無い局面
    const PositionIdentity changed = with_cell(start_identity(8), 0, 0, 'B');
    const Board board = board_from(changed);
    const AIInput input = input_for(board, Player::Black);
    const std::vector<Position> legal = rules::legal_moves(board, Player::Black);

    const AIInspection inspection = ai.inspect(input);
    KADOKA_REQUIRE(inspection.diagnostics[0].value == "fallback");
    KADOKA_REQUIRE(inspection.diagnostics[1].value == "0");
    const std::optional<Position> move = ai_output_selected_move(inspection.output);
    KADOKA_REQUIRE(move.has_value());
    bool is_legal = false;
    for (const Position candidate : legal) {
        if (candidate == *move) is_legal = true;
    }
    KADOKA_REQUIRE(is_legal);
}

// 同じ seed と同じ入力列なら、fallback の手の並びは同じになる（固定 seed の再現性）
void test_fixed_seed_is_reproducible() {
    const PureTree tree(start_identity(8));
    const PositionIdentity changed = with_cell(start_identity(8), 0, 0, 'B');
    const Board board = board_from(changed);
    const AIInput input = input_for(board, Player::Black);

    PureTreeAI first(tree, 42);
    PureTreeAI second(tree, 42);
    for (int i = 0; i < 16; ++i) {
        const std::optional<Position> a = ai_output_selected_move(first.think(input));
        const std::optional<Position> b = ai_output_selected_move(second.think(input));
        KADOKA_REQUIRE(a == b);
    }
}

// 規則が違う入力（misère）は、同じ盤面でも木に当たらず fallback になる
void test_rules_mismatch_falls_back() {
    const PureTree tree = tree_with_visits(8, std::vector<std::size_t>(4, 3));
    PureTreeAI ai(tree, 3);
    const Board board = board_from(start_identity(8));
    const AIInput misere = input_for(board, Player::Black, GameVariant::Misere);
    const AIInspection inspection = ai.inspect(misere);
    KADOKA_REQUIRE(inspection.diagnostics[0].value == "fallback");
}

// 直列化して復元した木でも、同じ局面で同じ手を選ぶ（保存形式を通した運用）
void test_restored_tree_chooses_same_move() {
    const std::vector<std::size_t> visits{1, 2, 3, 4};
    const PureTree original = tree_with_visits(8, visits);
    const PureTree restored = PureTree::parse(original.serialize());

    const Board board = board_from(start_identity(8));
    const AIInput input = input_for(board, Player::Black);
    PureTreeAI from_original(original, 9);
    PureTreeAI from_restored(restored, 9);
    KADOKA_REQUIRE(ai_output_selected_move(from_original.think(input)) == ai_output_selected_move(from_restored.think(input)));
}

// 合法手が無い局面はパスになる（盤面が全て黒なので白も黒も打てない）
void test_pass_when_no_legal_move() {
    const PureTree tree(start_identity(6));
    PureTreeAI ai(tree, 5);
    Board full(6);
    for (std::size_t row = 0; row < 6; ++row) {
        for (std::size_t col = 0; col < 6; ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    const AIInput input = input_for(full, Player::White);
    const AIOutput output = ai.think(input);
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!ai_output_selected_move(output).has_value());
}

// invoke_ai 経由（パッケージ）でも木の手が返り、id は pure_tree になる
void test_runs_through_package() {
    const std::vector<std::size_t> visits{1, 1, 6, 1};
    PureTreeAI ai(tree_with_visits(8, visits), 2);
    KADOKA_REQUIRE(ai.id() == "pure_tree");

    const Board board = board_from(start_identity(8));
    const AIInput input = input_for(board, Player::Black);
    const AIOutput output = invoke_ai(AIPackage{&ai}, input);
    const std::vector<Position> legal = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(ai_output_selected_move(output) == legal[2]);
}

// 木を読み取り専用で返す（ノード数は根と子の合計）
void test_tree_accessor() {
    const PureTree tree = tree_with_visits(10, std::vector<std::size_t>(4, 1));
    const PureTreeAI ai(tree, 0);
    KADOKA_REQUIRE(ai.tree().node_count() == tree.node_count());
}

}  // namespace

int main() {
    try {
        test_prefers_most_visited_child();
        test_unknown_position_uses_fallback();
        test_fixed_seed_is_reproducible();
        test_rules_mismatch_falls_back();
        test_restored_tree_chooses_same_move();
        test_pass_when_no_legal_move();
        test_runs_through_package();
        test_tree_accessor();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "pure tree ai tests: OK\n";
    return 0;
}
