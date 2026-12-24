#include "kadoka_othello/move_ordering.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/mobility_features.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace mo = kadoka::othello::move_ordering;
namespace strong = kadoka::othello::strong_search;

namespace {

/*
{
  "責務": { "make_state": "盤面と手番から、テスト用の CoreState を作る" },
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "戻り値": { "CoreState": "標準規則の局面" }
}
*/
CoreState make_state(const Board& board, Player side) {
    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    return make_core_state(view);
}

/*
{
  "責務": { "midgame": "乱数の種から決まる合法手を指し続けて、指定した手数だけ進めた盤面と手番を作る" },
  "処理": [
    "標準の初期局面から、合法手を乱数で選んで指す",
    "手番側に合法手が無ければ相手番にする。両者とも打てなければ止める"
  ],
  "引数": {
    "seed": "乱数の種",
    "plies": "進める手数の目安"
  },
  "戻り値": { "pair<Board, Player>": "作った盤面と手番" },
  "副作用": "なし"
}
*/
std::pair<Board, Player> midgame(std::uint32_t seed, std::size_t plies) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    for (std::size_t ply = 0; ply < plies; ++ply) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            --ply;
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
    }
    return {board, side};
}

/*
{
  "責務": { "is_permutation_of": "2つの手の並びが同じ手を同じ個数ずつ含むか判定する" },
  "引数": {
    "a": "並び1",
    "b": "並び2"
  },
  "戻り値": { "bool": "同じ多重集合なら真" }
}
*/
bool is_permutation_of(std::vector<Position> a, std::vector<Position> b) {
    if (a.size() != b.size()) return false;
    const auto key = [](const Position& p) { return p.row * 100 + p.col; };
    std::sort(a.begin(), a.end(), [&](const Position& x, const Position& y) { return key(x) < key(y); });
    std::sort(b.begin(), b.end(), [&](const Position& x, const Position& y) { return key(x) < key(y); });
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!(a[i] == b[i])) return false;
    }
    return true;
}

/*
{
  "責務": { "test_order_is_permutation_and_hash_first": "並べ替えは合法手の並べ替えであり、合法な置換表の最善手を先頭にし、合法でない手は無視することを確かめる" },
  "処理": [
    "乱数の局面で、全ての並べ替えの設定について、結果が合法手と同じ多重集合であることを確かめる",
    "合法な最善手を渡すと先頭になることを確かめる",
    "合法でない手を渡すと、先頭に置かれないことを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_order_is_permutation_and_hash_first() {
    mo::MoveOrderingConfig config;
    config.enabled = true;
    for (std::uint32_t seed = 1; seed <= 20; ++seed) {
        const auto [board, side] = midgame(seed, 20);
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) continue;
        const auto order = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(is_permutation_of(order, legal));

        const Position hash = legal.back();
        const auto with_hash = mo::order_moves(board, side, legal, config, hash, std::nullopt, nullptr);
        KADOKA_REQUIRE(is_permutation_of(with_hash, legal));
        KADOKA_REQUIRE(with_hash.front() == hash);

        // 合法でない手（既に石がある所）は採用されない
        const Position illegal{3, 3};
        const auto with_illegal = mo::order_moves(board, side, legal, config, illegal, std::nullopt, nullptr);
        KADOKA_REQUIRE(is_permutation_of(with_illegal, legal));
        KADOKA_REQUIRE(with_illegal == order);
    }
}

/*
{
  "責務": { "test_corner_first_when_only_corner_enabled": "角だけを有効にした時、合法な角の手が先頭になることを確かめる" },
  "処理": [
    "角が合法な局面を乱数の種から探し、角だけの設定で並べ替える",
    "先頭の手が角であることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_corner_first_when_only_corner_enabled() {
    mo::MoveOrderingConfig config;
    config.enabled = true;
    config.use_tt_move = false;
    config.use_forced_pass = false;
    config.use_mobility = false;
    std::size_t checked = 0;
    for (std::uint32_t seed = 1; seed <= 60 && checked < 5; ++seed) {
        const auto [board, side] = midgame(seed, 12);
        const auto legal = rules::legal_moves(board, side);
        const std::size_t last = board.size() - 1;
        const auto is_corner = [&](const Position& p) {
            return (p.row == 0 || p.row == last) && (p.col == 0 || p.col == last);
        };
        if (std::none_of(legal.begin(), legal.end(), is_corner)) continue;
        const auto order = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(is_corner(order.front()));
        ++checked;
    }
    KADOKA_REQUIRE(checked == 5);
}

/*
{
  "責務": { "test_forced_pass_and_mobility_keys": "相手をパスさせる手と、相手の合法手が少ない手が、それぞれの設定で先頭に来ることを確かめる" },
  "処理": [
    "乱数の局面で、相手をパスさせる手がある時、パスだけの設定では先頭がその手になることを確かめる",
    "相手の合法手数だけの設定では、先頭の手の相手の合法手数が最小であることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_forced_pass_and_mobility_keys() {
    mo::MoveOrderingConfig pass_only;
    pass_only.enabled = true;
    pass_only.use_tt_move = false;
    pass_only.use_corner = false;
    pass_only.use_mobility = false;

    mo::MoveOrderingConfig mobility_only = pass_only;
    mobility_only.use_forced_pass = false;
    mobility_only.use_mobility = true;

    std::size_t pass_checked = 0;
    for (std::uint32_t seed = 1; seed <= 400; ++seed) {
        const auto [board, side] = midgame(seed, 40 + seed % 20);
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) continue;

        bool any_pass = false;
        for (const Position move : legal) {
            if (mobility::move_mobility(board, side, move).opp_pass_after) any_pass = true;
        }
        if (any_pass) {
            const auto order = mo::order_moves(board, side, legal, pass_only, std::nullopt, std::nullopt, nullptr);
            KADOKA_REQUIRE(mobility::move_mobility(board, side, order.front()).opp_pass_after);
            ++pass_checked;
        }

        const auto order = mo::order_moves(board, side, legal, mobility_only, std::nullopt, std::nullopt, nullptr);
        std::size_t min_opp = ~static_cast<std::size_t>(0);
        for (const Position move : legal) {
            min_opp = std::min(min_opp, mobility::move_mobility(board, side, move).opp_mobility_after);
        }
        KADOKA_REQUIRE(mobility::move_mobility(board, side, order.front()).opp_mobility_after == min_opp);
    }
    KADOKA_REQUIRE(pass_checked > 0);
}

/*
{
  "責務": { "test_pv_move_first_when_tt_absent": "置換表の最善手が無い時は PV の手が先頭になり、置換表の最善手がある時はそれが優先されることを確かめる" },
  "処理": [
    "乱数の局面で、合法手の末尾を PV の手として渡し、置換表の手を無しにすると先頭が PV の手になることを確かめる",
    "置換表の手（合法手の先頭）も渡すと、先頭が置換表の手になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_pv_move_first_when_tt_absent() {
    mo::MoveOrderingConfig config;
    config.enabled = true;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        const auto [board, side] = midgame(seed, 24);
        const auto legal = rules::legal_moves(board, side);
        if (legal.size() < 2) continue;
        const auto by_pv = mo::order_moves(board, side, legal, config, std::nullopt, legal.back(), nullptr);
        KADOKA_REQUIRE(is_permutation_of(by_pv, legal));
        KADOKA_REQUIRE(by_pv.front() == legal.back());
        const auto by_tt = mo::order_moves(board, side, legal, config, legal.front(), legal.back(), nullptr);
        KADOKA_REQUIRE(by_tt.front() == legal.front());
    }
}

/*
{
  "責務": { "test_search_values_unchanged_by_ordering": "並べ替えを有効にしても、各深さの根の値・根の最善手が変わらないことを確かめる（置換表あり・なし）" },
  "処理": [
    "乱数の局面を数個作り、深さ3まで、並べ替えなし・並べ替えありで反復深化する",
    "各反復の最善手と、根の全手の値が一致することを確かめる",
    "置換表を使う場合も同じ値になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_search_values_unchanged_by_ordering() {
    for (std::uint32_t seed = 11; seed <= 16; ++seed) {
        const auto [board, side] = midgame(seed, 40);
        const CoreState state = make_state(board, side);
        if (rules::legal_moves(board, side).empty()) continue;

        strong::StrongSearchOptions off;
        off.max_depth = 3;
        strong::StrongSearchOptions on = off;
        on.ordering.enabled = true;

        const auto plain = strong::run_iterative_deepening(state, off);
        const auto ordered = strong::run_iterative_deepening(state, on);
        KADOKA_REQUIRE(plain.iterations.size() == ordered.iterations.size());
        for (std::size_t i = 0; i < plain.iterations.size(); ++i) {
            const auto& a = plain.iterations[i];
            const auto& b = ordered.iterations[i];
            KADOKA_REQUIRE(a.completed == b.completed);
            KADOKA_REQUIRE(a.best_move == b.best_move);
            KADOKA_REQUIRE(a.root_values.size() == b.root_values.size());
            for (std::size_t j = 0; j < a.root_values.size(); ++j) {
                KADOKA_REQUIRE(a.root_values[j].move == b.root_values[j].move);
                KADOKA_REQUIRE(a.root_values[j].value.value == b.root_values[j].value.value);
            }
        }

        // 置換表を使う場合も、並べ替えの有無で根の値は変わらない
        TranspositionTable table_off(1 << 16);
        TranspositionTable table_on(1 << 16);
        const auto table_plain = strong::run_iterative_deepening(state, off, &table_off);
        const auto table_ordered = strong::run_iterative_deepening(state, on, &table_on);
        KADOKA_REQUIRE(table_plain.iterations.size() == table_ordered.iterations.size());
        for (std::size_t i = 0; i < table_plain.iterations.size(); ++i) {
            KADOKA_REQUIRE(table_plain.iterations[i].best_move == table_ordered.iterations[i].best_move);
            KADOKA_REQUIRE(table_plain.iterations[i].root_values.size() ==
                           table_ordered.iterations[i].root_values.size());
            for (std::size_t j = 0; j < table_plain.iterations[i].root_values.size(); ++j) {
                KADOKA_REQUIRE(table_plain.iterations[i].root_values[j].value.value ==
                               table_ordered.iterations[i].root_values[j].value.value);
            }
        }
    }
}

/*
{
  "責務": { "test_ordering_reduces_nodes_and_records_metrics": "並べ替えありの方が読むノード数が少なく、枝刈りの統計が記録されることを確かめる" },
  "処理": [
    "乱数の局面を数個作り、深さ3の反復深化で、並べ替えなしと並べ替えありのノード数を合計する",
    "並べ替えありの合計が並べ替えなし以下であることを確かめる",
    "並べ替えありでは、枝刈りの統計（枝刈りの回数・最初の手での枝刈り）が記録されることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_ordering_reduces_nodes_and_records_metrics() {
    std::uint64_t nodes_off = 0;
    std::uint64_t nodes_on = 0;
    mo::OrderingStats stats_on;
    for (std::uint32_t seed = 11; seed <= 16; ++seed) {
        const auto [board, side] = midgame(seed, 40);
        if (rules::legal_moves(board, side).empty()) continue;
        const CoreState state = make_state(board, side);

        strong::StrongSearchOptions off;
        off.max_depth = 3;
        strong::StrongSearchOptions on = off;
        on.ordering.enabled = true;

        const auto plain = strong::run_iterative_deepening(state, off);
        const auto ordered = strong::run_iterative_deepening(state, on, nullptr, &stats_on);
        nodes_off += plain.iterations.back().nodes.value_or(0);
        nodes_on += ordered.iterations.back().nodes.value_or(0);
    }
    KADOKA_REQUIRE(nodes_on <= nodes_off);
    KADOKA_REQUIRE(stats_on.ordered_nodes > 0);
    KADOKA_REQUIRE(stats_on.scored_moves > 0);
    KADOKA_REQUIRE(stats_on.cutoff_nodes > 0);
    KADOKA_REQUIRE(stats_on.first_move_cutoffs <= stats_on.cutoff_nodes);
}

/*
{
  "責務": { "test_disabled_config_matches_default": "設定を無効にした時は、既定の探索とノード数まで同じになることを確かめる" },
  "処理": [
    "既定の探索と、ordering.enabled を偽にした探索のノード数と最善手を比べる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_disabled_config_matches_default() {
    const auto [board, side] = midgame(21, 40);
    if (rules::legal_moves(board, side).empty()) return;
    const CoreState state = make_state(board, side);
    strong::StrongSearchOptions base;
    base.max_depth = 3;
    strong::StrongSearchOptions disabled = base;
    disabled.ordering.enabled = false;
    const auto a = strong::run_iterative_deepening(state, base);
    const auto b = strong::run_iterative_deepening(state, disabled);
    KADOKA_REQUIRE(a.iterations.size() == b.iterations.size());
    for (std::size_t i = 0; i < a.iterations.size(); ++i) {
        KADOKA_REQUIRE(a.iterations[i].nodes == b.iterations[i].nodes);
        KADOKA_REQUIRE(a.iterations[i].best_move == b.iterations[i].best_move);
    }
}

/*
{
  "責務": { "test_killer_first_at_same_depth": "killer の手は、同じ深さでだけ先頭に来ることを確かめる" },
  "処理": [
    "乱数の局面で、末尾の合法手を深さ3の killer として記録する",
    "killer だけを有効にした設定で、深さ3では先頭がその手になることを確かめる",
    "深さ2では加点されないので、先頭は killer の手にならないことを確かめる（合法手が2手以上ある時）"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_killer_first_at_same_depth() {
    mo::MoveOrderingConfig config;
    config.enabled = true;
    config.use_tt_move = false;
    config.use_pv_move = false;
    config.use_corner = false;
    config.use_forced_pass = false;
    config.use_mobility = false;
    config.use_killer = true;
    std::size_t checked = 0;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        const auto [board, side] = midgame(seed, 24);
        const auto legal = rules::legal_moves(board, side);
        if (legal.size() < 2) continue;
        mo::SearchHeuristics heuristics;
        mo::record_cutoff_heuristics(&heuristics, board, legal.back(), 3);

        const auto at_depth3 = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr, &heuristics, 3);
        KADOKA_REQUIRE(is_permutation_of(at_depth3, legal));
        KADOKA_REQUIRE(at_depth3.front() == legal.back());

        const auto at_depth2 = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr, &heuristics, 2);
        KADOKA_REQUIRE(is_permutation_of(at_depth2, legal));
        KADOKA_REQUIRE(at_depth2 == legal);
        ++checked;
    }
    KADOKA_REQUIRE(checked > 0);
}

/*
{
  "責務": { "test_history_orders_recorded_move_first": "履歴だけを有効にした時、履歴を記録した手が先頭になり、状態が無い時は生成順のままになることを確かめる" },
  "処理": [
    "乱数の局面で、末尾の合法手を深さ4で1回記録する（加点は 16 / 8 = 2）",
    "履歴だけを有効にした設定で、先頭がその手になることを確かめる",
    "状態を渡さない場合は、履歴の設定があっても生成順（他の要素が無い時の並び）と同じになることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_history_orders_recorded_move_first() {
    mo::MoveOrderingConfig config;
    config.enabled = true;
    config.use_tt_move = false;
    config.use_pv_move = false;
    config.use_corner = false;
    config.use_forced_pass = false;
    config.use_mobility = false;
    config.use_history = true;
    std::size_t checked = 0;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        const auto [board, side] = midgame(seed, 24);
        const auto legal = rules::legal_moves(board, side);
        if (legal.size() < 2) continue;
        mo::SearchHeuristics heuristics;
        mo::record_cutoff_heuristics(&heuristics, board, legal.back(), 4);
        const auto ordered = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr, &heuristics, 4);
        KADOKA_REQUIRE(is_permutation_of(ordered, legal));
        KADOKA_REQUIRE(ordered.front() == legal.back());

        const auto without_state = mo::order_moves(board, side, legal, config, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(without_state == legal);
        ++checked;
    }
    KADOKA_REQUIRE(checked > 0);
}

/*
{
  "責務": { "test_history_decay_is_bounded_and_deterministic": "履歴点が固定の上限で減衰し、同じ入力の記録は同じ状態になることを確かめる" },
  "処理": [
    "同じ手を深さ8で1000回記録し、履歴点が kHistoryLimit を超えないことを確かめる",
    "別の同じ記録の列を2回作り、状態（履歴点と killer）が一致することを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_history_decay_is_bounded_and_deterministic() {
    const auto [board, side] = midgame(3, 20);
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) return;
    const std::size_t index = legal.front().row * board.size() + legal.front().col;

    mo::SearchHeuristics first;
    mo::SearchHeuristics second;
    for (int i = 0; i < 1000; ++i) {
        mo::record_cutoff_heuristics(&first, board, legal.front(), 8);
        mo::record_cutoff_heuristics(&second, board, legal.front(), 8);
        KADOKA_REQUIRE(first.history[index] <= mo::kHistoryLimit);
        KADOKA_REQUIRE(first.history[index] > 0);
    }
    KADOKA_REQUIRE(first.history == second.history);
    KADOKA_REQUIRE(first.killers.size() == second.killers.size());
    KADOKA_REQUIRE(first.killers[8][0] == second.killers[8][0]);
}

/*
{
  "責務": { "test_search_values_unchanged_by_history_and_killer": "履歴と killer を有効にしても、各深さの根の値・根の最善手が変わらないことを確かめる（置換表あり・なし）" },
  "処理": [
    "乱数の局面を数個作り、深さ3まで、並べ替えなし・履歴と killer を有効にした並べ替えで反復深化する",
    "各反復の最善手と、根の全手の値が一致することを確かめる",
    "置換表を使う場合も同じ値になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_search_values_unchanged_by_history_and_killer() {
    for (std::uint32_t seed = 11; seed <= 16; ++seed) {
        const auto [board, side] = midgame(seed, 40);
        if (rules::legal_moves(board, side).empty()) continue;
        const CoreState state = make_state(board, side);

        strong::StrongSearchOptions off;
        off.max_depth = 3;
        strong::StrongSearchOptions on = off;
        on.ordering.enabled = true;
        on.ordering.use_history = true;
        on.ordering.use_killer = true;

        const auto plain = strong::run_iterative_deepening(state, off);
        const auto ordered = strong::run_iterative_deepening(state, on);
        KADOKA_REQUIRE(plain.iterations.size() == ordered.iterations.size());
        for (std::size_t i = 0; i < plain.iterations.size(); ++i) {
            const auto& a = plain.iterations[i];
            const auto& b = ordered.iterations[i];
            KADOKA_REQUIRE(a.completed == b.completed);
            KADOKA_REQUIRE(a.best_move == b.best_move);
            KADOKA_REQUIRE(a.root_values.size() == b.root_values.size());
            for (std::size_t j = 0; j < a.root_values.size(); ++j) {
                KADOKA_REQUIRE(a.root_values[j].move == b.root_values[j].move);
                KADOKA_REQUIRE(a.root_values[j].value.value == b.root_values[j].value.value);
            }
        }

        TranspositionTable table_off(1 << 16);
        TranspositionTable table_on(1 << 16);
        const auto table_plain = strong::run_iterative_deepening(state, off, &table_off);
        const auto table_ordered = strong::run_iterative_deepening(state, on, &table_on);
        KADOKA_REQUIRE(table_plain.iterations.size() == table_ordered.iterations.size());
        for (std::size_t i = 0; i < table_plain.iterations.size(); ++i) {
            KADOKA_REQUIRE(table_plain.iterations[i].best_move == table_ordered.iterations[i].best_move);
            KADOKA_REQUIRE(table_plain.iterations[i].root_values.size() ==
                           table_ordered.iterations[i].root_values.size());
            for (std::size_t j = 0; j < table_plain.iterations[i].root_values.size(); ++j) {
                KADOKA_REQUIRE(table_plain.iterations[i].root_values[j].value.value ==
                               table_ordered.iterations[i].root_values[j].value.value);
            }
        }
    }
}

/*
{
  "責務": { "test_history_killer_disabled_matches_default": "履歴と killer の設定を付けても、並べ替えが無効なら既定の探索とノード数・最善手が同じことを確かめる" },
  "処理": [
    "既定の探索と、history・killer を真にしたが enabled を偽にした探索のノード数と最善手を比べる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_history_killer_disabled_matches_default() {
    const auto [board, side] = midgame(21, 40);
    if (rules::legal_moves(board, side).empty()) return;
    const CoreState state = make_state(board, side);
    strong::StrongSearchOptions base;
    base.max_depth = 3;
    strong::StrongSearchOptions disabled = base;
    disabled.ordering.enabled = false;
    disabled.ordering.use_history = true;
    disabled.ordering.use_killer = true;
    const auto a = strong::run_iterative_deepening(state, base);
    const auto b = strong::run_iterative_deepening(state, disabled);
    KADOKA_REQUIRE(a.iterations.size() == b.iterations.size());
    for (std::size_t i = 0; i < a.iterations.size(); ++i) {
        KADOKA_REQUIRE(a.iterations[i].nodes == b.iterations[i].nodes);
        KADOKA_REQUIRE(a.iterations[i].best_move == b.iterations[i].best_move);
    }
}

/*
{
  "責務": { "test_synthetic_prior_orders_by_fixed_score": "合成 prior を有効にすると、prior の点数の高い順に並び、無効なら生成順のままになることを確かめる" },
  "処理": [
    "prior だけを有効にした並べ替えが合法手の並べ替えであり、点数が非増加であることを確かめる",
    "prior も他の加点も無効なら、並びが生成順と一致することを確かめる",
    "同じ入力を2回並べ替えて同じ結果になることを確かめる（決定的）"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_synthetic_prior_orders_by_fixed_score() {
    mo::MoveOrderingConfig only_prior;
    only_prior.enabled = true;
    only_prior.use_tt_move = false;
    only_prior.use_pv_move = false;
    only_prior.use_corner = false;
    only_prior.use_forced_pass = false;
    only_prior.use_mobility = false;
    only_prior.use_prior = true;
    mo::MoveOrderingConfig none = only_prior;
    none.use_prior = false;
    for (std::uint32_t seed = 1; seed <= 10; ++seed) {
        const auto [board, side] = midgame(seed, 20);
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) continue;
        const auto order = mo::order_moves(board, side, legal, only_prior, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(is_permutation_of(order, legal));
        for (std::size_t i = 0; i + 1 < order.size(); ++i) {
            KADOKA_REQUIRE(mo::synthetic_prior_score(board, order[i]) >= mo::synthetic_prior_score(board, order[i + 1]));
        }
        const auto again = mo::order_moves(board, side, legal, only_prior, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(again == order);
        // prior も他の加点も無い時は、生成順のまま
        const auto plain = mo::order_moves(board, side, legal, none, std::nullopt, std::nullopt, nullptr);
        KADOKA_REQUIRE(plain == legal);
    }
}

/*
{
  "責務": { "test_synthetic_prior_fixed_values": "合成 prior の点数が、辺で正・X 打ちで負・内側で0になることを確かめる" },
  "処理": [
    "8x8 の内側の手は0、辺（角以外）の手は正、角の隣の斜め（X 打ち）は負になることを確かめる"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_synthetic_prior_fixed_values() {
    const Board board(8);
    KADOKA_REQUIRE(mo::synthetic_prior_score(board, Position{3, 3}) == 0);
    KADOKA_REQUIRE(mo::synthetic_prior_score(board, Position{0, 3}) > 0);
    KADOKA_REQUIRE(mo::synthetic_prior_score(board, Position{1, 1}) < 0);
    KADOKA_REQUIRE(mo::synthetic_prior_score(board, Position{0, 0}) == 0);
}

/*
{
  "責務": { "test_stale_tt_filter_depth_rule": "stale_tt_filter の判定が、既定では常に真で、有効な時は深さの差が許容値を超えた件を信用しないことを確かめる" },
  "処理": [
    "既定（無効）では、どの深さの件も信用する",
    "有効で許容差 2 の時、差が 2 以下なら信用し、3 以上なら信用しない",
    "件の深さが現在の深さより深い時は、いつも信用する"
  ],
  "引数": {},
  "戻り値": { "void": "なし（失敗時は例外）" }
}
*/
void test_stale_tt_filter_depth_rule() {
    mo::MoveOrderingConfig off;
    KADOKA_REQUIRE(mo::is_tt_move_trusted(off, 1, 9));

    mo::MoveOrderingConfig on;
    on.stale_tt_filter = true;
    on.stale_tt_depth_gap = 2;
    KADOKA_REQUIRE(mo::is_tt_move_trusted(on, 3, 5));
    KADOKA_REQUIRE(!mo::is_tt_move_trusted(on, 3, 6));
    KADOKA_REQUIRE(mo::is_tt_move_trusted(on, 7, 4));
}

}  // namespace

int main() {
    test_order_is_permutation_and_hash_first();
    test_corner_first_when_only_corner_enabled();
    test_forced_pass_and_mobility_keys();
    test_pv_move_first_when_tt_absent();
    test_search_values_unchanged_by_ordering();
    test_ordering_reduces_nodes_and_records_metrics();
    test_disabled_config_matches_default();
    test_killer_first_at_same_depth();
    test_history_orders_recorded_move_first();
    test_history_decay_is_bounded_and_deterministic();
    test_search_values_unchanged_by_history_and_killer();
    test_history_killer_disabled_matches_default();
    test_synthetic_prior_orders_by_fixed_score();
    test_synthetic_prior_fixed_values();
    test_stale_tt_filter_depth_rule();
    return 0;
}
