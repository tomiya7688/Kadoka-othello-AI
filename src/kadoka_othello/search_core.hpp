#pragma once

// 決定的な固定深さ探索の「根の入口」。後続の PVS・置換表・手の並べ替え・完全読みが依存する基準実装（#181）。
// 木の再帰は strong_search::negamax_fixed_depth を再利用し、重複させない。
// この層は、期限・ノード上限・キャンセルでの安全な打ち切りと、完了済み／未完了の区別だけを足す。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::search_core {

/*
{
  "責務": { "SearchContext": "1回の探索が使う作業量の上限・期限・時計を束ねる" },
  "フィールド": {
    "budget": "ノード数・時間の上限。max_nodes が 0 なら1ノードも読まない",
    "deadline": "停止期限とキャンセル。時刻は monotonic clock で比べる",
    "now_fn": "現在時刻を返す関数。null なら steady_clock（テストで偽の時計を渡す）",
    "start": "max_time_ms の基準にする開始時刻。未指定なら探索の開始時点"
  },
  "補足": ["max_time_ms は、開始時刻に足して期限にする。deadline.deadline があれば早い方を使う"]
}
*/
struct SearchContext {
    SearchBudget budget;
    SearchDeadline deadline;
    SearchDeadline::Clock::time_point (*now_fn)(){nullptr};
    std::optional<SearchDeadline::Clock::time_point> start;
};

/*
{
  "責務": { "make_counter": "SearchContext から、探索の再帰が使う計数を作る。上限・期限・時計を計数へ写す（候補の検証と共有する）" },
  "処理": [
    "ノード上限を計数へ写し、max_time_ms があれば開始時刻に足した期限と deadline のうち早い方を使う",
    "deadline_storage に期限・キャンセルの状態を置き、計数はその場所を指す"
  ],
  "引数": {
    "context": "上限・期限・時計",
    "deadline_storage": "計数が指す期限の置き場所（呼び出し側の寿命）"
  },
  "戻り値": { "SearchCounter": "ノード上限・期限・時計を設定した計数" },
  "副作用": { "deadline_storage": "期限の状態を context から写して、max_time_ms を反映する" }
}
*/
[[nodiscard]] strong_search::SearchCounter make_counter(const SearchContext& context, SearchDeadline& deadline_storage);

/*
{
  "責務": { "RootMoveResult": "根の1手の、全窓で読んだ厳密な値（完了した手だけ入る）" },
  "フィールド": { "move": "根の手", "value": "手番側視点の値（その深さの厳密な値）", "pv": "その手から始まる主要変化" }
}
*/
struct RootMoveResult {
    Position move{};
    int value{0};
    std::vector<Position> pv;
};

/*
{
  "責務": { "SearchResult": "根の探索結果。完了済みか未完了かを status で区別する" },
  "フィールド": {
    "status": "停止理由。Complete の時だけ value・best_move・root_moves が全手そろった exact な結果",
    "depth": "読んだ深さ",
    "value": "手番側視点の根の値。Complete でなければ空（未初期化の値を返さない）",
    "best_move": "最善手。Complete の時、または合法手が1つだけ（forced）の時だけ入る。パス・終局は空",
    "forced": "合法手が1つで、探索せずに手が決まる fast path か",
    "passed": "根で手番側に合法手が無くパスになる局面か（best_move は空）",
    "terminal": "根が終局か",
    "provisional_move": "未完了の時だけ、それまでに完了した手のうち最良の手。exact ではない参考値",
    "root_moves": "完了した根の手の厳密な値（未完了なら一部だけ）",
    "nodes": "使ったノード数"
  },
  "補足": ["未完了の部分木の値は value にも root_moves にも入れない", "is_exact() は status が Complete の時だけ真"]
}
*/
struct SearchResult {
    CompletionStatus status{CompletionStatus::Complete};
    std::size_t depth{0};
    std::optional<int> value;
    std::optional<Position> best_move;
    bool forced{false};
    bool passed{false};
    bool terminal{false};
    std::optional<Position> provisional_move;
    std::vector<RootMoveResult> root_moves;
    std::uint64_t nodes{0};
    // 探索が完了し、値と最善手が exact として使えるかを返す
    [[nodiscard]] bool is_exact() const noexcept { return status == CompletionStatus::Complete; }
};

/*
{
  "責務": { "search_root_fixed_depth": "根の局面を固定深さで読み、完了済みか未完了かを区別した結果を返す" },
  "処理": [
    "上限（ノード数0・時間0・キャンセル済み）が最初から到達していれば、何も読まずに未完了を返す",
    "根が終局なら石数差×kTerminalScale を返す（手は無い）。手番側に合法手が無ければ passed とし、相手番として読んだ値の符号を反転する",
    "合法手が1つなら forced とし、手は探索せず確定する（値は読めた時だけ入れる）",
    "それ以外は根の全合法手を生成順に全窓で読み、同点は先に出た手を最善とする（決定的）",
    "期限・ノード上限・キャンセルで打ち切られたら、その手の値は捨て、status に理由を書いて返す。打ち切った節は置換表にも格納しない"
  ],
  "引数": {
    "board": "根の盤面",
    "side_to_move": "手番",
    "depth": "根の手を含む読みの深さ（0 なら根の静的評価、1 は1手読み）",
    "context": "上限・期限・時計",
    "table": "置換表。null なら使わない。使っても値と最善手は変わらない"
  },
  "戻り値": { "SearchResult": "完了済みなら exact、そうでなければ status が理由を示す" },
  "副作用": { "table": "完了した節の結果を格納する（打ち切られた節は格納しない）" },
  "エラー": "なし。合法手が無い時もパス・終局として返す（不正な手や未初期化の値は返さない）",
  "補足": [
    "深さ0の根は合法手を読まず、値だけを返す（best_move は空）",
    "forced でも、読み切れなかった時は value を空にし、手だけを返す（手は合法なので安全）"
  ]
}
*/
[[nodiscard]] SearchResult search_root_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    const SearchContext& context,
    TranspositionTable* table = nullptr);

}  // namespace kadoka::othello::search_core
