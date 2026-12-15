#include "kadoka_othello/exact_solver.hpp"

#include <algorithm>
#include <stdexcept>

#include "kadoka_othello/bitboard_exact.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::standard_exact {

/*
{
  "責務": { "wdl_from_disc_difference": "石差の符号から WDL を決める" },
  "引数": { "disc_difference": "手番側視点の石差" },
  "戻り値": { "ExactWdl": "勝敗引分け" }
}
*/
ExactWdl wdl_from_disc_difference(int disc_difference) noexcept {
    if (disc_difference > 0) return ExactWdl::Win;
    if (disc_difference < 0) return ExactWdl::Loss;
    return ExactWdl::Draw;
}

namespace {

/*
{
  "責務": { "fill_value": "厳密な石差から wdl と disc_difference を埋め、完了にする" },
  "引数": { "result": "書き込む結果", "disc_difference": "根の手番側視点の石差" },
  "副作用": { "result": "exact・status・wdl・disc_difference を書き換える" }
}
*/
void fill_value(ExactSolveResult& result, int disc_difference) {
    result.exact = true;
    result.status = CompletionStatus::Complete;
    result.disc_difference = disc_difference;
    result.wdl = wdl_from_disc_difference(disc_difference);
}

}  // namespace

/*
{
  "責務": { "BitboardExactSolver::solve": "ExactSolver 契約でビットボード版を呼ぶ" },
  "引数": { "request": "入力" },
  "戻り値": { "ExactSolveResult": "結果" },
  "エラー": { "std::invalid_argument": "盤の一辺が 8 を超える" }
}
*/
ExactSolveResult BitboardExactSolver::solve(const ExactSolveRequest& request) const {
    if (!bitboard_exact::supports_board_size(request.board.size())) {
        throw std::invalid_argument("standard exact solver (bitboard) supports boards up to 8x8");
    }
    ExactSolveResult result;
    result.provenance = ExactSolverProvenance{
        kBitboardExactSolverName,
        kBitboardExactSolverVersion,
        request.max_nodes,
        request.board.size()};
    // ノード上限 0 は、終局でも exact にしない（既存の solve_root と同じ扱い）
    if (request.max_nodes == 0) {
        return result;
    }

    const Board& board = request.board;
    const bool side_has_move = rules::has_legal_move(board, request.side);
    if (!side_has_move && !rules::has_legal_move(board, opponent(request.side))) {
        // 両者とも打てない終局。空きマスは数えない
        const int diff = static_cast<int>(board.count(to_cell(request.side))) -
                         static_cast<int>(board.count(to_cell(opponent(request.side))));
        fill_value(result, diff);
        result.terminal = true;
        return result;
    }

    // pass の根は相手番で解き、値の符号を反転する
    const Player solver_side = side_has_move ? request.side : opponent(request.side);
    const int sign = side_has_move ? 1 : -1;
    const bitboard_exact::BitboardExactResult raw =
        bitboard_exact::solve_root(board, solver_side, request.max_nodes);
    result.nodes = raw.nodes;
    result.status = bitboard_exact::exact_completion_status(raw);
    if (!raw.completed || raw.moves.empty()) {
        return result;
    }

    int best = raw.moves.front().disc_difference;
    for (const auto& move : raw.moves) {
        best = std::max(best, move.disc_difference);
    }
    fill_value(result, sign * best);
    if (!side_has_move) {
        result.root_pass = true;
        return result;
    }
    for (const auto& move : raw.moves) {
        if (request.want_best_moves && move.disc_difference == best) {
            result.best_moves.push_back(move.move);
        }
        if (request.want_move_values) {
            result.move_values.push_back(ExactMoveValue{move.move, move.disc_difference});
        }
    }
    return result;
}

}  // namespace kadoka::othello::standard_exact
