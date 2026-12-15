#include "kadoka_othello/exact_solver.hpp"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/board.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace exact = kadoka::othello::standard_exact;
namespace bitboard = kadoka::othello::bitboard_exact;

namespace {

constexpr std::uint64_t kBudget = 10000000ULL;

/*
{
  "責務": { "make_board": "文字列の行（B 黒・W 白・. 空き）から盤面を作る" },
  "引数": { "rows": "行の文字列。長さは盤の一辺と同じ", "size": "盤の一辺" },
  "戻り値": { "Board": "作った盤面" }
}
*/
Board make_board(std::size_t size, const std::vector<std::string>& rows) {
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            const char ch = rows[r][c];
            board.set(Position{r, c}, ch == 'B' ? Cell::Black : ch == 'W' ? Cell::White : Cell::Empty);
        }
    }
    return board;
}

/*
{
  "責務": { "solve": "テスト用に、ビットボード版アダプタで解く" },
  "引数": { "board": "盤面", "side": "手番", "nodes": "ノード上限" },
  "戻り値": { "ExactSolveResult": "結果" }
}
*/
exact::ExactSolveResult solve(const Board& board, Player side, std::uint64_t nodes, bool values = false) {
    exact::ExactSolveRequest request;
    request.board = board;
    request.side = side;
    request.max_nodes = nodes;
    request.want_move_values = values;
    return exact::BitboardExactSolver{}.solve(request);
}

/*
{
  "責務": { "test_wdl_follows_disc_difference_sign": "WDL が石差の符号だけで決まることを固定する" }
}
*/
void test_wdl_follows_disc_difference_sign() {
    KADOKA_REQUIRE(exact::wdl_from_disc_difference(1) == exact::ExactWdl::Win);
    KADOKA_REQUIRE(exact::wdl_from_disc_difference(64) == exact::ExactWdl::Win);
    KADOKA_REQUIRE(exact::wdl_from_disc_difference(0) == exact::ExactWdl::Draw);
    KADOKA_REQUIRE(exact::wdl_from_disc_difference(-1) == exact::ExactWdl::Loss);
    KADOKA_REQUIRE(exact::wdl_from_disc_difference(-64) == exact::ExactWdl::Loss);
}

/*
{
  "責務": { "test_terminal_positions": "両者とも打てない終局で、空きマスを数えず手番側視点の石差を返すことを確かめる" }
}
*/
void test_terminal_positions() {
    // 黒だけの盤: 空きは数えず、黒視点 +3、白視点 -3
    const Board lone = make_board(4, {"BBB.", "....", "....", "...."});
    const auto black = solve(lone, Player::Black, kBudget);
    KADOKA_REQUIRE(black.exact && black.terminal && !black.root_pass);
    KADOKA_REQUIRE(black.status == CompletionStatus::Complete);
    KADOKA_REQUIRE(black.disc_difference == 3 && black.wdl == exact::ExactWdl::Win);
    KADOKA_REQUIRE(black.best_moves.empty());
    const auto white = solve(lone, Player::White, kBudget);
    KADOKA_REQUIRE(white.disc_difference == -3 && white.wdl == exact::ExactWdl::Loss);

    // 8 対 8 の満盤は引分け
    const Board full = make_board(4, {"BBBB", "BBBB", "WWWW", "WWWW"});
    const auto draw = solve(full, Player::Black, kBudget);
    KADOKA_REQUIRE(draw.terminal && draw.disc_difference == 0 && draw.wdl == exact::ExactWdl::Draw);
}

/*
{
  "責務": { "test_pass_root": "片側だけ合法手が無い根を pass として扱い、符号を反転することを確かめる" }
}
*/
void test_pass_root() {
    // 黒は打てず、白は (0,2) で黒 1 枚を返して 3 対 0 になる
    const Board board = make_board(4, {"WB..", "....", "....", "...."});
    const auto black = solve(board, Player::Black, kBudget);
    KADOKA_REQUIRE(black.exact && black.root_pass && !black.terminal);
    KADOKA_REQUIRE(black.disc_difference == -3 && black.wdl == exact::ExactWdl::Loss);
    KADOKA_REQUIRE(black.best_moves.empty() && black.move_values.empty());

    const auto white = solve(board, Player::White, kBudget, true);
    KADOKA_REQUIRE(white.exact && !white.root_pass && !white.terminal);
    KADOKA_REQUIRE(white.disc_difference == 3 && white.wdl == exact::ExactWdl::Win);
    KADOKA_REQUIRE(white.best_moves.size() == 1);
    KADOKA_REQUIRE(white.best_moves[0] == (Position{0, 2}));
    KADOKA_REQUIRE(white.move_values.size() == 1 && white.move_values[0].disc_difference == 3);
}

/*
{
  "責務": { "test_matches_bitboard_direct": "アダプタの結果が solve_root の直接結果と一致し、最善手集合が最大石差の手と一致することを確かめる" }
}
*/
void test_matches_bitboard_direct() {
    for (const std::size_t size : {std::size_t{4}}) {
        Board board(size);
        board.reset();
        for (const Player side : {Player::Black, Player::White}) {
            const std::uint64_t budget = kBudget;
            const auto raw = bitboard::solve_root(board, side, budget);
            if (!raw.completed) continue;
            const auto wrapped = solve(board, side, budget, true);
            KADOKA_REQUIRE(wrapped.exact);
            KADOKA_REQUIRE(wrapped.move_values.size() == raw.moves.size());
            int best = raw.moves.front().disc_difference;
            for (const auto& m : raw.moves) best = std::max(best, m.disc_difference);
            KADOKA_REQUIRE(wrapped.disc_difference == best);
            KADOKA_REQUIRE(wrapped.wdl == exact::wdl_from_disc_difference(best));
            std::size_t expected_best = 0;
            for (std::size_t i = 0; i < raw.moves.size(); ++i) {
                KADOKA_REQUIRE(wrapped.move_values[i].move == raw.moves[i].move);
                KADOKA_REQUIRE(wrapped.move_values[i].disc_difference == raw.moves[i].disc_difference);
                if (raw.moves[i].disc_difference == best) ++expected_best;
            }
            KADOKA_REQUIRE(wrapped.best_moves.size() == expected_best);
            for (const Position& p : wrapped.best_moves) {
                const auto it = std::find_if(raw.moves.begin(), raw.moves.end(),
                    [&](const bitboard::BitboardExactMove& m) { return m.move == p; });
                KADOKA_REQUIRE(it != raw.moves.end() && it->disc_difference == best);
            }
            KADOKA_REQUIRE(wrapped.nodes == raw.nodes);
        }
    }
}

/*
{
  "責務": { "test_provenance_and_rejections": "provenance の内容と、ノード上限 0・大きすぎる盤の拒否を確かめる" }
}
*/
void test_provenance_and_rejections() {
    Board board(4);
    board.reset();
    const auto ok = solve(board, Player::Black, 12345);
    KADOKA_REQUIRE(ok.provenance.solver_name == exact::kBitboardExactSolverName);
    KADOKA_REQUIRE(ok.provenance.solver_version == exact::kBitboardExactSolverVersion);
    KADOKA_REQUIRE(ok.provenance.max_nodes == 12345);
    KADOKA_REQUIRE(ok.provenance.board_size == 4);

    // ノード上限 0 は、終局でも exact にしない
    const auto zero = solve(board, Player::Black, 0);
    KADOKA_REQUIRE(!zero.exact && !zero.wdl && !zero.disc_difference);
    KADOKA_REQUIRE(zero.status == CompletionStatus::NodeLimit);
    KADOKA_REQUIRE(zero.best_moves.empty());
    KADOKA_REQUIRE(!solve(make_board(4, {"BBB.", "....", "....", "...."}), Player::Black, 0).exact);

    // 8x8 の初期局面を 1 ノードで読んでも、部分結果は exact にならない
    Board big(8);
    big.reset();
    const auto partial = solve(big, Player::Black, 1);
    KADOKA_REQUIRE(!partial.exact && !partial.wdl && partial.best_moves.empty());
    KADOKA_REQUIRE(partial.status == CompletionStatus::NodeLimit);

    bool threw = false;
    try {
        (void)solve(Board(10), Player::Black, kBudget);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

}  // namespace

int main() {
    test_wdl_follows_disc_difference_sign();
    test_terminal_positions();
    test_pass_root();
    test_matches_bitboard_direct();
    test_provenance_and_rejections();
    return 0;
}
