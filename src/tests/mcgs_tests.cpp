#include <cstdint>
#include <exception>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/mcgs.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/tuned_tree.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::mcgs;

namespace {

// 盤面の大きさごとの開始局面（合成データ）
Board start_board(std::size_t size) {
    Board board(size);
    board.reset();
    return board;
}

// MCGS の設定（合成データだけを使う）。prior と value は既定
McgsConfig make_config(std::uint64_t limit, std::uint64_t seed, bool merge, bool symmetry) {
    McgsConfig config;
    config.playout_limit = limit;
    config.seed = seed;
    config.merge_transpositions = merge;
    config.use_symmetry = symmetry;
    return config;
}

// 木探索（Tuned Tree）と同じ入力で比べるための設定
tuned_tree::TunedTreeConfig make_tuned_config(std::uint64_t limit, std::uint64_t seed) {
    tuned_tree::TunedTreeConfig config;
    config.playout_limit = limit;
    config.seed = seed;
    return config;
}

// 木と同じ条件（統合なし・対称なし／統合なし・対称あり）の時、Tuned Tree と根の成績・手・ノード数が一致する
void test_tree_mode_matches_tuned_tree() {
    for (const std::size_t size : {6u, 8u}) {
        for (const std::uint64_t seed : {1ULL, 7ULL, 12345ULL}) {
            const tuned_tree::TunedTreeSearchResult tuned = tuned_tree::run_tuned_tree_search(
                start_board(size), Player::Black, RulesetIdentity{}, make_tuned_config(300, seed));
            for (const bool symmetry : {false, true}) {
                const McgsSearchResult tree = run_mcgs_search(
                    start_board(size), Player::Black, RulesetIdentity{}, make_config(300, seed, false, symmetry));

                KADOKA_REQUIRE(tuned.best_move.has_value());
                KADOKA_REQUIRE(tree.best_move == tuned.best_move);
                KADOKA_REQUIRE(tree.root_moves.size() == tuned.root_moves.size());
                for (std::size_t i = 0; i < tuned.root_moves.size(); ++i) {
                    KADOKA_REQUIRE(tree.root_moves[i].move == tuned.root_moves[i].move);
                    KADOKA_REQUIRE(tree.root_moves[i].visits == tuned.root_moves[i].visits);
                    KADOKA_REQUIRE(tree.root_moves[i].value == tuned.root_moves[i].value);
                    KADOKA_REQUIRE(tree.root_moves[i].variance == tuned.root_moves[i].variance);
                }
                KADOKA_REQUIRE(tree.metrics.root_visits == tuned.metrics.root_visits);
                KADOKA_REQUIRE(tree.metrics.node_count == tuned.metrics.node_count);
                KADOKA_REQUIRE(tree.metrics.expansions == tuned.metrics.expansions);
                KADOKA_REQUIRE(tree.metrics.max_depth == tuned.metrics.max_depth);
                KADOKA_REQUIRE(tree.metrics.transposition_hits == 0);
                KADOKA_REQUIRE(tree.metrics.edge_count + 1 == tree.metrics.node_count);
                KADOKA_REQUIRE(tree.metrics.shared_nodes == 0);
            }
        }
    }
}

// 統合すると、同じ試行数でもノード数が木より少なく、統合の命中が起きる（6x6 の開始局面）
void test_merge_shares_nodes() {
    const std::uint64_t limit = 600;
    const McgsSearchResult tree = run_mcgs_search(
        start_board(6), Player::Black, RulesetIdentity{}, make_config(limit, 3, false, false));
    const McgsSearchResult dag = run_mcgs_search(
        start_board(6), Player::Black, RulesetIdentity{}, make_config(limit, 3, true, false));
    const McgsSearchResult dag_sym = run_mcgs_search(
        start_board(6), Player::Black, RulesetIdentity{}, make_config(limit, 3, true, true));

    // 比較の要約（合成の 6x6 開始局面・試行 600 回）。doc/mcgs.md の数値の出典
    std::cout << "mcgs 6x6 600 playouts: tree_nodes=" << tree.metrics.node_count
              << " dag_nodes=" << dag.metrics.node_count << " dag_sym_nodes=" << dag_sym.metrics.node_count
              << " dag_hits=" << dag.metrics.transposition_hits << " dag_shared=" << dag.metrics.shared_nodes
              << " dag_sym_hits=" << dag_sym.metrics.transposition_hits
              << " dag_sym_canon=" << dag_sym.metrics.canonicalizations << '\n';
    KADOKA_REQUIRE(dag.metrics.playouts == limit);
    KADOKA_REQUIRE(dag.metrics.root_visits == limit);
    KADOKA_REQUIRE(dag.metrics.transposition_hits > 0);
    KADOKA_REQUIRE(dag.metrics.node_count < tree.metrics.node_count);
    KADOKA_REQUIRE(dag.metrics.shared_nodes > 0);
    // 対称を足すと、同一視が増えるのでノードはさらに少なくなるか同じ
    KADOKA_REQUIRE(dag_sym.metrics.node_count <= dag.metrics.node_count);
    KADOKA_REQUIRE(dag_sym.metrics.canonicalizations > 0);
    // 統合しても、展開の回数（辺の数）は木の展開の回数と同じ規模になる（辺は親ごとに張る）
    KADOKA_REQUIRE(dag.metrics.expansions == dag.metrics.edge_count);
}

// 統合の有無・対称の有無によらず、グラフの不変条件（非循環・訪問数の整合）が守られる（検査は探索の中で行う）
void test_invariants_hold_across_seeds() {
    for (const std::size_t size : {6u, 8u}) {
        for (std::uint64_t seed = 1; seed <= 4; ++seed) {
            for (const bool symmetry : {false, true}) {
                // 例外が出なければ、探索の最後の不変条件の検査に通っている
                const McgsSearchResult result = run_mcgs_search(
                    start_board(size), Player::Black, RulesetIdentity{}, make_config(400, seed, true, symmetry));
                KADOKA_REQUIRE(result.best_move.has_value());
                KADOKA_REQUIRE(result.metrics.root_visits == 400);
            }
        }
    }
}

// グラフを直接組み立て、多親の辺を作り、非循環の前提（石数が 1 増える）を外れる辺を拒否する
void test_multi_parent_and_no_cycle() {
    McgsGraph graph(true, 6, RulesetIdentity{});
    const auto root = graph.intern("root", Player::Black, 4);
    const auto left = graph.intern("left", Player::White, 5);
    const auto right = graph.intern("right", Player::White, 5);
    const auto joined = graph.intern("joined", Player::Black, 6);
    KADOKA_REQUIRE(!root.second && !left.second && !right.second && !joined.second);
    // 同じ鍵は同じノードになる（統合）
    KADOKA_REQUIRE(graph.intern("joined", Player::Black, 6).second);
    KADOKA_REQUIRE(graph.intern("joined", Player::Black, 6).first == joined.first);

    graph.add_edge(root.first, Position{0, 1}, left.first);
    graph.add_edge(root.first, Position{0, 2}, right.first);
    graph.add_edge(left.first, Position{1, 1}, joined.first);
    graph.add_edge(right.first, Position{1, 2}, joined.first);
    // 同じ着手を二度足しても辺は増えない
    KADOKA_REQUIRE(graph.add_edge(root.first, Position{0, 1}, left.first) == 0);

    // 石数が増えない辺（循環の前提が崩れる辺）は拒否する
    bool rejected = false;
    try {
        graph.add_edge(joined.first, Position{2, 2}, root.first);
    } catch (const std::logic_error&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 訪問数を手で与えて、根から 2 経路で合流する対局結果を加える
    graph.node_mut(root.first).edges[0].visits = 1;
    graph.node_mut(root.first).edges[1].visits = 1;
    graph.node_mut(left.first).edges[0].visits = 1;
    graph.node_mut(right.first).edges[0].visits = 1;
    graph.record_path({root.first, left.first, joined.first}, 4, GameVariant::Standard);
    graph.record_path({root.first, right.first, joined.first}, -2, GameVariant::Standard);
    std::string reason;
    KADOKA_REQUIRE(graph.check_invariants(reason));
    // 子の訪問数と入ってくる辺の訪問数の合計がずれると、検査が落ちる
    McgsGraph broken = graph;
    broken.node_mut(joined.first).stats.visits = 1;
    broken.node_mut(joined.first).stats.wins = 1;
    KADOKA_REQUIRE(!broken.check_invariants(reason));
    KADOKA_REQUIRE(graph.count_shared_nodes() == 1);
    KADOKA_REQUIRE(graph.count_edges() == 4);
}

// 手番が違えば盤面が同じでも別の鍵になる（パス後の手番を取り違えない）
void test_side_is_part_of_key() {
    const Board board = start_board(6);
    const std::string black = serialize_position_identity(make_position_identity(board, Player::Black, RulesetIdentity{}));
    const std::string white = serialize_position_identity(make_position_identity(board, Player::White, RulesetIdentity{}));
    KADOKA_REQUIRE(black != white);
    KADOKA_REQUIRE(position_identity_hash(make_position_identity(board, Player::Black, RulesetIdentity{})) !=
                   position_identity_hash(make_position_identity(board, Player::White, RulesetIdentity{})));
}

// 相手がパスした後の辺（手番が変わらない辺）を含む局面で、探索が不変条件を守り、パス辺を数える
void test_pass_edges_keep_invariants() {
    std::mt19937_64 rng(2026);
    bool found = false;
    for (int game = 0; game < 400 && !found; ++game) {
        Board board = start_board(6);
        Player side = Player::Black;
        for (int ply = 0; ply < 60 && !found; ++ply) {
            const std::vector<Position> legal = rules::legal_moves(board, side);
            if (legal.empty()) {
                break;
            }
            // 指した後、相手に合法手が無ければ同じ側がもう一度打つ（パス相当の辺）
            for (const Position move : legal) {
                Board after = board;
                rules::apply_move(after, move, side);
                if (!rules::has_legal_move(after, opponent(side)) && rules::has_legal_move(after, side)) {
                    // 直前の局面を根にして探索する
                    const McgsSearchResult result = run_mcgs_search(
                        board, side, RulesetIdentity{}, make_config(300, 5, true, true));
                    KADOKA_REQUIRE(result.metrics.pass_edges >= 1);
                    found = true;
                    break;
                }
            }
            const std::uint64_t pick = std::uniform_int_distribution<std::uint64_t>(0, legal.size() - 1)(rng);
            rules::apply_move(board, legal[pick], side);
            const Player next = rules::has_legal_move(board, opponent(side)) ? opponent(side) : side;
            side = next;
        }
    }
    KADOKA_REQUIRE(found);
}

// 合法手が無い根は探索しない（best_move は空）
void test_no_legal_move_root() {
    // 空きマスの無い盤面は、両者とも合法手が無い（Board(6) は開始局面を置くので、全マスを埋める）
    Board empty(6);
    for (std::size_t row = 0; row < 6; ++row) {
        for (std::size_t col = 0; col < 6; ++col) {
            empty.set(Position{row, col}, Cell::Black);
        }
    }
    const McgsSearchResult result = run_mcgs_search(empty, Player::Black, RulesetIdentity{}, make_config(50, 1, true, true));
    KADOKA_REQUIRE(!result.best_move.has_value());
    KADOKA_REQUIRE(result.metrics.root_visits == 0);
}

// 試行上限が 0 なら拒否する
void test_rejects_zero_limit() {
    bool rejected = false;
    try {
        static_cast<void>(run_mcgs_search(start_board(6), Player::Black, RulesetIdentity{}, make_config(0, 1, true, true)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_tree_mode_matches_tuned_tree();
        test_merge_shares_nodes();
        test_invariants_hold_across_seeds();
        test_multi_parent_and_no_cycle();
        test_side_is_part_of_key();
        test_pass_edges_keep_invariants();
        test_no_legal_move_root();
        test_rejects_zero_limit();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "mcgs tests: OK\n";
    return 0;
}
