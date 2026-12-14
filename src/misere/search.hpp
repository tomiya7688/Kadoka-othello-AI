#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/search_budget.hpp"

namespace kadoka::othello::misere {

// 終局の勝ちを表す点数（引き分けは 0、負けは −kTerminalWin）。葉の評価値より十分大きい
inline constexpr double kTerminalWin = 1000.0;

/*
{
  "責務": { "LeafEvaluator": "深さの限界に達した局面を、手番側視点の点数に変換する関数（#323）" },
  "引数": { "board": "評価する盤面", "side": "手番側（この側に有利な値を正とする）" },
  "戻り値": { "double": "手番側視点の点数" }
}
*/
using LeafEvaluator = std::function<double(const Board&, Player)>;

/*
{
  "責務": { "SearchOptions": "浅い探索の深さと打ち切り条件を保持する（#323）" },
  "フィールド": {
    "depth": "根から数えた探索の深さ（手数）。1 は子局面を葉評価するだけ（探索なしの 1 手読み）、2 以上は alpha-beta で読む。1 未満は 1 と同じに扱う",
    "node_budget": "探索するノード数の上限。0 は無制限",
    "time_budget": "探索に使う時間の上限。0 は無制限"
  }
}
*/
struct SearchOptions {
    int depth{2};
    std::uint64_t node_budget{0};
    std::chrono::milliseconds time_budget{0};
};

/*
{
  "責務": { "SearchResult": "探索の結果（最善手・点数・根の各手の点数・打ち切り情報）を保持する（#323）" },
  "フィールド": {
    "best_move": "選んだ手。合法手が無い時は空（パス）",
    "score": "最善手の点数（根の手番側視点）",
    "root_scores": "根の各合法手とその点数（並び順は合法手の順）",
    "nodes": "探索したノード数",
    "timed_out": "打ち切り条件（時間またはノード数）に達して途中で止まったか。停止理由の区別は status を見る",
    "status": "停止理由（SearchBudget の共有型）。上限に達せず完了した時は Complete、時間の期限は Deadline、ノード数の上限は NodeLimit。途中で止まった結果は exact として扱わない（#454）"
  }
}
*/
struct SearchResult {
    std::optional<Position> best_move;
    double score{0.0};
    std::vector<std::pair<Position, double>> root_scores;
    std::uint64_t nodes{0};
    bool timed_out{false};
    CompletionStatus status{CompletionStatus::Complete};
};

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
[[nodiscard]] double terminal_score(const Board& board, Player side, int ply) noexcept;

/*
{
  "責務": { "is_terminal": "両者に合法手が無い、または盤が埋まった終局かを判定する（#323）" },
  "引数": { "board": "判定する盤面" },
  "戻り値": { "bool": "終局なら真" }
}
*/
[[nodiscard]] bool is_terminal(const Board& board) noexcept;

/*
{
  "責務": { "search_best_move": "負けオセロの局面で、浅い Negamax（alpha-beta）により最善手を求める（#323）" },
  "処理": [
    "根の各合法手について、子局面の値を negamax で求める",
    "終局は負けオセロの規則で採点し、葉は evaluator で評価する",
    "両者とも合法手が無い時は終局、片方だけ無い時はパスとして同じ深さで続ける",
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
[[nodiscard]] SearchResult search_best_move(
    const Board& board,
    Player side,
    const SearchOptions& options,
    const LeafEvaluator& evaluator);

}  // namespace kadoka::othello::misere
