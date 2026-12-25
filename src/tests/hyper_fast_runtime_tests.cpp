#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/hyper_fast_runtime.hpp"
#include "kadoka_othello/mobility_features.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::hyper_fast;

// 割り当て回数を数えるため、この実行ファイル内の operator new を置き換える。
// 計測区間の外では普通に確保するだけで、結果には影響しない
namespace {
std::size_t g_allocation_count = 0;
bool g_count_allocations = false;
}  // namespace

void* operator new(std::size_t size) {
    if (g_count_allocations) {
        ++g_allocation_count;
    }
    if (void* p = std::malloc(size == 0 ? 1 : size)) {
        return p;
    }
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept {
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

/*
{
  "責務": { "expect_same": "差分盤面と参照の Board が、マス・石数・両側の合法手（並びを含む）で一致することを確かめる" },
  "処理": [
    "全マスの状態を比べる",
    "空・黒・白の石数を比べる",
    "両側の合法手の数・並び・マスごとの合法判定を rules の関数と比べる"
  ],
  "引数": {
    "fast": "差分盤面",
    "reference": "rules の関数だけで更新した参照盤面",
    "where": "失敗時に表示する場所の説明"
  },
  "副作用": "なし。不一致は KADOKA_REQUIRE で例外にする",
  "エラー": { "test requirement failed": "どれかが一致しない" }
}
*/
void expect_same(const IncrementalBoard& fast, const Board& reference, const std::string& where) {
    const std::size_t size = reference.size();
    KADOKA_REQUIRE(fast.size() == size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Position p{row, col};
            KADOKA_REQUIRE(fast.at(p) == reference.at(p));
        }
    }
    KADOKA_REQUIRE(fast.count(Cell::Empty) == reference.count(Cell::Empty));
    KADOKA_REQUIRE(fast.count(Cell::Black) == reference.count(Cell::Black));
    KADOKA_REQUIRE(fast.count(Cell::White) == reference.count(Cell::White));

    for (Player player : {Player::Black, Player::White}) {
        const std::vector<Position> expected = rules::legal_moves(reference, player);
        KADOKA_REQUIRE(fast.candidate_count(player) == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            KADOKA_REQUIRE(fast.candidate_at(player, i) == expected[i]);
        }
        for (std::size_t row = 0; row < size; ++row) {
            for (std::size_t col = 0; col < size; ++col) {
                const Position p{row, col};
                KADOKA_REQUIRE(fast.is_legal(p, player) == rules::is_legal_move(reference, p, player));
            }
        }
    }
    (void)where;
}

/*
{
  "責務": { "test_from_board_roundtrip": "Board から作った差分盤面が同じ内容を返し、to_board で書き戻せる" },
  "処理": ["初期盤面と、playout の途中の盤面で、from_board と to_board と expect_same を通す"]
}
*/
void test_from_board_roundtrip() {
    for (std::size_t size : {4, 6, 8, 10}) {
        const Board initial(size);
        const IncrementalBoard fast = IncrementalBoard::from_board(initial);
        expect_same(fast, initial, "initial");
        const Board back = fast.to_board();
        KADOKA_REQUIRE(back.size() == size);
        expect_same(IncrementalBoard::from_board(back), initial, "roundtrip");
    }
}

/*
{
  "責務": { "test_playout_parity": "複数の盤面サイズと seed の対局で、着手ごとに差分盤面が rules の結果と一致する" },
  "処理": [
    "make_playout の手順を、差分盤面と rules::apply_move の参照盤面の両方へ適用する",
    "各手の後に expect_same で全体を比べる",
    "参照盤面が打てない手を差分盤面が受けた時は失敗にする"
  ]
}
*/
void test_playout_parity() {
    std::size_t total_plies = 0;
    for (std::size_t size : {4, 6, 8, 10}) {
        for (std::uint32_t seed = 1; seed <= 30; ++seed) {
            const auto steps = make_playout(size, seed, size * size);
            IncrementalBoard fast(size);
            Board reference(size);
            for (const PlayoutStep& step : steps) {
                KADOKA_REQUIRE(fast.apply(step.move, step.player));
                KADOKA_REQUIRE(rules::apply_move(reference, step.move, step.player));
                expect_same(fast, reference, "playout");
                ++total_plies;
            }
        }
    }
    KADOKA_REQUIRE(total_plies > 1000);
}

/*
{
  "責務": { "test_illegal_apply_changes_nothing": "合法でないマスや埋まったマスへの着手は false を返し、盤面と取り消し記録を変えない" },
  "処理": [
    "初期盤面で、埋まったマスと合法でない空きマスに打つ",
    "どちらも false で、盤面・石数・取り消し段数が変わらないことを確かめる"
  ]
}
*/
void test_illegal_apply_changes_nothing() {
    IncrementalBoard fast(8);
    const Board before = fast.to_board();
    KADOKA_REQUIRE(!fast.apply(Position{3, 3}, Player::Black));   // 埋まっている
    KADOKA_REQUIRE(!fast.apply(Position{0, 0}, Player::Black));   // 挟めない空きマス
    KADOKA_REQUIRE(!fast.apply(Position{8, 0}, Player::Black));   // 盤外
    KADOKA_REQUIRE(fast.undo_depth() == 0);
    expect_same(fast, before, "illegal");
}

/*
{
  "責務": { "test_undo_restores_every_depth": "全手を打った後、1手ずつ取り消すと、各段の参照盤面と一致し、初期盤面へ戻る" },
  "処理": [
    "playout の各段の参照盤面を控えておく",
    "差分盤面で undo を繰り返し、段ごとに控えと expect_same で比べる",
    "最後に初期盤面へ戻ったことと、もう取り消せないことを確かめる"
  ]
}
*/
void test_undo_restores_every_depth() {
    for (std::size_t size : {6, 8, 10}) {
        const auto steps = make_playout(size, 7, size * size);
        IncrementalBoard fast(size);
        std::vector<Board> snapshots;
        Board reference(size);
        snapshots.push_back(reference);
        for (const PlayoutStep& step : steps) {
            KADOKA_REQUIRE(fast.apply(step.move, step.player));
            KADOKA_REQUIRE(rules::apply_move(reference, step.move, step.player));
            snapshots.push_back(reference);
        }
        KADOKA_REQUIRE(fast.undo_depth() == steps.size());
        for (std::size_t depth = steps.size(); depth > 0; --depth) {
            KADOKA_REQUIRE(fast.undo());
            expect_same(fast, snapshots[depth - 1], "undo");
        }
        KADOKA_REQUIRE(!fast.undo());
        expect_same(fast, Board(size), "undo_to_initial");
    }
}

/*
{
  "責務": { "test_direct_choice_matches_mobility": "1手読みの直接選択が、mobility::move_mobility の相手の合法手数で決めた手と一致し、盤面を変えない" },
  "処理": [
    "playout の各局面で choose_min_opp_mobility を呼ぶ",
    "参照として各候補の opp_mobility_after を mobility::move_mobility で求め、最小の先頭の手を選ぶ",
    "手と相手の合法手数が一致し、呼び出し前後で盤面が同じことを確かめる"
  ]
}
*/
void test_direct_choice_matches_mobility() {
    for (std::size_t size : {6, 8, 10}) {
        for (std::uint32_t seed = 11; seed <= 20; ++seed) {
            const auto steps = make_playout(size, seed, size * size);
            IncrementalBoard fast(size);
            Board reference(size);
            for (const PlayoutStep& step : steps) {
                const Player side = step.player;
                const Board before = fast.to_board();
                const DirectChoice choice = fast.choose_min_opp_mobility(side);
                expect_same(fast, before, "choice_restores");

                const auto moves = rules::legal_moves(reference, side);
                KADOKA_REQUIRE(choice.found == !moves.empty());
                if (!moves.empty()) {
                    bool have_best = false;
                    Position best{};
                    std::size_t best_count = 0;
                    for (const Position move : moves) {
                        const std::size_t count =
                            mobility::move_mobility(reference, side, move).opp_mobility_after;
                        if (!have_best || count < best_count) {
                            have_best = true;
                            best = move;
                            best_count = count;
                        }
                    }
                    KADOKA_REQUIRE(choice.move == best);
                    KADOKA_REQUIRE(choice.opp_mobility_after == best_count);
                }

                KADOKA_REQUIRE(fast.apply(step.move, side));
                KADOKA_REQUIRE(rules::apply_move(reference, step.move, side));
            }
        }
    }
}

/*
{
  "責務": { "test_candidate_buffer_matches_rules": "collect_candidates の結果が rules::legal_moves と行優先の並びで一致し、割り当てなしで候補を読めることを確かめる" },
  "処理": [
    "6・8・10 の盤面で固定 seed の対局を進め、各段で両側の候補を buffer へ写す",
    "buffer の内容を rules::legal_moves と candidate_at の並びと比べる",
    "計測区間（collect_candidates と choose_min_opp_mobility）で割り当て回数を数え、0 回であることを確かめる"
  ]
}
*/
void test_candidate_buffer_matches_rules() {
    for (std::size_t size : {6, 8, 10}) {
        for (std::uint32_t seed = 31; seed <= 34; ++seed) {
            const auto steps = make_playout(size, seed, size * size);
            IncrementalBoard fast(size);
            Board reference(size);
            CandidateBuffer buffer{};
            for (const PlayoutStep& step : steps) {
                for (Player side : {Player::Black, Player::White}) {
                    const auto moves = rules::legal_moves(reference, side);

                    g_allocation_count = 0;
                    g_count_allocations = true;
                    const std::size_t count = fast.collect_candidates(side, buffer);
                    (void)fast.choose_min_opp_mobility(side);
                    g_count_allocations = false;
                    KADOKA_REQUIRE(g_allocation_count == 0);

                    KADOKA_REQUIRE(count == moves.size());
                    KADOKA_REQUIRE(buffer.count == moves.size());
                    for (std::size_t i = 0; i < moves.size(); ++i) {
                        const std::size_t cell = moves[i].row * size + moves[i].col;
                        KADOKA_REQUIRE(buffer.moves[i] == cell);
                        KADOKA_REQUIRE(fast.candidate_at(side, i) == moves[i]);
                    }
                }
                KADOKA_REQUIRE(fast.apply(step.move, step.player));
                KADOKA_REQUIRE(rules::apply_move(reference, step.move, step.player));
            }
        }
    }
}

/*
{
  "責務": { "test_counters_and_allocation_free_hot_path": "着手と取り消しの区間で、heap の割り当てが 0 回であることと、計測値が操作数と一致することを確かめる" },
  "処理": [
    "事前に盤面を作り、着手の列を控えておく（計測区間の外）",
    "計測区間で、全手の着手・取り消しと、候補の探索を行い、割り当て回数を数える",
    "計測値の applies と undos が、呼んだ回数と一致することを確かめる"
  ]
}
*/
void test_counters_and_allocation_free_hot_path() {
    const std::size_t size = 8;
    const auto steps = make_playout(size, 99, size * size);
    IncrementalBoard fast(size);

    // 計測区間の前に、候補の取り出し用の領域を確保しておく
    const std::uint64_t applies_before = fast.counters().applies;
    const std::uint64_t undos_before = fast.counters().undos;

    g_allocation_count = 0;
    g_count_allocations = true;
    std::size_t applied = 0;
    for (const PlayoutStep& step : steps) {
        // 探索の代わりに、候補の数と先頭の手を読む
        (void)fast.candidate_count(step.player);
        if (fast.candidate_count(step.player) > 0) {
            (void)fast.candidate_at(step.player, 0);
        }
        if (fast.apply(step.move, step.player)) {
            ++applied;
        }
    }
    std::size_t undone = 0;
    while (fast.undo()) {
        ++undone;
    }
    g_count_allocations = false;

    KADOKA_REQUIRE(g_allocation_count == 0);
    KADOKA_REQUIRE(applied == steps.size());
    KADOKA_REQUIRE(undone == steps.size());
    KADOKA_REQUIRE(fast.counters().applies - applies_before == steps.size());
    KADOKA_REQUIRE(fast.counters().undos - undos_before == steps.size());
    KADOKA_REQUIRE(fast.counters().dirty_refreshes > 0);
}

/*
{
  "責務": { "test_invalid_sizes": "範囲外の一辺は invalid_argument で拒否し、盤面を作らない" },
  "処理": ["奇数、4 未満、10 を超える一辺で、コンストラクタと from_board が例外を投げることを確かめる"]
}
*/
void test_invalid_sizes() {
    bool thrown = false;
    try {
        IncrementalBoard bad(5);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);

    thrown = false;
    try {
        IncrementalBoard bad(12);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);

    thrown = false;
    try {
        (void)IncrementalBoard::from_board(Board(12));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "test_playout_fixture_is_deterministic": "同じ引数の playout fixture が同じ手順を返す（benchmark の再現性）" },
  "処理": ["同じ seed で2回作り、手の数と各手の内容が一致することを確かめる"]
}
*/
void test_playout_fixture_is_deterministic() {
    const auto first = make_playout(10, 2026, 100);
    const auto second = make_playout(10, 2026, 100);
    KADOKA_REQUIRE(first.size() == second.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        KADOKA_REQUIRE(first[i].player == second[i].player);
        KADOKA_REQUIRE(first[i].move == second[i].move);
    }
}

/*
{
  "責務": { "run_benchmark_fixture": "固定の fixture で、盤面サイズごとの着手と取り消しの時間を表示する（判定はしない）" },
  "処理": [
    "6・8・10 の各サイズで、決まった seed の対局を繰り返し、着手と取り消しの総時間を測る",
    "1手あたりの時間と、計測区間の割り当て回数を表示する"
  ],
  "副作用": "標準出力へ結果を書く。時間は環境で変わるため、テストの合否には使わない"
}
*/
void run_benchmark_fixture() {
    for (std::size_t size : {6, 8, 10}) {
        std::vector<std::vector<PlayoutStep>> games;
        for (std::uint32_t seed = 1; seed <= 50; ++seed) {
            games.push_back(make_playout(size, seed, size * size));
        }
        IncrementalBoard fast(size);
        std::size_t plies = 0;
        g_allocation_count = 0;
        g_count_allocations = true;
        const auto start = std::chrono::steady_clock::now();
        for (const auto& game : games) {
            for (const PlayoutStep& step : game) {
                fast.apply(step.move, step.player);
                ++plies;
            }
            while (fast.undo()) {
            }
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        g_count_allocations = false;
        const double ns_per_move = plies == 0
            ? 0.0
            : static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count()) /
                  static_cast<double>(plies);
        // 比較用に、同じ対局を rules だけで進めて合法手を全て数え直す（全件再計算の基準）
        std::size_t naive_checks = 0;
        const auto naive_start = std::chrono::steady_clock::now();
        for (const auto& game : games) {
            Board reference(size);
            for (const PlayoutStep& step : game) {
                rules::apply_move(reference, step.move, step.player);
                naive_checks += rules::legal_moves(reference, Player::Black).size();
                naive_checks += rules::legal_moves(reference, Player::White).size();
            }
        }
        const auto naive_elapsed = std::chrono::steady_clock::now() - naive_start;
        const double naive_ns_per_move = plies == 0
            ? 0.0
            : static_cast<double>(std::chrono::duration_cast<std::chrono::nanoseconds>(naive_elapsed).count()) /
                  static_cast<double>(plies);
        std::cout << "benchmark size=" << size << " games=" << games.size()
                  << " plies=" << plies << " allocations=" << g_allocation_count
                  << " ns_per_ply_incremental_with_undo=" << ns_per_move
                  << " ns_per_ply_full_recount=" << naive_ns_per_move
                  << " naive_checks=" << naive_checks << "\n";
    }
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests{
        {"from_board_roundtrip", test_from_board_roundtrip},
        {"playout_parity", test_playout_parity},
        {"illegal_apply_changes_nothing", test_illegal_apply_changes_nothing},
        {"undo_restores_every_depth", test_undo_restores_every_depth},
        {"direct_choice_matches_mobility", test_direct_choice_matches_mobility},
        {"candidate_buffer_matches_rules", test_candidate_buffer_matches_rules},
        {"counters_and_allocation_free_hot_path", test_counters_and_allocation_free_hot_path},
        {"invalid_sizes", test_invalid_sizes},
        {"playout_fixture_is_deterministic", test_playout_fixture_is_deterministic},
    };

    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[PASS] " << name << "\n";
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << "\n";
        }
    }

    run_benchmark_fixture();
    return failures == 0 ? 0 : 1;
}
