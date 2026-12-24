#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/tuned_tree.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::tuned_tree;

namespace {

// 盤面の大きさごとの開始局面（合成データ）。盤面は Board の初期配置をそのまま使う
Board start_board(std::size_t size) {
    Board board(size);
    board.reset();
    return board;
}

// 探索の設定（合成データだけを使う）。prior と value は既定（一様・無し）
TunedTreeConfig make_config(std::uint64_t limit, std::uint64_t seed) {
    TunedTreeConfig config;
    config.playout_limit = limit;
    config.seed = seed;
    return config;
}

// 同じ入力・同じ seed なら、結果と木の直列化が完全に一致する（決定性）
void test_deterministic_fixed_seed() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        const TunedTreeConfig config = make_config(200, 12345);
        const TunedTreeSearchResult first = run_tuned_tree_search(start_board(size), Player::Black, RulesetIdentity{}, config);
        const TunedTreeSearchResult second = run_tuned_tree_search(start_board(size), Player::Black, RulesetIdentity{}, config);

        KADOKA_REQUIRE(first.best_move.has_value());
        KADOKA_REQUIRE(first.best_move == second.best_move);
        KADOKA_REQUIRE(first.tree_text == second.tree_text);
        KADOKA_REQUIRE(first.metrics.playouts == second.metrics.playouts);
        KADOKA_REQUIRE(first.metrics.node_count == second.metrics.node_count);
    }
}

// 試行上限まで playout が行われ、根の訪問数は試行数と一致する（search limit と metrics）
void test_search_limit_and_metrics() {
    for (const std::size_t size : {6u, 8u, 10u}) {
        const std::uint64_t limit = 300;
        const TunedTreeSearchResult result =
            run_tuned_tree_search(start_board(size), Player::Black, RulesetIdentity{}, make_config(limit, 7));

        KADOKA_REQUIRE(result.metrics.playouts == limit);
        KADOKA_REQUIRE(result.metrics.root_visits == limit);
        KADOKA_REQUIRE(result.metrics.node_count > 1);
        KADOKA_REQUIRE(result.metrics.expansions + 1 == result.metrics.node_count);
        KADOKA_REQUIRE(result.metrics.max_depth >= 1);

        // 根の合法手ごとの訪問数の合計は試行数と一致し、全ての合法手が 1 回は展開される
        const std::vector<Position> legal = rules::legal_moves(start_board(size), Player::Black);
        KADOKA_REQUIRE(result.root_moves.size() == legal.size());
        std::uint64_t total = 0;
        for (const TunedTreeRootMove& move : result.root_moves) {
            KADOKA_REQUIRE(move.visits >= 1);
            total += move.visits;
        }
        KADOKA_REQUIRE(total == limit);
    }
}

// 選んだ手は根の合法手であり、訪問数が最大の手である
void test_best_move_is_most_visited_legal_move() {
    const TunedTreeSearchResult result =
        run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, make_config(400, 99));
    KADOKA_REQUIRE(result.best_move.has_value());

    bool found = false;
    std::uint64_t max_visits = 0;
    for (const TunedTreeRootMove& move : result.root_moves) {
        if (move.visits > max_visits) {
            max_visits = move.visits;
        }
        if (move.move == *result.best_move) {
            found = true;
        }
    }
    KADOKA_REQUIRE(found);
    for (const TunedTreeRootMove& move : result.root_moves) {
        if (move.move == *result.best_move) {
            KADOKA_REQUIRE(move.visits == max_visits);
        }
    }
}

// 合法手が無い根は探索せず、best_move を空にして返す
void test_no_legal_move_root() {
    Board board(6);
    // 白だけが石を持つ盤面は、黒に合法手が無い（合成データ。合法性は rules に従う）
    for (std::size_t row = 0; row < 6; ++row) {
        for (std::size_t col = 0; col < 6; ++col) {
            board.set(Position{row, col}, Cell::White);
        }
    }
    const TunedTreeSearchResult result = run_tuned_tree_search(board, Player::Black, RulesetIdentity{}, make_config(50, 3));
    KADOKA_REQUIRE(!result.best_move.has_value());
    KADOKA_REQUIRE(result.root_moves.empty());
    KADOKA_REQUIRE(result.metrics.playouts == 0);
}

// 試行上限 0 は拒否する
void test_rejects_zero_limit() {
    bool rejected = false;
    try {
        (void)run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, make_config(0, 1));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// PUCT の式：探索係数・prior・分散項の向きが期待どおり（pure function の確認）
void test_puct_score_terms() {
    TunedTreeConfig base = make_config(1, 1);
    base.exploration_c = 1.0;

    PureTreeStats child;
    child.visits = 10;
    child.wins = 5;
    child.draws = 0;
    child.losses = 5;

    // 同じ子でも、prior が大きい方が選択点数は大きい
    const double low_prior = puct_score(child, false, 100, 0.1, base);
    const double high_prior = puct_score(child, false, 100, 0.5, base);
    KADOKA_REQUIRE(high_prior > low_prior);

    // 子の勝率が偏っている時、手番が親と同じ（パス）かどうかで Q の向きが反転する
    PureTreeStats strong_child;
    strong_child.visits = 10;
    strong_child.wins = 8;
    strong_child.losses = 2;
    const double same_side = puct_score(strong_child, true, 100, 0.1, base);
    const double opposite = puct_score(strong_child, false, 100, 0.1, base);
    KADOKA_REQUIRE(same_side > opposite);

    // 探索係数 0 では探索項が消え、Q だけになる（Q は勝敗が半々の子なので 0.5）
    TunedTreeConfig no_explore = base;
    no_explore.exploration_c = 0.0;
    KADOKA_REQUIRE(puct_score(child, false, 100, 0.9, no_explore) == 0.5);

    // 分散の重みを上げると、分散が正の子の点数が増える
    TunedTreeConfig with_variance = base;
    with_variance.variance_weight = 1.0;
    KADOKA_REQUIRE(puct_score(child, false, 100, 0.1, with_variance) > puct_score(child, false, 100, 0.1, base));

    // 未訪問の子は無限大（先に選ばれる）
    PureTreeStats unvisited;
    KADOKA_REQUIRE(puct_score(unvisited, false, 100, 0.1, base) > 1e300);
}

// 設定の差し替え：同じ seed でも exploration_c を変えると、木の形が変わる（config 差替えが効く）
void test_config_swap_changes_search() {
    TunedTreeConfig greedy = make_config(300, 21);
    greedy.exploration_c = 0.0;
    TunedTreeConfig explorative = make_config(300, 21);
    explorative.exploration_c = 4.0;

    const TunedTreeSearchResult a = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, greedy);
    const TunedTreeSearchResult b = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, explorative);
    KADOKA_REQUIRE(a.tree_text != b.tree_text);
    KADOKA_REQUIRE(a.metrics.playouts == b.metrics.playouts);
}

// 事前分布（prior）を与えると、その手が展開・選択で優先される（合成 prior）
void test_prior_is_used() {
    TunedTreeConfig config = make_config(64, 5);
    const std::vector<Position> legal = rules::legal_moves(start_board(8), Player::Black);
    const Position favored = legal.back();
    config.prior = [favored](const Board&, Player, const std::vector<Position>& moves) {
        std::vector<double> weights(moves.size(), 0.0);
        for (std::size_t i = 0; i < moves.size(); ++i) {
            if (moves[i] == favored) {
                weights[i] = 1.0;
            }
        }
        return weights;
    };
    const TunedTreeSearchResult result = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);

    // prior が 0 の手は合計 1 に正規化された後も 0 として記録される
    for (const TunedTreeRootMove& move : result.root_moves) {
        if (move.move == favored) {
            KADOKA_REQUIRE(move.prior > 0.99);
        } else {
            KADOKA_REQUIRE(move.prior < 1e-12);
        }
    }

    // 長さの合わない prior は拒否する
    config.prior = [](const Board&, Player, const std::vector<Position>&) { return std::vector<double>{}; };
    bool rejected = false;
    try {
        (void)run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 価値（value）を与えても、統計は playout の結果だけで決まり、試行上限は守られる
void test_value_fn_keeps_limit_and_stats() {
    TunedTreeConfig config = make_config(1, 8);
    config.value = [](const Board&, Player) { return 0.7; };

    // 1 試行だけなら展開は 1 手、playout も 1 回。根の子は 1 つだけ訪問される
    const TunedTreeSearchResult result = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
    KADOKA_REQUIRE(result.metrics.expansions == 1);
    KADOKA_REQUIRE(result.metrics.playouts == 1);
    std::uint64_t expanded = 0;
    for (const TunedTreeRootMove& move : result.root_moves) {
        expanded += move.visits > 0 ? 1 : 0;
    }
    KADOKA_REQUIRE(expanded == 1);
}

}  // namespace

int main() {
    try {
        test_deterministic_fixed_seed();
        test_search_limit_and_metrics();
        test_best_move_is_most_visited_legal_move();
        test_no_legal_move_root();
        test_rejects_zero_limit();
        test_puct_score_terms();
        test_config_swap_changes_search();
        test_prior_is_used();
        test_value_fn_keeps_limit_and_stats();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "tuned tree tests: OK\n";
    return 0;
}
