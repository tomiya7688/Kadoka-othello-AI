#include "misere/search.hpp"

#include <limits>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/search_budget.hpp"

namespace kadoka::othello::misere {
namespace {

/*
{
  "責務": { "SearchContext": "1 回の探索で共有する打ち切り判定と統計を保持する（#323）" },
  "フィールド": {
    "options": "探索の深さと打ち切り条件",
    "evaluator": "葉の評価関数",
    "has_deadline": "時間の上限があるか",
    "deadline": "時間の上限の時刻",
    "nodes": "これまでに数えたノード数",
    "stopped": "打ち切り条件に達して以後の探索を止めるか"
  }
}
*/
struct SearchContext {
    SearchOptions options;
    const LeafEvaluator* evaluator{nullptr};
    bool has_deadline{false};
    std::chrono::steady_clock::time_point deadline{};
    std::uint64_t nodes{0};
    bool stopped{false};
};

/*
{
  "責務": { "completion_status": "探索が止まった時に、共有の判定関数で停止理由を決める（#454）" },
  "処理": [
    "打ち切りに達していなければ Complete を返す（上限ちょうどで完了した探索を途中扱いにしない）",
    "打ち切りに達していれば、ノード上限と時間の期限を SearchBudget / SearchDeadline に渡して decide_completion で決める",
    "0 の上限は無制限として扱う（ノード数の 0 と時間の 0 は nullopt にする）"
  ],
  "引数": { "ctx": "探索の共有状態（停止後の値を使う）" },
  "戻り値": "停止理由。途中で止まっていなければ Complete",
  "副作用": "なし"
}
*/
CompletionStatus completion_status(const SearchContext& ctx) {
    if (!ctx.stopped) return CompletionStatus::Complete;
    SearchBudget budget;
    if (ctx.options.node_budget != 0) budget.max_nodes = ctx.options.node_budget;
    SearchDeadline deadline;
    if (ctx.has_deadline) deadline.deadline = ctx.deadline;
    return decide_completion(budget, deadline, SearchWorkCounts{ctx.nodes, 0},
                             std::chrono::steady_clock::now());
}

/*
{
  "責務": { "count_node": "1 ノードを数え、打ち切り条件に達したら探索を止める" },
  "処理": [
    "ノード数が上限を超えたら止める",
    "時間の上限は 256 ノードごとに時刻を見て判定する（時刻取得の負荷を抑える）"
  ],
  "副作用": "ctx.nodes を増やし、必要なら ctx.stopped を真にする",
  "引数": { "ctx": "探索の共有状態" },
  "戻り値": { "bool": "探索を止めるなら真" }
}
*/
bool count_node(SearchContext& ctx) {
    if (ctx.stopped) return true;
    ++ctx.nodes;
    if (ctx.options.node_budget != 0 && ctx.nodes > ctx.options.node_budget) {
        ctx.stopped = true;
    } else if (ctx.has_deadline && (ctx.nodes & 255U) == 0 &&
               SearchDeadline{ctx.deadline, false}.is_expired(std::chrono::steady_clock::now())) {
        ctx.stopped = true;
    }
    return ctx.stopped;
}

/*
{
  "責務": { "negamax": "手番側視点の点数を alpha-beta の negamax で求める（#323）" },
  "処理": [
    "終局なら負けオセロの規則で採点して返す",
    "深さが 0 以下なら葉の評価関数で評価して返す",
    "手番側に合法手が無ければ、同じ深さで相手番として続ける（パス）",
    "各合法手の子局面を再帰で評価し、alpha-beta で枝刈りする"
  ],
  "引数": {
    "board": "局面（変更しない）",
    "side": "手番側",
    "depth": "残りの深さ",
    "alpha": "下限",
    "beta": "上限",
    "ply": "根からの手数",
    "ctx": "探索の共有状態"
  },
  "戻り値": { "double": "手番側視点の点数（打ち切り時の値は使われない）" }
}
*/
double negamax(
    const Board& board,
    Player side,
    int depth,
    double alpha,
    double beta,
    int ply,
    SearchContext& ctx) {
    if (count_node(ctx)) return 0.0;
    if (is_terminal(board)) return terminal_score(board, side, ply);
    if (depth <= 0) return (*ctx.evaluator)(board, side);

    const Player other = opponent(side);
    const auto moves = rules::legal_moves(board, side);
    if (moves.empty()) {
        // パスは手数を消費しない。両者に手が無い局面は上の終局判定で止まるので無限再帰しない
        return -negamax(board, other, depth, -beta, -alpha, ply + 1, ctx);
    }

    double best = -std::numeric_limits<double>::infinity();
    for (const Position move : moves) {
        Board child = board;
        rules::apply_move(child, move, side);
        const double value = -negamax(child, other, depth - 1, -beta, -alpha, ply + 1, ctx);
        if (ctx.stopped) return 0.0;
        if (value > best) best = value;
        if (best > alpha) alpha = best;
        if (alpha >= beta) break;
    }
    return best;
}

}  // namespace

/*
{
  "責務": { "terminal_score": "終局局面を負けオセロの規則で採点し、手番側視点の点数にする（#323）" },
  "処理": [
    "石数の少ない側を勝ちとして decide_winner で勝者を決める",
    "勝ちは kTerminalWin − ply、負けは −(kTerminalWin − ply)、引き分けは 0（早い決着を優先する）"
  ],
  "引数": {
    "board": "終局局面",
    "side": "採点する側",
    "ply": "根からの手数"
  },
  "戻り値": { "double": "手番側視点の点数" }
}
*/
double terminal_score(const Board& board, Player side, int ply) noexcept {
    const std::size_t black = board.count(Cell::Black);
    const std::size_t white = board.count(Cell::White);
    const Winner winner = decide_winner(black, white, GameVariant::Misere);
    if (winner == Winner::Draw) return 0.0;

    const double magnitude = kTerminalWin - static_cast<double>(ply);
    const bool side_wins = (winner == Winner::Black && side == Player::Black) ||
                           (winner == Winner::White && side == Player::White);
    return side_wins ? magnitude : -magnitude;
}

/*
{
  "責務": { "is_terminal": "両者に合法手が無い、または盤が埋まった終局かを判定する（#323）" },
  "引数": { "board": "判定する盤面" },
  "戻り値": { "bool": "終局なら真" }
}
*/
bool is_terminal(const Board& board) noexcept {
    if (board.full()) return true;
    return !rules::has_legal_move(board, Player::Black) &&
           !rules::has_legal_move(board, Player::White);
}

/*
{
  "責務": { "search_best_move": "負けオセロの局面で、浅い Negamax（alpha-beta）により最善手を求める（#323）" },
  "処理": [
    "根の各合法手について、子局面の値を完全な窓で negamax により求める（診断用に全手の点数を正確に残すため）",
    "同点は合法手の並び順で先のものを選ぶ（決定的）",
    "打ち切り条件に達したら、完了した根の手だけで選ぶ（完了が無ければ先頭の合法手）"
  ],
  "引数": {
    "board": "根の盤面",
    "side": "根の手番側",
    "options": "深さと打ち切り条件",
    "evaluator": "葉の評価関数"
  },
  "戻り値": { "SearchResult": "探索結果" },
  "補足": "合法手が無い根ではパスを表す空の best_move を返す"
}
*/
SearchResult search_best_move(
    const Board& board,
    Player side,
    const SearchOptions& options,
    const LeafEvaluator& evaluator) {
    SearchContext ctx;
    ctx.options = options;
    ctx.evaluator = &evaluator;
    if (options.time_budget.count() > 0) {
        ctx.has_deadline = true;
        ctx.deadline = std::chrono::steady_clock::now() + options.time_budget;
    }

    SearchResult result;
    const Player other = opponent(side);
    const auto moves = rules::legal_moves(board, side);
    const double inf = std::numeric_limits<double>::infinity();

    if (moves.empty()) {
        result.score = -negamax(board, other, options.depth, -inf, inf, 1, ctx);
        result.nodes = ctx.nodes;
        result.timed_out = ctx.stopped;
        result.status = completion_status(ctx);
        return result;
    }

    std::optional<Position> best;
    double best_score = -inf;
    for (const Position move : moves) {
        Board child = board;
        rules::apply_move(child, move, side);
        const double value = -negamax(child, other, options.depth - 1, -inf, inf, 1, ctx);
        if (ctx.stopped) break;
        result.root_scores.emplace_back(move, value);
        // 厳密に大きい時だけ更新するので、同点は先に並んだ手が残る
        if (!best.has_value() || value > best_score) {
            best = move;
            best_score = value;
        }
    }

    result.nodes = ctx.nodes;
    result.timed_out = ctx.stopped;
    result.status = completion_status(ctx);
    if (best.has_value()) {
        result.best_move = best;
        result.score = best_score;
    } else {
        // 完了した手が無い時は先頭の合法手を返す（合法性は保つ）
        result.best_move = moves.front();
        result.score = 0.0;
    }
    return result;
}

}  // namespace kadoka::othello::misere
