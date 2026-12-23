#include "kadoka_othello/strong_search.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <random>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace holdout = kadoka::othello::holdout;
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
  "責務": { "random_midgame": "乱数を固定して合法手を選び、残り空きマスが目標以下になるまで進めた局面を作る" },
  "処理": [
    "初期局面から、合法手を乱数で選んで指す",
    "両者とも打てない時は止める。片方だけ打てない時はパスして相手番にする",
    "残り空きマスが target 以下になったら止める"
  ],
  "引数": {
    "seed": "乱数の種",
    "target_empties": "目標の残り空きマス数"
  },
  "戻り値": { "CoreState": "作った局面" }
}
*/
CoreState random_midgame(std::uint32_t seed, std::size_t target_empties) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    board.set(Position{4, 4}, Cell::White);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    while (holdout::count_empties(make_state(board, side)) > target_empties) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
    }
    return make_state(board, side);
}

/*
{
  "責務": { "naive_minimax": "枝刈りなしの全探索で、手番側視点の固定深さの値を求める。strong_search の検査用" },
  "処理": [
    "合法手が無ければ、直前がパスか相手も打てない時は終局の値、そうでなければパスして相手番にする",
    "深さが0なら重み付き評価の葉の値を返す",
    "全合法手の値の最大を返す（枝刈りはしない）"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番",
    "depth": "残りの深さ",
    "previous_pass": "直前の手がパスだったか"
  },
  "戻り値": { "int": "手番側視点の値" }
}
*/
int naive_minimax(const Board& board, Player side, std::size_t depth, bool previous_pass) {
    const auto legal = rules::legal_moves(board, side);
    if (legal.empty()) {
        if (previous_pass || !rules::has_legal_move(board, opponent(side))) {
            return strong::kTerminalScale *
                (static_cast<int>(board.count(to_cell(side))) -
                 static_cast<int>(board.count(to_cell(opponent(side)))));
        }
        return -naive_minimax(board, opponent(side), depth, true);
    }
    if (depth == 0) {
        return strong::weighted_static_evaluation(board, side);
    }
    int best = std::numeric_limits<int>::min() / 2;
    for (const Position move : legal) {
        Board child = board;
        rules::apply_move(child, move, side);
        best = std::max(best, -naive_minimax(child, opponent(side), depth - 1, false));
    }
    return best;
}

/*
{
  "責務": { "find_root_value": "探索の反復の根の値から、指定した手の値を探す" },
  "引数": {
    "iteration": "探索の1反復",
    "move": "探す手"
  },
  "戻り値": { "optional<double>": "その手の値。無ければ空" }
}
*/
std::optional<double> find_root_value(const StrongSearchTraceIteration& iteration, Position move) {
    for (const StrongSearchRootValue& root : iteration.root_values) {
        if (root.move == move) {
            return root.value.value;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "test_depth_one_matches_static_evaluation": "深さ1の根の値が、手を指した後の重み付き評価（手番側視点）と一致することを確かめる" },
  "処理": ["中盤の局面で深さ1の反復を行い、各手の値を child の weighted_static_evaluation（手番側視点）と比べる"]
}
*/
void test_depth_one_matches_static_evaluation() {
    const CoreState state = random_midgame(7, 20);
    const Board board = board_from_core_state(state);
    strong::StrongSearchOptions options;
    options.max_depth = 1;
    options.max_nodes = strong::kUnlimitedNodes;
    const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);

    KADOKA_REQUIRE(trace.iterations.size() == 1);
    const StrongSearchTraceIteration& first = trace.iterations.front();
    KADOKA_REQUIRE(first.completed);
    KADOKA_REQUIRE(first.root_values.size() == rules::legal_moves(board, state.side_to_move).size());
    for (const StrongSearchRootValue& root : first.root_values) {
        Board child = board;
        rules::apply_move(child, root.move, state.side_to_move);
        const double expected = strong::weighted_static_evaluation(child, state.side_to_move);
        KADOKA_REQUIRE(root.value.value == expected);
        KADOKA_REQUIRE(root.lower_bound == root.value.value);
        KADOKA_REQUIRE(root.upper_bound == root.value.value);
    }
}

/*
{
  "責務": { "test_matches_naive_full_search": "深さ1から3までの各反復の根の値が、枝刈りなしの全探索と一致することを確かめる" },
  "処理": ["複数の局面で、反復ごとの根の値を naive_minimax の結果と比べ、最善手が最大値の手であることも確かめる"]
}
*/
void test_matches_naive_full_search() {
    for (const std::uint32_t seed : {3U, 11U, 42U}) {
        const CoreState state = random_midgame(seed, 14);
        const Board board = board_from_core_state(state);
        strong::StrongSearchOptions options;
        options.max_depth = 3;
        options.max_nodes = strong::kUnlimitedNodes;
        const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);
        KADOKA_REQUIRE(trace.iterations.size() == 3);

        for (const StrongSearchTraceIteration& iteration : trace.iterations) {
            KADOKA_REQUIRE(iteration.completed);
            for (const StrongSearchRootValue& root : iteration.root_values) {
                Board child = board;
                rules::apply_move(child, root.move, state.side_to_move);
                const int expected = -naive_minimax(
                    child, opponent(state.side_to_move), iteration.depth - 1, false);
                KADOKA_REQUIRE(root.value.value == static_cast<double>(expected));
            }
            // 最善手は根の値が最大の手（同点は先に出た手でもよい）
            const auto best_value = find_root_value(iteration, iteration.best_move);
            KADOKA_REQUIRE(best_value.has_value());
            for (const StrongSearchRootValue& root : iteration.root_values) {
                KADOKA_REQUIRE(root.value.value <= *best_value);
            }
        }
    }
}

/*
{
  "責務": { "test_full_depth_matches_exact_values": "深さを空きマス数まで上げると、根の値が厳密読みの石差に kTerminalScale を掛けた値と一致することを確かめる" },
  "処理": [
    "残り空きマス数が少ない局面で、深さを空きマス数にして反復を行う",
    "最後の反復の根の値を solve_exact_root の石差 × kTerminalScale と比べる",
    "最善手は厳密な最善値の手であることも確かめる"
  ]
}
*/
void test_full_depth_matches_exact_values() {
    for (const std::uint32_t seed : {5U, 9U}) {
        const CoreState state = random_midgame(seed, 6);
        const std::size_t empties = holdout::count_empties(state);
        KADOKA_REQUIRE(empties >= 1);
        strong::StrongSearchOptions options;
        options.max_depth = static_cast<std::uint32_t>(empties);
        options.max_nodes = strong::kUnlimitedNodes;
        const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);
        KADOKA_REQUIRE(trace.iterations.size() == empties);
        const StrongSearchTraceIteration& last = trace.iterations.back();
        KADOKA_REQUIRE(last.completed);

        const holdout::ExactRootResult exact = holdout::solve_exact_root(state, 10000000);
        KADOKA_REQUIRE(exact.completed);
        KADOKA_REQUIRE(last.root_values.size() == exact.moves.size());
        int exact_best = std::numeric_limits<int>::min();
        for (const holdout::ExactMoveValue& value : exact.moves) {
            const auto found = find_root_value(last, value.move);
            KADOKA_REQUIRE(found.has_value());
            KADOKA_REQUIRE(*found == static_cast<double>(strong::kTerminalScale * value.disc_difference));
            exact_best = std::max(exact_best, value.disc_difference);
        }
        // 代表手は厳密な最善値の手である
        const auto chosen = std::find_if(
            exact.moves.begin(),
            exact.moves.end(),
            [&](const holdout::ExactMoveValue& value) { return value.move == last.best_move; });
        KADOKA_REQUIRE(chosen != exact.moves.end());
        KADOKA_REQUIRE(chosen->disc_difference == exact_best);
    }
}

/*
{
  "責務": { "test_records_each_depth": "深さごとの記録が浅い順に積まれ、ノード数・PV・完了の印が正しいことを確かめる" },
  "処理": [
    "深さ4まで反復し、深さが1から連続して completed が真であることを確かめる",
    "ノード数は反復ごとに増え、PV の先頭は最善手と同じであることを確かめる",
    "根の値は下限と上限が値そのもので、最善手は最大値であることを確かめる",
    "strong_search_record_from_trace が4深さを連続して写すことを確かめる"
  ]
}
*/
void test_records_each_depth() {
    const CoreState state = random_midgame(21, 16);
    strong::StrongSearchOptions options;
    options.max_depth = 4;
    options.max_nodes = strong::kUnlimitedNodes;
    const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);
    KADOKA_REQUIRE(trace.iterations.size() == 4);

    std::uint64_t previous_nodes = 0;
    for (std::size_t index = 0; index < trace.iterations.size(); ++index) {
        const StrongSearchTraceIteration& iteration = trace.iterations[index];
        KADOKA_REQUIRE(iteration.depth == index + 1);
        KADOKA_REQUIRE(iteration.completed);
        KADOKA_REQUIRE(iteration.nodes.has_value());
        KADOKA_REQUIRE(*iteration.nodes > previous_nodes);
        previous_nodes = *iteration.nodes;
        KADOKA_REQUIRE(!iteration.pv.empty());
        KADOKA_REQUIRE(iteration.pv.front() == iteration.best_move);
    }

    const StrongSearchRecord record = strong_search_record_from_trace(trace);
    KADOKA_REQUIRE(record.depths.size() == 4);
    for (std::size_t index = 0; index < record.depths.size(); ++index) {
        KADOKA_REQUIRE(record.depths[index].depth == index + 1);
        KADOKA_REQUIRE(record.depths[index].best_move == trace.iterations[index].best_move);
    }
    KADOKA_REQUIRE(record.root_values.size() == trace.iterations.back().root_values.size());

    const StrongSearchJudgement judgement = judge_strong_search(record);
    KADOKA_REQUIRE(judgement.verdict == StrongSearchVerdict::DepthTooShallow);
}

/*
{
  "責務": { "test_budget_records_incomplete_iteration": "ノード上限で反復が止まった時、その反復が completed 偽で記録され、記録から除かれることを確かめる" },
  "処理": [
    "深さ1の反復だけが収まる上限で探索し、深さ2の反復が completed 偽で記録されることを確かめる",
    "同じ入力と上限で2回行い、記録が一致することを確かめる（決定性）",
    "上限が0なら反復は1つだけ completed 偽になり、教師の手は無いことを確かめる"
  ]
}
*/
void test_budget_records_incomplete_iteration() {
    const CoreState state = random_midgame(21, 16);

    strong::StrongSearchOptions unlimited;
    unlimited.max_depth = 1;
    unlimited.max_nodes = strong::kUnlimitedNodes;
    const std::uint64_t depth_one_nodes =
        *strong::run_iterative_deepening(state, unlimited).iterations.front().nodes;

    strong::StrongSearchOptions limited;
    limited.max_depth = 3;
    limited.max_nodes = depth_one_nodes + 1;
    const StrongSearchTrace first = strong::run_iterative_deepening(state, limited);
    const StrongSearchTrace second = strong::run_iterative_deepening(state, limited);

    KADOKA_REQUIRE(first.iterations.size() == 2);
    KADOKA_REQUIRE(first.iterations[0].completed);
    KADOKA_REQUIRE(!first.iterations[1].completed);
    KADOKA_REQUIRE(first.iterations[1].root_values.empty());
    KADOKA_REQUIRE(first.iterations[1].pv.empty());
    KADOKA_REQUIRE(first.iterations[1].nodes.has_value());
    KADOKA_REQUIRE(*first.iterations[1].nodes >= depth_one_nodes + 1);

    // 同じ入力と上限なら記録は一致する
    KADOKA_REQUIRE(first.iterations.size() == second.iterations.size());
    for (std::size_t index = 0; index < first.iterations.size(); ++index) {
        KADOKA_REQUIRE(first.iterations[index].best_move == second.iterations[index].best_move);
        KADOKA_REQUIRE(first.iterations[index].completed == second.iterations[index].completed);
        KADOKA_REQUIRE(first.iterations[index].nodes == second.iterations[index].nodes);
    }

    // 完了した反復だけが判定用の記録に入る
    const StrongSearchRecord record = strong_search_record_from_trace(first);
    KADOKA_REQUIRE(record.depths.size() == 1);
    KADOKA_REQUIRE(record.depths.front().depth == 1);
    KADOKA_REQUIRE(strong::last_completed_best_move(first) == first.iterations[0].best_move);

    strong::StrongSearchOptions none;
    none.max_depth = 4;
    none.max_nodes = 0;
    const StrongSearchTrace empty_budget = strong::run_iterative_deepening(state, none);
    KADOKA_REQUIRE(empty_budget.iterations.size() == 1);
    KADOKA_REQUIRE(!empty_budget.iterations.front().completed);
    KADOKA_REQUIRE(!strong::last_completed_best_move(empty_budget).has_value());
    KADOKA_REQUIRE(strong_search_record_from_trace(empty_budget).depths.empty());
}

/*
{
  "責務": { "test_no_legal_move_gives_empty_trace": "合法手が無い根では反復を書かず、最大深さ0でも反復を書かないことを確かめる" }
}
*/
void test_no_legal_move_gives_empty_trace() {
    Board full(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    strong::StrongSearchOptions options;
    options.max_depth = 3;
    options.max_nodes = strong::kUnlimitedNodes;
    const StrongSearchTrace trace =
        strong::run_iterative_deepening(make_state(full, Player::Black), options);
    KADOKA_REQUIRE(trace.iterations.empty());

    const CoreState state = random_midgame(21, 16);
    options.max_depth = 0;
    KADOKA_REQUIRE(strong::run_iterative_deepening(state, options).iterations.empty());
}

/*
{
  "責務": { "test_strong_move_enters_holdout_summary": "強い教師の手が holdout の照合と集計に入り、厳密な最善手なら一致として数えられることを確かめる" },
  "処理": [
    "深さを空きマス数にした反復の最善手を、厳密読みの結果と照合して集計へ足す",
    "最善手（厳密な最善値の手）なら best_match と evaluated が1増えることを確かめる"
  ]
}
*/
void test_strong_move_enters_holdout_summary() {
    const CoreState state = random_midgame(9, 6);
    strong::StrongSearchOptions options;
    options.max_depth = static_cast<std::uint32_t>(holdout::count_empties(state));
    options.max_nodes = strong::kUnlimitedNodes;
    const StrongSearchTrace trace = strong::run_iterative_deepening(state, options);
    const auto strong_move = strong::last_completed_best_move(trace);
    KADOKA_REQUIRE(strong_move.has_value());

    const holdout::ExactRootResult exact = holdout::solve_exact_root(state, 10000000);
    holdout::HoldoutSummary summary;
    holdout::add_to_summary(summary, exact, strong_move, 0.0);
    KADOKA_REQUIRE(summary.positions == 1);
    KADOKA_REQUIRE(summary.evaluated == 1);
    KADOKA_REQUIRE(summary.best_match == 1);
    KADOKA_REQUIRE(summary.illegal_teacher == 0);

    // 合法手でない手は照合できず illegal_teacher として数える
    const Board board = board_from_core_state(state);
    const auto legal = rules::legal_moves(board, state.side_to_move);
    const Position outside{0, 0};
    if (std::find(legal.begin(), legal.end(), outside) == legal.end()) {
        holdout::HoldoutSummary missing;
        holdout::add_to_summary(missing, exact, outside, 0.0);
        KADOKA_REQUIRE(missing.evaluated == 0);
        KADOKA_REQUIRE(missing.illegal_teacher == 1);
    }
}

/*
{
  "責務": { "test_pvs_matches_plain_fixed_depth": "PVS の固定深さ探索が、窓なしの alpha-beta と同じ値を返し、窓の外は境界として正しい側にあることを確かめる" },
  "処理": [
    "複数の局面で、全窓の値が negamax_fixed_depth と一致することを確かめる",
    "狭い窓で、窓の内側の値は一致し、窓の外側は境界の側（下限・上限）にあることを確かめる"
  ]
}
*/
void test_pvs_matches_plain_fixed_depth() {
    for (const std::uint32_t seed : {3U, 11U, 42U}) {
        const CoreState state = random_midgame(seed, 12);
        const Board board = board_from_core_state(state);
        for (const std::size_t depth : {1U, 2U, 3U}) {
            strong::SearchCounter plain_counter{};
            const auto plain = strong::negamax_fixed_depth(
                board, state.side_to_move, depth, -100000, 100000, false, plain_counter, nullptr);
            strong::SearchCounter pvs_counter{};
            const auto pvs = strong::negamax_pvs_fixed_depth(
                board, state.side_to_move, depth, -100000, 100000, false, pvs_counter, nullptr);
            KADOKA_REQUIRE(plain.has_value() && pvs.has_value());
            KADOKA_REQUIRE(*plain == *pvs);

            // 狭い窓（真の値の前後）で、内側は一致し、外側は境界の側になる
            for (const int width : {1, 4}) {
                const int alpha = *plain - width;
                const int beta = *plain + width;
                strong::SearchCounter narrow_counter{};
                const auto narrow = strong::negamax_pvs_fixed_depth(
                    board, state.side_to_move, depth, alpha, beta, false, narrow_counter, nullptr);
                KADOKA_REQUIRE(narrow.has_value());
                if (*plain > alpha && *plain < beta) {
                    KADOKA_REQUIRE(*narrow == *plain);
                } else if (*plain <= alpha) {
                    KADOKA_REQUIRE(*narrow <= alpha);
                } else {
                    KADOKA_REQUIRE(*narrow >= beta);
                }
            }
        }
    }
}

/*
{
  "責務": { "test_search_modes_match_plain_root": "PVS と窓（aspiration）の探索が、窓なしの探索と同じ最善手・同じ根の値を返し、窓の外の値は境界として正しいことを確かめる" },
  "処理": [
    "複数の局面と深さで、窓なし・PVS・窓つき・PVS+窓つきの反復を比べる",
    "各反復の最善手が一致し、最善手の根の値が厳密に一致する",
    "各候補の境界が、窓なしの厳密な値と矛盾しない（厳密なら一致、下限は以下、上限は以上）"
  ]
}
*/
void test_search_modes_match_plain_root() {
    for (const std::uint32_t seed : {3U, 11U, 42U}) {
        const CoreState state = random_midgame(seed, 14);
        const Board board = board_from_core_state(state);
        strong::StrongSearchOptions plain_options;
        plain_options.max_depth = 4;
        const StrongSearchTrace plain = strong::run_iterative_deepening(state, plain_options);

        for (const bool use_pvs : {true, false}) {
            for (const std::uint32_t window : {0U, 1U, 16U}) {
                if (!use_pvs && window == 0) continue;
                strong::StrongSearchOptions options;
                options.max_depth = 4;
                options.use_pvs = use_pvs;
                options.aspiration_window = window;
                const StrongSearchTrace variant = strong::run_iterative_deepening(state, options);

                KADOKA_REQUIRE(variant.iterations.size() == plain.iterations.size());
                for (std::size_t index = 0; index < plain.iterations.size(); ++index) {
                    const StrongSearchTraceIteration& expected = plain.iterations[index];
                    const StrongSearchTraceIteration& actual = variant.iterations[index];
                    KADOKA_REQUIRE(actual.completed == expected.completed);
                    KADOKA_REQUIRE(actual.best_move == expected.best_move);
                    KADOKA_REQUIRE(actual.root_values.size() == expected.root_values.size());

                    // 最善手の根の値は厳密に一致する
                    const auto best_expected = find_root_value(expected, expected.best_move);
                    const auto best_actual = find_root_value(actual, actual.best_move);
                    KADOKA_REQUIRE(best_expected.has_value() && best_actual.has_value());
                    KADOKA_REQUIRE(*best_actual == *best_expected);

                    for (const StrongSearchRootValue& root : actual.root_values) {
                        const auto exact = find_root_value(expected, root.move);
                        KADOKA_REQUIRE(exact.has_value());
                        if (root.lower_bound) KADOKA_REQUIRE(*root.lower_bound <= *exact);
                        if (root.upper_bound) KADOKA_REQUIRE(*exact <= *root.upper_bound);
                        if (root.lower_bound && root.upper_bound) {
                            KADOKA_REQUIRE(*root.lower_bound == *exact && *root.upper_bound == *exact);
                        }
                    }
                }
            }
        }
    }
}

/*
{
  "責務": { "test_deadline_falls_back_to_completed_depth": "期限・キャンセルで止まった反復を完了として書かず、完了した反復の最善手へ戻ることを確かめる" },
  "処理": [
    "キャンセル済みの期限では、最初の反復が完了せず、完了した最善手は無い",
    "偽の時計で途中から期限を過ぎさせ、完了した反復は窓なしの探索と同じ最善手になり、未完了の反復は完了として書かれない"
  ]
}
*/
/*
{
  "責務": { "fake_clock_now": "探索の期限判定に使う偽の時計。最初の5回は期限前、それ以降は期限を過ぎた時刻を返す" },
  "処理": ["呼ばれた回数を数え、6回目以降は期限（1時間後）より後の時刻を返す"],
  "戻り値": { "Clock::time_point": "現在時刻の代わりに使う時刻" },
  "副作用": "呼ばれた回数を増やす（静的変数）"
}
*/
SearchDeadline::Clock::time_point fake_clock_now() {
    static int calls = 0;
    ++calls;
    const auto base = SearchDeadline::Clock::time_point{};
    return calls > 5 ? base + std::chrono::hours(2) : base;
}

void test_deadline_falls_back_to_completed_depth() {
    const CoreState state = random_midgame(21, 16);

    SearchDeadline cancelled;
    cancelled.cancelled = true;
    strong::StrongSearchOptions stopped;
    stopped.max_depth = 3;
    stopped.deadline = &cancelled;
    const StrongSearchTrace none = strong::run_iterative_deepening(state, stopped);
    KADOKA_REQUIRE(none.iterations.size() == 1);
    KADOKA_REQUIRE(!none.iterations.front().completed);
    KADOKA_REQUIRE(none.iterations.front().root_values.empty());
    KADOKA_REQUIRE(!strong::last_completed_best_move(none).has_value());

    strong::StrongSearchOptions plain_options;
    plain_options.max_depth = 3;
    const StrongSearchTrace plain = strong::run_iterative_deepening(state, plain_options);

    SearchDeadline timed;
    timed.deadline = SearchDeadline::Clock::time_point{} + std::chrono::hours(1);
    strong::StrongSearchOptions clocked;
    clocked.max_depth = 3;
    clocked.deadline = &timed;
    clocked.now_fn = fake_clock_now;
    const StrongSearchTrace partial = strong::run_iterative_deepening(state, clocked);

    KADOKA_REQUIRE(!partial.iterations.empty());
    KADOKA_REQUIRE(!partial.iterations.back().completed);
    for (std::size_t index = 0; index + 1 < partial.iterations.size(); ++index) {
        KADOKA_REQUIRE(partial.iterations[index].completed);
        KADOKA_REQUIRE(partial.iterations[index].best_move == plain.iterations[index].best_move);
    }
    const auto fallback = strong::last_completed_best_move(partial);
    if (partial.iterations.size() > 1) {
        KADOKA_REQUIRE(fallback == partial.iterations[partial.iterations.size() - 2].best_move);
    } else {
        KADOKA_REQUIRE(!fallback.has_value());
    }
    KADOKA_REQUIRE(strong_search_record_from_trace(partial).depths.size() == partial.iterations.size() - 1);
}

}  // namespace

/*
{
  "責務": { "test_root_parallel_matches_sequential": "根の手を複数スレッドで読んでも、逐次探索と同じ最善手・根の値・境界・PV・完了した反復になることを確かめる" },
  "処理": [
    "複数の局面と深さで、逐次（root_threads=1）と並列（2・4・8スレッド）の反復を比べる",
    "反復の完了の有無・最善手・根の手の並び・各根の値・境界・PV が、すべて一致する",
    "並列の既定値は逐次であることを、既定のオプションで確かめる"
  ]
}
*/
void test_root_parallel_matches_sequential() {
    KADOKA_REQUIRE(strong::StrongSearchOptions{}.root_threads == 1);
    for (const std::uint32_t seed : {5U, 17U, 29U}) {
        const CoreState state = random_midgame(seed, 14);
        strong::StrongSearchOptions sequential_options;
        sequential_options.max_depth = 4;
        const StrongSearchTrace sequential = strong::run_iterative_deepening(state, sequential_options);

        for (const std::uint32_t threads : {2U, 4U, 8U}) {
            strong::StrongSearchOptions options;
            options.max_depth = 4;
            options.root_threads = threads;
            const StrongSearchTrace parallel = strong::run_iterative_deepening(state, options);

            KADOKA_REQUIRE(parallel.iterations.size() == sequential.iterations.size());
            for (std::size_t index = 0; index < sequential.iterations.size(); ++index) {
                const StrongSearchTraceIteration& expected = sequential.iterations[index];
                const StrongSearchTraceIteration& actual = parallel.iterations[index];
                KADOKA_REQUIRE(actual.depth == expected.depth);
                KADOKA_REQUIRE(actual.completed == expected.completed);
                KADOKA_REQUIRE(actual.best_move == expected.best_move);
                KADOKA_REQUIRE(actual.pv == expected.pv);
                KADOKA_REQUIRE(actual.root_values.size() == expected.root_values.size());
                for (std::size_t root = 0; root < expected.root_values.size(); ++root) {
                    const StrongSearchRootValue& want = expected.root_values[root];
                    const StrongSearchRootValue& got = actual.root_values[root];
                    KADOKA_REQUIRE(got.move == want.move);
                    KADOKA_REQUIRE(got.value.value == want.value.value);
                    KADOKA_REQUIRE(got.lower_bound == want.lower_bound);
                    KADOKA_REQUIRE(got.upper_bound == want.upper_bound);
                }
            }
        }
    }
}

int main() {
    test_depth_one_matches_static_evaluation();
    test_matches_naive_full_search();
    test_full_depth_matches_exact_values();
    test_records_each_depth();
    test_budget_records_incomplete_iteration();
    test_no_legal_move_gives_empty_trace();
    test_strong_move_enters_holdout_summary();
    test_pvs_matches_plain_fixed_depth();
    test_search_modes_match_plain_root();
    test_deadline_falls_back_to_completed_depth();
    test_root_parallel_matches_sequential();
    return 0;
}
