#include <cmath>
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

// 段階表：学習ステップに応じて試行上限が増え、先頭より前は先頭の段階を使う（progressive simulation、#169）
void test_progressive_schedule_limits() {
    TunedTreeConfig config = make_config(999, 1);
    KADOKA_REQUIRE(progressive_playout_limit(config) == 999);  // 段階表が空なら playout_limit

    config.progressive_schedule = {{0, 50}, {10, 200}, {20, 500}};
    config.training_step = 0;
    KADOKA_REQUIRE(progressive_playout_limit(config) == 50);
    config.training_step = 9;
    KADOKA_REQUIRE(progressive_playout_limit(config) == 50);
    config.training_step = 10;
    KADOKA_REQUIRE(progressive_playout_limit(config) == 200);
    config.training_step = 25;
    KADOKA_REQUIRE(progressive_playout_limit(config) == 500);

    // 先頭の from_step より前のステップは先頭の段階
    config.progressive_schedule = {{5, 40}, {10, 80}};
    config.training_step = 1;
    KADOKA_REQUIRE(progressive_playout_limit(config) == 40);

    // 不正な段階表（昇順でない・重複・試行 0）は拒否する
    config.progressive_schedule = {{10, 50}, {5, 80}};
    bool rejected = false;
    try {
        (void)progressive_playout_limit(config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    config.progressive_schedule = {{0, 0}};
    rejected = false;
    try {
        (void)progressive_playout_limit(config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 段階表を使った探索は、現在の学習ステップの試行上限で動き、provenance に記録される
void test_progressive_search_uses_stage_limit() {
    TunedTreeConfig config = make_config(1, 9);
    config.progressive_schedule = {{0, 30}, {100, 120}};
    config.training_step = 100;
    const TunedTreeSearchResult result = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
    KADOKA_REQUIRE(result.metrics.effective_playout_limit == 120);
    KADOKA_REQUIRE(result.metrics.playouts == 120);
    KADOKA_REQUIRE(result.metrics.root_visits == 120);

    config.training_step = 0;
    const TunedTreeSearchResult early = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
    KADOKA_REQUIRE(early.metrics.effective_playout_limit == 30);
    KADOKA_REQUIRE(early.metrics.playouts == 30);
}

// 未訪問 Q の各方式の式（親・兄弟・network 推定・conservative の下げ幅）が仕様どおり
void test_unvisited_q_estimate_formulas() {
    using I = UnvisitedQInit;
    KADOKA_REQUIRE(unvisited_q_estimate(I::zero, 0.6, 0.4, 0.8, 0.1) == 0.0);
    KADOKA_REQUIRE(unvisited_q_estimate(I::parent_value, 0.6, 0.4, 0.8, 0.1) == 0.6);
    KADOKA_REQUIRE(unvisited_q_estimate(I::network_value, 0.6, 0.4, 0.8, 0.1) == 0.8);
    KADOKA_REQUIRE(unvisited_q_estimate(I::sibling_mean, 0.6, 0.4, 0.8, 0.1) == 0.4);
    // conservative は min(親, network) から余裕を引き、0 未満にはしない
    KADOKA_REQUIRE(std::abs(unvisited_q_estimate(I::conservative, 0.6, 0.4, 0.8, 0.1) - 0.5) < 1e-12);
    KADOKA_REQUIRE(unvisited_q_estimate(I::conservative, 0.05, 0.4, 0.8, 0.1) == 0.0);
}

// 未訪問の手の点数は、初期 Q と「c · prior · sqrt(親の訪問数)」の和になる
void test_unvisited_puct_score_terms() {
    KADOKA_REQUIRE(unvisited_puct_score(0.3, 0.5, 100, 2.0) == 0.3 + 2.0 * 0.5 * 10.0);
    KADOKA_REQUIRE(unvisited_puct_score(0.3, 0.5, 0, 2.0) == 0.3);
}

// network 推定で未展開の手を選ぶ：1 試行の展開は、value 関数が最も良いと見る手（親の手番側から）になる
void test_network_init_expands_best_estimated_move() {
    // 合成の value：黒の石の割合が大きい局面ほど黒（根の手番）に有利と見る
    auto black_share = [](const Board& board) {
        const double black = static_cast<double>(board.count(Cell::Black));
        const double white = static_cast<double>(board.count(Cell::White));
        return black / (black + white);
    };
    TunedTreeConfig config = make_config(1, 3);
    config.unvisited_q = UnvisitedQInit::network_value;
    config.value = [black_share](const Board& board, Player side) {
        // value は手番側から見た値。黒の手番なら黒の石の割合、白の手番なら 1 から引く
        const double black = black_share(board);
        return side == Player::Black ? black : 1.0 - black;
    };

    const Board root = start_board(8);
    const std::vector<Position> legal = rules::legal_moves(root, Player::Black);
    std::size_t expected = 0;
    double best = -1.0;
    for (std::size_t i = 0; i < legal.size(); ++i) {
        Board child = root;
        rules::apply_move(child, legal[i], Player::Black);
        const Player next = rules::has_legal_move(child, Player::White) ? Player::White : Player::Black;
        const double child_value = config.value(child, next);
        const double from_black = next == Player::Black ? child_value : 1.0 - child_value;
        if (from_black > best) {
            best = from_black;
            expected = i;
        }
    }

    const TunedTreeSearchResult result = run_tuned_tree_search(root, Player::Black, RulesetIdentity{}, config);
    KADOKA_REQUIRE(result.metrics.expansions == 1);
    KADOKA_REQUIRE(result.root_moves[expected].visits == 1);
    KADOKA_REQUIRE(result.metrics.value_evaluations == legal.size());
}

// 未訪問 Q の各方式で、探索は試行上限まで動き、木と結果は同じ入力なら一致する（決定性）
void test_unvisited_q_modes_are_deterministic() {
    using I = UnvisitedQInit;
    for (const I init : {I::zero, I::parent_value, I::network_value, I::sibling_mean, I::conservative}) {
        TunedTreeConfig config = make_config(250, 77);
        config.unvisited_q = init;
        config.value = [](const Board& board, Player) {
            return static_cast<double>(board.count(Cell::Black)) / 64.0;
        };
        const TunedTreeSearchResult first = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
        const TunedTreeSearchResult second = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);

        KADOKA_REQUIRE(first.metrics.playouts == 250);
        KADOKA_REQUIRE(first.metrics.root_visits == 250);
        KADOKA_REQUIRE(first.metrics.expansions + 1 == first.metrics.node_count);
        KADOKA_REQUIRE(first.best_move == second.best_move);
        KADOKA_REQUIRE(first.tree_text == second.tree_text);
    }
}

// 未訪問 Q の方式が空なら、従来の探索と同じ木になる（既定の動きを変えない）
void test_default_mode_matches_legacy_order() {
    TunedTreeConfig legacy = make_config(200, 42);
    TunedTreeConfig explicit_none = make_config(200, 42);
    explicit_none.unvisited_q.reset();
    explicit_none.progressive_schedule.clear();
    const TunedTreeSearchResult a = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, legacy);
    const TunedTreeSearchResult b = run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, explicit_none);
    KADOKA_REQUIRE(a.tree_text == b.tree_text);
    KADOKA_REQUIRE(a.metrics.value_evaluations == 0);
}

// 不正な conservative_margin（負・1 超）は拒否する
void test_rejects_bad_conservative_margin() {
    TunedTreeConfig config = make_config(10, 1);
    config.unvisited_q = UnvisitedQInit::conservative;
    config.conservative_margin = 1.5;
    bool rejected = false;
    try {
        (void)run_tuned_tree_search(start_board(8), Player::Black, RulesetIdentity{}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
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
        test_progressive_schedule_limits();
        test_progressive_search_uses_stage_limit();
        test_unvisited_q_estimate_formulas();
        test_unvisited_puct_score_terms();
        test_network_init_expands_best_estimated_move();
        test_unvisited_q_modes_are_deterministic();
        test_default_mode_matches_legacy_order();
        test_rejects_bad_conservative_margin();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "tuned tree tests: OK\n";
    return 0;
}
