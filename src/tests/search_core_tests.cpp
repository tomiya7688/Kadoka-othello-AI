#include "kadoka_othello/search_core.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace core = kadoka::othello::search_core;
namespace strong = kadoka::othello::strong_search;

namespace {

using Clock = SearchDeadline::Clock;

// 偽の時計。テストが任意の時刻を直接進める
Clock::time_point g_fake_now{};
Clock::time_point fake_now() { return g_fake_now; }
// 呼ばれるたびに1msずつ進む時計（探索中に期限へ達させる）
Clock::time_point ticking_now() {
    g_fake_now += std::chrono::milliseconds(1);
    return g_fake_now;
}

/*
{
  "責務": { "initial_board": "指定した一辺の標準の初期局面を作る" },
  "引数": { "size": "盤面の一辺（4・6・8）" },
  "戻り値": { "Board": "中央4マスに石を置いた盤面" }
}
*/
Board initial_board(std::size_t size) {
    Board board(size);
    const std::size_t h = size / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    board.set(Position{h, h}, Cell::White);
    return board;
}

/*
{
  "責務": { "empty_board": "石が1つも無い盤面を作る（Board の既定は初期配置を持つため、全マスを空にする）" },
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "Board": "全マスが空の盤面" }
}
*/
Board empty_board(std::size_t size) {
    Board board(size);
    for (std::size_t r = 0; r < size; ++r)
        for (std::size_t c = 0; c < size; ++c) board.set(Position{r, c}, Cell::Empty);
    return board;
}

/*
{
  "責務": { "naive_minimax": "枝刈りなしの全探索で、手番側視点の固定深さの値を求める（検査用の基準）" },
  "引数": { "board": "盤面", "side": "手番", "depth": "残りの深さ", "previous_pass": "直前がパスか" },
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
    if (depth == 0) return strong::weighted_static_evaluation(board, side);
    int best = -1000000000;
    for (const Position move : legal) {
        Board child = board;
        rules::apply_move(child, move, side);
        best = std::max(best, -naive_minimax(child, opponent(side), depth - 1, false));
    }
    return best;
}

/*
{
  "責務": { "random_position": "乱数を固定して数手進めた局面を作る（パスは相手番にする）" },
  "引数": { "size": "盤面の一辺", "seed": "乱数の種", "plies": "進める手数" },
  "戻り値": { "pair<Board, Player>": "盤面と手番" }
}
*/
std::pair<Board, Player> random_position(std::size_t size, std::uint32_t seed, int plies) {
    Board board = initial_board(size);
    Player side = Player::Black;
    std::mt19937 rng(seed);
    for (int i = 0; i < plies; ++i) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) break;
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, legal[rng() % legal.size()], side);
        side = opponent(side);
    }
    return {board, side};
}

// 3つの盤面サイズで、全窓の固定深さ探索が全探索の値と最善手に一致する
void test_matches_brute_force_on_three_sizes() {
    for (const std::size_t size : {4U, 6U, 8U}) {
        for (std::uint32_t seed = 1; seed <= 4; ++seed) {
            const auto [board, side] = random_position(size, seed, size == 4 ? 4 : 12);
            for (std::size_t depth = 1; depth <= 3; ++depth) {
                const auto legal = rules::legal_moves(board, side);
                if (legal.size() < 2) continue;
                const core::SearchResult r = core::search_root_fixed_depth(board, side, depth, {});
                KADOKA_REQUIRE(r.is_exact());
                KADOKA_REQUIRE(r.value.has_value());
                KADOKA_REQUIRE(*r.value == naive_minimax(board, side, depth, false));
                KADOKA_REQUIRE(r.root_moves.size() == legal.size());
                // 最善手は、値が最大で生成順が先の手
                std::optional<Position> expected;
                int expected_value = 0;
                for (const Position move : legal) {
                    Board child = board;
                    rules::apply_move(child, move, side);
                    const int v = -naive_minimax(child, opponent(side), depth - 1, false);
                    if (!expected || v > expected_value) {
                        expected = move;
                        expected_value = v;
                    }
                }
                KADOKA_REQUIRE(r.best_move == expected);
                // 決定的: もう一度同じ結果になる
                const core::SearchResult again = core::search_root_fixed_depth(board, side, depth, {});
                KADOKA_REQUIRE(again.best_move == r.best_move && again.value == r.value && again.nodes == r.nodes);
            }
        }
    }
}

// 置換表を使っても、値と最善手は使わない時と同じ
void test_table_does_not_change_result() {
    const auto [board, side] = random_position(8, 5, 14);
    TranspositionTable table(1 << 14);
    const core::SearchResult plain = core::search_root_fixed_depth(board, side, 4, {});
    const core::SearchResult cached = core::search_root_fixed_depth(board, side, 4, {}, &table);
    KADOKA_REQUIRE(plain.value == cached.value);
    KADOKA_REQUIRE(plain.best_move == cached.best_move);
}

// 深さ0は静的評価だけ、深さ1は1手読みの境界
void test_depth_zero_and_one() {
    const Board board = initial_board(8);
    const core::SearchResult d0 = core::search_root_fixed_depth(board, Player::Black, 0, {});
    KADOKA_REQUIRE(d0.is_exact());
    KADOKA_REQUIRE(d0.value == strong::weighted_static_evaluation(board, Player::Black));
    KADOKA_REQUIRE(!d0.best_move.has_value());
    const core::SearchResult d1 = core::search_root_fixed_depth(board, Player::Black, 1, {});
    KADOKA_REQUIRE(d1.is_exact());
    KADOKA_REQUIRE(d1.best_move.has_value());
    KADOKA_REQUIRE(d1.root_moves.size() == 4);
}

// 根の終局（両者とも打てない）と、パス（片方だけ打てない）
void test_terminal_and_pass() {
    // 黒だけの盤: 両者とも打てない終局
    Board all_black(4);
    for (std::size_t r = 0; r < 4; ++r)
        for (std::size_t c = 0; c < 4; ++c) all_black.set(Position{r, c}, Cell::Black);
    const core::SearchResult t = core::search_root_fixed_depth(all_black, Player::White, 3, {});
    KADOKA_REQUIRE(t.is_exact() && t.terminal && !t.passed);
    KADOKA_REQUIRE(!t.best_move.has_value());
    KADOKA_REQUIRE(t.value == strong::kTerminalScale * (0 - 16));

    // 白が角にいて黒は打てず白だけ打てる盤: 黒番はパス
    Board pass_board = empty_board(4);
    pass_board.set(Position{0, 0}, Cell::White);
    pass_board.set(Position{0, 1}, Cell::Black);
    KADOKA_REQUIRE(!rules::has_legal_move(pass_board, Player::Black));
    KADOKA_REQUIRE(rules::has_legal_move(pass_board, Player::White));
    const core::SearchResult p = core::search_root_fixed_depth(pass_board, Player::Black, 3, {});
    KADOKA_REQUIRE(p.is_exact() && p.passed && !p.terminal);
    KADOKA_REQUIRE(!p.best_move.has_value());
    KADOKA_REQUIRE(p.value == naive_minimax(pass_board, Player::Black, 3, false));
}

// 合法手が1つの時は forced の fast path で、探索しなくても手が確定する
void test_single_legal_move_fast_path() {
    Board board = empty_board(4);
    board.set(Position{0, 0}, Cell::White);
    board.set(Position{0, 1}, Cell::Black);
    const auto legal = rules::legal_moves(board, Player::White);
    KADOKA_REQUIRE(legal.size() == 1);
    const core::SearchResult r = core::search_root_fixed_depth(board, Player::White, 2, {});
    KADOKA_REQUIRE(r.is_exact() && r.forced);
    KADOKA_REQUIRE(r.best_move == legal.front());
    // ノード上限0でも、forced の手は合法手として返るが exact ではなく値は無い
    core::SearchContext zero;
    zero.budget.max_nodes = 0;
    const core::SearchResult z = core::search_root_fixed_depth(board, Player::White, 2, zero);
    KADOKA_REQUIRE(!z.is_exact() && z.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(!z.value.has_value());
}

// ノード上限の境界: 必要ちょうどで完了、1つ足りないと未完了
void test_node_budget_boundary() {
    const auto [board, side] = random_position(6, 3, 10);
    const core::SearchResult full = core::search_root_fixed_depth(board, side, 3, {});
    KADOKA_REQUIRE(full.is_exact() && full.nodes > 0);

    core::SearchContext exactly;
    exactly.budget.max_nodes = full.nodes;
    const core::SearchResult ok = core::search_root_fixed_depth(board, side, 3, exactly);
    KADOKA_REQUIRE(ok.is_exact());
    KADOKA_REQUIRE(ok.value == full.value && ok.best_move == full.best_move);

    core::SearchContext shortage;
    shortage.budget.max_nodes = full.nodes - 1;
    const core::SearchResult cut = core::search_root_fixed_depth(board, side, 3, shortage);
    KADOKA_REQUIRE(!cut.is_exact());
    KADOKA_REQUIRE(cut.status == CompletionStatus::NodeLimit);
    // 未完了は exact な値・最善手を持たない。参考の手は合法手
    KADOKA_REQUIRE(!cut.value.has_value());
    KADOKA_REQUIRE(!cut.best_move.has_value());
    if (cut.provisional_move) {
        const auto legal = rules::legal_moves(board, side);
        KADOKA_REQUIRE(std::find(legal.begin(), legal.end(), *cut.provisional_move) != legal.end());
    }
    // 完了した手の値は厳密な値と一致する
    for (const auto& m : cut.root_moves) {
        const auto it = std::find_if(full.root_moves.begin(), full.root_moves.end(),
            [&](const core::RootMoveResult& f) { return f.move == m.move; });
        KADOKA_REQUIRE(it != full.root_moves.end() && it->value == m.value);
    }
}

// 期限: 偽の時計で境界（期限ちょうどで停止）、探索中の期限切れ、キャンセル
void test_deadline_and_cancel() {
    const auto [board, side] = random_position(8, 7, 14);
    const auto t0 = Clock::time_point{} + std::chrono::seconds(100);

    core::SearchContext ctx;
    ctx.now_fn = &fake_now;
    ctx.deadline.deadline = t0 + std::chrono::milliseconds(10);

    g_fake_now = t0;
    KADOKA_REQUIRE(core::search_root_fixed_depth(board, side, 3, ctx).is_exact());
    // 期限ちょうどは期限切れ（is_expired は >=）で、何も読まない
    g_fake_now = t0 + std::chrono::milliseconds(10);
    const core::SearchResult expired = core::search_root_fixed_depth(board, side, 3, ctx);
    KADOKA_REQUIRE(expired.status == CompletionStatus::Deadline && expired.nodes == 0);
    KADOKA_REQUIRE(!expired.value && !expired.best_move && expired.root_moves.empty());

    // 探索の途中で期限に達する: 打ち切り、部分木の値は exact にならない
    core::SearchContext mid;
    mid.now_fn = &ticking_now;
    g_fake_now = t0;
    mid.deadline.deadline = t0 + std::chrono::milliseconds(3);
    const core::SearchResult cut = core::search_root_fixed_depth(board, side, 6, mid);
    KADOKA_REQUIRE(cut.status == CompletionStatus::Deadline);
    KADOKA_REQUIRE(!cut.is_exact() && !cut.value && !cut.best_move);

    // max_time_ms は開始時刻から数える
    core::SearchContext timed;
    timed.now_fn = &fake_now;
    timed.budget.max_time_ms = 0;
    g_fake_now = t0;
    timed.start = t0;
    KADOKA_REQUIRE(core::search_root_fixed_depth(board, side, 3, timed).status == CompletionStatus::Deadline);
    timed.budget.max_time_ms = 5;
    KADOKA_REQUIRE(core::search_root_fixed_depth(board, side, 3, timed).is_exact());

    // キャンセルは期限・ノード上限より優先する
    core::SearchContext cancel;
    cancel.deadline.cancelled = true;
    cancel.budget.max_nodes = 0;
    const core::SearchResult c = core::search_root_fixed_depth(board, side, 3, cancel);
    KADOKA_REQUIRE(c.status == CompletionStatus::Cancelled || c.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(!c.is_exact());
}

// 打ち切った節は置換表へ格納しない: 未完了の探索の後でも、再探索の結果が基準と一致する
void test_aborted_nodes_not_stored() {
    const auto [board, side] = random_position(8, 9, 14);
    const core::SearchResult reference = core::search_root_fixed_depth(board, side, 4, {});
    TranspositionTable table(1 << 14);
    core::SearchContext limited;
    limited.budget.max_nodes = reference.nodes / 2;
    const core::SearchResult cut = core::search_root_fixed_depth(board, side, 4, limited, &table);
    KADOKA_REQUIRE(!cut.is_exact());
    const core::SearchResult after = core::search_root_fixed_depth(board, side, 4, {}, &table);
    KADOKA_REQUIRE(after.is_exact());
    KADOKA_REQUIRE(after.value == reference.value && after.best_move == reference.best_move);
}

}  // namespace

int main() {
    test_matches_brute_force_on_three_sizes();
    test_table_does_not_change_result();
    test_depth_zero_and_one();
    test_terminal_and_pass();
    test_single_legal_move_fast_path();
    test_node_budget_boundary();
    test_deadline_and_cancel();
    test_aborted_nodes_not_stored();
    return 0;
}
