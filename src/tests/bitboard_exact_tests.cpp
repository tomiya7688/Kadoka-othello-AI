#include "kadoka_othello/bitboard_exact.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <random>
#include <stdexcept>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/stable_evaluator.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace holdout = kadoka::othello::holdout;
namespace bitboard = kadoka::othello::bitboard_exact;

namespace {

// 参照実装との照合で使うノード上限。残り空きが少ない局面しか照合しないので十分大きい（#207）
constexpr std::uint64_t kReferenceBudget = 100000000ULL;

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
  "責務": { "random_position": "初期局面から固定 seed の合法手で進め、指定の空きマス数の局面を作る" },
  "処理": [
    "手番側に合法手が無ければ相手番にする（両者とも打てなければ途中で止める）",
    "空きマス数が目標以下になったら止める"
  ],
  "引数": {
    "size": "盤の一辺",
    "empties": "目標の空きマス数",
    "seed": "乱数の seed",
    "side": "出力。作った局面の手番"
  },
  "戻り値": { "Board": "作った盤面。目標に届かない時は空きマスが多いまま返す" },
  "副作用": { "side": "手番を書き換える" }
}
*/
Board random_position(std::size_t size, std::size_t empties, std::uint32_t seed, Player& side) {
    Board board(size);
    board.reset();
    side = Player::Black;
    std::mt19937 rng(seed);
    while (board.count(Cell::Empty) > empties) {
        const auto legal = rules::legal_moves(board, side);
        if (legal.empty()) {
            if (!rules::has_legal_move(board, opponent(side))) {
                break;
            }
            side = opponent(side);
            continue;
        }
        const Position pick = legal[rng() % legal.size()];
        rules::apply_move(board, pick, side);
        side = opponent(side);
    }
    return board;
}

/*
{
  "責務": { "expect_same_as_reference": "同じ局面を、ビットボード版と配列版の参照実装で読み、結果が一致することを確かめる" },
  "処理": [
    "参照実装が完了することを前提に、完了の有無・打ち切りの有無・手の並びと各手の石差を比べる",
    "holdout の入口（solve_exact_root）の結果も、ビットボード版と同じであることを比べる"
  ],
  "引数": {
    "board": "盤面",
    "side": "手番"
  },
  "エラー": { "KADOKA_REQUIRE": "どれかが一致しない時に失敗させる" }
}
*/
void expect_same_as_reference(const Board& board, Player side) {
    const CoreState state = make_state(board, side);
    const holdout::ExactRootResult reference =
        holdout::solve_exact_root_reference(state, kReferenceBudget);
    KADOKA_REQUIRE(reference.completed);

    const bitboard::BitboardExactResult fast = bitboard::solve_root(board, side, kReferenceBudget);
    KADOKA_REQUIRE(fast.completed);
    KADOKA_REQUIRE(!fast.budget_exhausted);
    KADOKA_REQUIRE(fast.moves.size() == reference.moves.size());
    for (std::size_t i = 0; i < fast.moves.size(); ++i) {
        KADOKA_REQUIRE(fast.moves[i].move == reference.moves[i].move);
        KADOKA_REQUIRE(fast.moves[i].disc_difference == reference.moves[i].disc_difference);
    }

    // holdout の入口も、盤の一辺が 8 以下ならビットボード版を使い、同じ結果になる
    const holdout::ExactRootResult dispatched = holdout::solve_exact_root(state, kReferenceBudget);
    KADOKA_REQUIRE(dispatched.completed == reference.completed);
    KADOKA_REQUIRE(dispatched.moves.size() == reference.moves.size());
    for (std::size_t i = 0; i < dispatched.moves.size(); ++i) {
        KADOKA_REQUIRE(dispatched.moves[i].move == reference.moves[i].move);
        KADOKA_REQUIRE(dispatched.moves[i].disc_difference == reference.moves[i].disc_difference);
    }
}

/*
{
  "責務": { "test_matches_reference_on_4x4_and_6x6": "4x4 と 6x6 の固定 seed の局面で、ビットボード版が配列版と一致することを確かめる" },
  "処理": ["残り空き 4 から 16 の局面を、seed を変えて複数作り、各局面で全合法手の石差を比べる"]
}
*/
void test_matches_reference_on_4x4_and_6x6() {
    std::size_t compared = 0;
    for (std::uint32_t seed = 1; seed <= 12; ++seed) {
        for (const std::size_t empties : {std::size_t{4}, std::size_t{8}, std::size_t{12}}) {
            Player side = Player::Black;
            const Board board = random_position(4, empties, seed, side);
            if (board.count(Cell::Empty) != empties || rules::legal_moves(board, side).empty()) {
                continue;
            }
            expect_same_as_reference(board, side);
            ++compared;
        }
    }
    KADOKA_REQUIRE(compared >= 20);

    compared = 0;
    for (std::uint32_t seed = 101; seed <= 118; ++seed) {
        for (const std::size_t empties : {std::size_t{10}, std::size_t{13}, std::size_t{16}}) {
            Player side = Player::Black;
            const Board board = random_position(6, empties, seed, side);
            if (board.count(Cell::Empty) != empties || rules::legal_moves(board, side).empty()) {
                continue;
            }
            expect_same_as_reference(board, side);
            ++compared;
        }
    }
    KADOKA_REQUIRE(compared >= 20);
}

/*
{
  "責務": { "test_matches_reference_on_8x8": "8x8 の終盤の局面（残り空き 8 から 10）で、ビットボード版が配列版と一致することを確かめる" },
  "処理": ["固定 seed の局面を複数作り、各局面で全合法手の石差を比べる。配列版が遅いため残り空きは少なくする"]
}
*/
void test_matches_reference_on_8x8() {
    std::size_t compared = 0;
    for (std::uint32_t seed = 201; seed <= 212; ++seed) {
        for (const std::size_t empties : {std::size_t{8}, std::size_t{10}}) {
            Player side = Player::Black;
            const Board board = random_position(8, empties, seed, side);
            if (board.count(Cell::Empty) != empties || rules::legal_moves(board, side).empty()) {
                continue;
            }
            expect_same_as_reference(board, side);
            ++compared;
        }
    }
    KADOKA_REQUIRE(compared >= 10);
}

/*
{
  "責務": { "test_bitboard_matches_naive_search_on_6x6": "6x6 の終盤の局面で、ビットボード版が素朴な全探索（枝刈りなし）と一致することを確かめる" },
  "処理": ["残り空き 6 以下の局面で、全合法手の石差を枝刈りなしの全探索と比べる"]
}
*/
void test_bitboard_matches_naive_search_on_6x6() {
    for (std::uint32_t seed = 301; seed <= 306; ++seed) {
        Player side = Player::Black;
        const Board board = random_position(6, 6, seed, side);
        if (board.count(Cell::Empty) != 6 || rules::legal_moves(board, side).empty()) {
            continue;
        }
        const bitboard::BitboardExactResult fast = bitboard::solve_root(board, side, kReferenceBudget);
        KADOKA_REQUIRE(fast.completed);
        const std::vector<Position> legal = rules::legal_moves(board, side);
        KADOKA_REQUIRE(fast.moves.size() == legal.size());
        for (const bitboard::BitboardExactMove& value : fast.moves) {
            Board child = board;
            rules::apply_move(child, value.move, side);
            // 子局面は相手番。素朴な全探索で、根の手番側の視点の石差を求める
            std::function<int(const Board&, Player, bool)> naive = [&](const Board& b, Player s, bool passed) -> int {
                const auto moves = rules::legal_moves(b, s);
                if (moves.empty()) {
                    if (passed || !rules::has_legal_move(b, opponent(s))) {
                        return static_cast<int>(b.count(to_cell(side))) - static_cast<int>(b.count(to_cell(opponent(side))));
                    }
                    return naive(b, opponent(s), true);
                }
                int best = s == side ? -1000 : 1000;
                for (const Position m : moves) {
                    Board next = b;
                    rules::apply_move(next, m, s);
                    const int v = naive(next, opponent(s), false);
                    best = s == side ? std::max(best, v) : std::min(best, v);
                }
                return best;
            };
            KADOKA_REQUIRE(value.disc_difference == naive(child, opponent(side), false));
        }
    }
}

/*
{
  "責務": { "test_budget_is_reported_by_bitboard": "ノード上限 0 と 1 で打ち切りが報告され、上限が十分なら完了することを確かめる" },
  "処理": ["残り空き 6 の 6x6 局面で、上限 0・1 は完了せず moves が空、十分な上限では完了することを検査する"]
}
*/
void test_budget_is_reported_by_bitboard() {
    Player side = Player::Black;
    const Board board = random_position(6, 10, 401, side);
    const bitboard::BitboardExactResult zero = bitboard::solve_root(board, side, 0);
    KADOKA_REQUIRE(!zero.completed);
    KADOKA_REQUIRE(zero.budget_exhausted);
    KADOKA_REQUIRE(zero.moves.empty());

    const bitboard::BitboardExactResult tight = bitboard::solve_root(board, side, 1);
    KADOKA_REQUIRE(!tight.completed);
    KADOKA_REQUIRE(tight.budget_exhausted);
    KADOKA_REQUIRE(tight.moves.empty());

    const bitboard::BitboardExactResult enough = bitboard::solve_root(board, side, kReferenceBudget);
    KADOKA_REQUIRE(enough.completed);
    KADOKA_REQUIRE(!enough.budget_exhausted);
}

/*
{
  "責務": { "test_exact_completion_status_maps_budget": "上限 0 の打ち切りが NodeLimit になり、完了した読みが Complete になることを確かめる" },
  "処理": ["残り空き 6 の 6x6 局面で、上限 0 の結果は budget_exhausted が真で NodeLimit、十分な上限の結果は Complete になることを検査する"]
}
*/
void test_exact_completion_status_maps_budget() {
    Player side = Player::Black;
    const Board board = random_position(6, 10, 401, side);
    const bitboard::BitboardExactResult zero = bitboard::solve_root(board, side, 0);
    KADOKA_REQUIRE(zero.budget_exhausted);
    KADOKA_REQUIRE(bitboard::exact_completion_status(zero) == CompletionStatus::NodeLimit);

    const bitboard::BitboardExactResult enough = bitboard::solve_root(board, side, kReferenceBudget);
    KADOKA_REQUIRE(enough.completed);
    KADOKA_REQUIRE(bitboard::exact_completion_status(enough) == CompletionStatus::Complete);
}

/*
{
  "責務": { "test_rejects_boards_larger_than_8": "一辺が 8 を超える盤をビットボード版が拒否することを確かめる" },
  "処理": ["10x10 の盤で solve_root を呼び、invalid_argument になることを検査する"]
}
*/
void test_rejects_boards_larger_than_8() {
    const Board board(10);
    bool thrown = false;
    try {
        (void)bitboard::solve_root(board, Player::Black, 1000);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
    KADOKA_REQUIRE(!bitboard::supports_board_size(10));
    KADOKA_REQUIRE(bitboard::supports_board_size(6));
    KADOKA_REQUIRE(bitboard::supports_board_size(8));
}

/*
{
  "責務": { "test_6x6_midgame_matches_reference": "6x6 の固定 seed の中盤局面（残り空き 16）で、ビットボード版が配列版と一致することを確かめる" },
  "処理": ["残り空き 16 の局面を固定 seed で作り、全合法手の石差を配列版の参照実装と比べる。初期局面（残り空き 32）は手動ツールで別に読む"],
  "補足": ["初期局面の完全読みは CTest に入れない（実行時間が長いため）。kadoka_bitboard_exact_tool で実測する"]
}
*/
void test_6x6_midgame_matches_reference() {
    Player side = Player::Black;
    const Board board = random_position(6, 16, 20260601U, side);
    KADOKA_REQUIRE(board.count(Cell::Empty) == 16);
    KADOKA_REQUIRE(!rules::legal_moves(board, side).empty());
    expect_same_as_reference(board, side);
}

/*
{
  "責務": { "expect_moves_equal": "ビットボード版の結果と参照実装の結果の、手の並びと各手の石差が一致することを確かめる（#163）" },
  "引数": {
    "fast": "ビットボード版の結果",
    "reference": "配列版の参照実装の結果"
  },
  "エラー": { "KADOKA_REQUIRE": "どれかが一致しない時に失敗させる" }
}
*/
void expect_moves_equal(const bitboard::BitboardExactResult& fast, const holdout::ExactRootResult& reference) {
    KADOKA_REQUIRE(fast.completed);
    KADOKA_REQUIRE(!fast.budget_exhausted);
    KADOKA_REQUIRE(fast.moves.size() == reference.moves.size());
    for (std::size_t i = 0; i < fast.moves.size(); ++i) {
        KADOKA_REQUIRE(fast.moves[i].move == reference.moves[i].move);
        KADOKA_REQUIRE(fast.moves[i].disc_difference == reference.moves[i].disc_difference);
    }
}

/*
{
  "責務": { "test_stable_discs_match_reference": "確定石の判定が stable_evaluator の証明済み確定石と一致することを、固定 seed の局面で確かめる（#163）" },
  "処理": [
    "4x4・6x6・8x8 の局面を、空きマス数を変えて多数作り、両側の確定石を参照（同じ色の証明済み確定石）と比べる",
    "確定石の判定は保守的なので、参照と 1 マスでも違えば失敗させる（近似の確定石を exact の境界に使わないため）"
  ]
}
*/
void test_stable_discs_match_reference() {
    std::size_t checked = 0;
    for (const std::size_t size : {std::size_t{4}, std::size_t{6}, std::size_t{8}}) {
        for (std::uint32_t seed = 501; seed <= 530; ++seed) {
            for (const std::size_t empties : {std::size_t{0}, std::size_t{6}, std::size_t{16}, std::size_t{40}}) {
                Player side = Player::Black;
                const Board board = random_position(size, empties, seed, side);
                const std::vector<bool> reference = stable::compute_proven_mask(board);
                for (const Player owner : {Player::Black, Player::White}) {
                    const std::uint64_t bits = bitboard::proven_stable_discs(board, owner);
                    for (std::size_t row = 0; row < size; ++row) {
                        for (std::size_t col = 0; col < size; ++col) {
                            const bool expected =
                                reference[row * size + col] && board.at(Position{row, col}) == to_cell(owner);
                            const bool actual = ((bits >> (row * 8 + col)) & 1U) != 0;
                            KADOKA_REQUIRE(expected == actual);
                        }
                    }
                    ++checked;
                }
            }
        }
    }
    KADOKA_REQUIRE(checked > 0);
}

/*
{
  "責務": { "test_pruning_keeps_values_and_reduces_nodes": "確定石の枝刈り・偶奇の並べ替えを切り替えても石差が変わらず、枝刈りでノード数が減ることを確かめる（#163）" },
  "処理": [
    "6x6 と 8x8 の終盤の局面（空き 8 から 16）を固定 seed で作り、4 通りの設定（両方切る・枝刈りだけ・並べ替えだけ・両方使う）で読む",
    "どの設定の結果も、配列版の参照実装と手の並びと石差が一致しなければ失敗させる",
    "全局面の合計ノード数は、枝刈りを使うと使わない時より少なくなることを確かめる"
  ]
}
*/
void test_pruning_keeps_values_and_reduces_nodes() {
    const bitboard::ExactSearchOptions none{false, false};
    const bitboard::ExactSearchOptions stability_only{true, false};
    const bitboard::ExactSearchOptions parity_only{false, true};
    const bitboard::ExactSearchOptions both{true, true};
    std::uint64_t nodes_none = 0;
    std::uint64_t nodes_stability = 0;
    std::uint64_t nodes_parity = 0;
    std::uint64_t nodes_both = 0;
    std::size_t compared = 0;
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}}) {
        for (std::uint32_t seed = 601; seed <= 612; ++seed) {
            for (const std::size_t empties : {std::size_t{8}, std::size_t{12}, std::size_t{16}}) {
                if (size == 8 && empties == 16) {
                    continue;
                }
                Player side = Player::Black;
                const Board board = random_position(size, empties, seed, side);
                if (board.count(Cell::Empty) != empties || rules::legal_moves(board, side).empty()) {
                    continue;
                }
                const CoreState state = make_state(board, side);
                const holdout::ExactRootResult reference =
                    holdout::solve_exact_root_reference(state, kReferenceBudget);
                KADOKA_REQUIRE(reference.completed);

                const auto r_none = bitboard::solve_root(board, side, kReferenceBudget, none);
                const auto r_stability = bitboard::solve_root(board, side, kReferenceBudget, stability_only);
                const auto r_parity = bitboard::solve_root(board, side, kReferenceBudget, parity_only);
                const auto r_both = bitboard::solve_root(board, side, kReferenceBudget, both);
                expect_moves_equal(r_none, reference);
                expect_moves_equal(r_stability, reference);
                expect_moves_equal(r_parity, reference);
                expect_moves_equal(r_both, reference);
                nodes_none += r_none.nodes;
                nodes_stability += r_stability.nodes;
                nodes_parity += r_parity.nodes;
                nodes_both += r_both.nodes;
                ++compared;
            }
        }
    }
    KADOKA_REQUIRE(compared > 0);
    // 確定石の枝刈りは、使うだけでノード数を減らす（測定では約 18% 減）
    KADOKA_REQUIRE(nodes_stability < nodes_none);
    // 偶数の並べ替えは測定で増えたため既定では使わない。値が変わらないことは上の比較で確かめる
    KADOKA_REQUIRE(!bitboard::ExactSearchOptions{}.parity_ordering);
}

/*
{
  "責務": { "expect_small_matches_root": "同じ局面を solve_small_root と solve_root で読み、完了・手の並び・各手の石差が一致することを確かめる" },
  "引数": {
    "board": "盤面（空きマスは 4 以下）",
    "side": "手番"
  },
  "エラー": { "KADOKA_REQUIRE": "どれかが一致しない時に失敗させる" }
}
*/
void expect_small_matches_root(const Board& board, Player side) {
    const bitboard::BitboardExactResult small = bitboard::solve_small_root(board, side, kReferenceBudget);
    const bitboard::BitboardExactResult full = bitboard::solve_root(board, side, kReferenceBudget);
    KADOKA_REQUIRE(small.completed);
    KADOKA_REQUIRE(!small.budget_exhausted);
    KADOKA_REQUIRE(full.completed);
    KADOKA_REQUIRE(small.moves.size() == full.moves.size());
    for (std::size_t i = 0; i < small.moves.size(); ++i) {
        KADOKA_REQUIRE(small.moves[i].move == full.moves[i].move);
        KADOKA_REQUIRE(small.moves[i].disc_difference == full.moves[i].disc_difference);
    }
}

/*
{
  "責務": { "test_small_root_matches_root_on_few_empties": "空き 1 から 4 の固定 seed の局面で、小さい完全読みが solve_root と一致することを確かめる" },
  "処理": ["4x4・6x6・8x8 で、空き 1 から 4 の局面を seed を変えて作り、全合法手の石差を比べる"]
}
*/
void test_small_root_matches_root_on_few_empties() {
    std::size_t compared = 0;
    for (const std::size_t size : {std::size_t{4}, std::size_t{6}, std::size_t{8}}) {
        for (std::uint32_t seed = 401; seed <= 430; ++seed) {
            for (const std::size_t empties : {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}}) {
                Player side = Player::Black;
                const Board board = random_position(size, empties, seed, side);
                if (board.count(Cell::Empty) != empties || rules::legal_moves(board, side).empty()) {
                    continue;
                }
                expect_small_matches_root(board, side);
                ++compared;
            }
        }
    }
    // 3 つの盤サイズ・4 通りの空き数で、十分な数の局面を比べたことを確かめる
    KADOKA_REQUIRE(compared >= 100);
}

/*
{
  "責務": { "test_small_root_handles_no_move_root": "根の手番に合法手が無い局面の扱いを確かめる（solve_root と同じ規約）" },
  "処理": [
    "空きマスを 1 つだけ残し、両者とも打てない盤を作る。根は completed で moves 空、nodes は 0",
    "空きマスが無い盤も、合法手が無いので completed かつ moves 空になることを確かめる"
  ]
}
*/
void test_small_root_handles_no_move_root() {
    // 4x4 の盤で、空きマスを 1 つだけ残す。全て黒なので、白も黒も挟めず打てない
    Board board(4);
    board.reset();
    std::size_t compared = 0;
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            board.set(Position{row, col}, Cell::Black);
        }
    }
    board.set(Position{3, 3}, Cell::Empty);
    // 白に合法手が無いので、根は完了し moves は空（石差は終局の値として計算しない）
    const bitboard::BitboardExactResult terminal = bitboard::solve_small_root(board, Player::White, kReferenceBudget);
    KADOKA_REQUIRE(terminal.completed);
    KADOKA_REQUIRE(terminal.moves.empty());
    KADOKA_REQUIRE(terminal.nodes == 0);
    ++compared;

    // 空きマスが無い盤（終局）も、合法手が無いので completed になる
    Board full(4);
    full.reset();
    for (std::size_t row = 0; row < 4; ++row) {
        for (std::size_t col = 0; col < 4; ++col) {
            full.set(Position{row, col}, Cell::Black);
        }
    }
    const bitboard::BitboardExactResult no_empty = bitboard::solve_small_root(full, Player::Black, kReferenceBudget);
    KADOKA_REQUIRE(no_empty.completed);
    KADOKA_REQUIRE(no_empty.moves.empty());
    ++compared;
    KADOKA_REQUIRE(compared == 2);
}

/*
{
  "責務": { "test_small_root_limits_and_budget": "空きマスの上限・盤の大きさ・ノード上限の扱いを確かめる" },
  "処理": [
    "空き 5 の局面は std::invalid_argument で拒否する",
    "一辺 10 の盤は拒否する",
    "ノード上限 0 は打ち切りになり、上限が小さい時は未完了で手を空にする"
  ]
}
*/
void test_small_root_limits_and_budget() {
    Player side = Player::Black;
    const Board five = random_position(6, 5, 501, side);
    KADOKA_REQUIRE(five.count(Cell::Empty) == 5);
    bool rejected = false;
    try {
        (void)bitboard::solve_small_root(five, side, kReferenceBudget);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    const Board big = Board(10);
    rejected = false;
    try {
        (void)bitboard::solve_small_root(big, Player::Black, kReferenceBudget);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    const Board four = random_position(6, 4, 502, side);
    KADOKA_REQUIRE(four.count(Cell::Empty) == 4);
    const bitboard::BitboardExactResult zero = bitboard::solve_small_root(four, side, 0);
    KADOKA_REQUIRE(!zero.completed);
    KADOKA_REQUIRE(zero.budget_exhausted);
    KADOKA_REQUIRE(zero.moves.empty());

    const bitboard::BitboardExactResult tight = bitboard::solve_small_root(four, side, 2);
    KADOKA_REQUIRE(!tight.completed);
    KADOKA_REQUIRE(tight.budget_exhausted);
    KADOKA_REQUIRE(tight.moves.empty());
    KADOKA_REQUIRE(bitboard::kSmallEmptiesMaxEmpties == 4);
}

}  // namespace

int main() {
    test_matches_reference_on_4x4_and_6x6();
    test_matches_reference_on_8x8();
    test_bitboard_matches_naive_search_on_6x6();
    test_budget_is_reported_by_bitboard();
    test_rejects_boards_larger_than_8();
    test_exact_completion_status_maps_budget();
    test_6x6_midgame_matches_reference();
    test_stable_discs_match_reference();
    test_pruning_keeps_values_and_reduces_nodes();
    test_small_root_matches_root_on_few_empties();
    test_small_root_handles_no_move_root();
    test_small_root_limits_and_budget();
    return 0;
}
