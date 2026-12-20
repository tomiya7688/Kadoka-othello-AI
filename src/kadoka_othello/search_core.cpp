#include "kadoka_othello/search_core.hpp"

#include <algorithm>
#include <chrono>
#include <limits>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::search_core {

namespace {

// 根の全窓（strong_search と同じ範囲）
constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;

/*
{
  "責務": { "status_from_counter": "打ち切られた counter から停止理由を決める" },
  "引数": { "counter": "打ち切り後のノード計数" },
  "戻り値": { "CompletionStatus": "キャンセル > 期限 > ノード上限 の順（search_budget の優先順位と同じ）" }
}
*/
CompletionStatus status_from_counter(const strong_search::SearchCounter& counter) {
    if (counter.cancel_hit) return CompletionStatus::Cancelled;
    if (counter.deadline_hit) return CompletionStatus::Deadline;
    return CompletionStatus::NodeLimit;
}

/*
{
  "責務": { "make_counter": "SearchContext から、探索の再帰が使う計数を作る" },
  "引数": {
    "context": "上限・期限・時計",
    "deadline_storage": "計数が指す期限の置き場所（呼び出し側の寿命）"
  },
  "戻り値": { "SearchCounter": "ノード上限・期限・時計を設定した計数" },
  "補足": ["max_time_ms は開始時刻に足して期限にする。deadline.deadline があれば早い方"]
}
*/
strong_search::SearchCounter make_counter(const SearchContext& context, SearchDeadline& deadline_storage) {
    deadline_storage = context.deadline;
    if (context.budget.max_time_ms) {
        const auto start = context.start
            ? *context.start
            : (context.now_fn ? context.now_fn() : SearchDeadline::Clock::now());
        const auto limit = start + std::chrono::milliseconds(static_cast<std::chrono::milliseconds::rep>(
            std::min<std::uint64_t>(*context.budget.max_time_ms, 1ULL << 40)));
        if (!deadline_storage.deadline || limit < *deadline_storage.deadline) {
            deadline_storage.deadline = limit;
        }
    }
    strong_search::SearchCounter counter;
    counter.max_nodes = context.budget.max_nodes.value_or(strong_search::kUnlimitedNodes);
    counter.deadline = &deadline_storage;
    counter.now_fn = context.now_fn;
    return counter;
}

}  // namespace

/*
{
  "責務": { "search_root_fixed_depth": "根の局面を固定深さで読み、完了済みか未完了かを区別した結果を返す（詳細は search_core.hpp）" },
  "引数": { "board": "根の盤面", "side_to_move": "手番", "depth": "読みの深さ", "context": "上限・期限・時計", "table": "置換表。null なら使わない" },
  "戻り値": { "SearchResult": "完了済みなら exact、打ち切りなら status が理由を示す" },
  "副作用": { "table": "完了した節だけを格納する" }
}
*/
SearchResult search_root_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    const SearchContext& context,
    TranspositionTable* table) {
    SearchResult result;
    result.depth = depth;

    SearchDeadline deadline_storage;
    strong_search::SearchCounter counter = make_counter(context, deadline_storage);

    // 最初から上限に達している時は、何も読まずに未完了を返す（期限は時計を直接見る）
    if (counter.max_nodes == 0) {
        result.status = CompletionStatus::NodeLimit;
        return result;
    }
    if (deadline_storage.cancelled) {
        result.status = CompletionStatus::Cancelled;
        return result;
    }
    if (deadline_storage.deadline) {
        const auto now = context.now_fn ? context.now_fn() : SearchDeadline::Clock::now();
        if (deadline_storage.is_expired(now)) {
            result.status = CompletionStatus::Deadline;
            return result;
        }
    }

    const auto legal = rules::legal_moves(board, side_to_move);

    // 根が終局またはパスの時は、手を持たず値だけを返す
    if (legal.empty()) {
        const bool terminal = !rules::has_legal_move(board, opponent(side_to_move));
        result.terminal = terminal;
        result.passed = !terminal;
        const auto value = strong_search::negamax_fixed_depth(
            board, side_to_move, depth, kFullLow, kFullHigh, false, counter, nullptr, table);
        result.nodes = counter.nodes;
        if (!value) {
            result.status = status_from_counter(counter);
            return result;
        }
        result.value = *value;
        return result;
    }

    // 深さ0は根の静的評価だけを返す（手は選ばない）
    if (depth == 0) {
        const auto value = strong_search::negamax_fixed_depth(
            board, side_to_move, 0, kFullLow, kFullHigh, false, counter, nullptr, table);
        result.nodes = counter.nodes;
        if (!value) {
            result.status = status_from_counter(counter);
            return result;
        }
        result.value = *value;
        return result;
    }

    // 合法手が1つなら手は確定する（fast path）。値は読めた時だけ入れる
    if (legal.size() == 1) {
        result.forced = true;
        result.best_move = legal.front();
    }

    std::optional<Position> best_move;
    int best_value = 0;
    for (const Position move : legal) {
        Board child = board;
        if (!rules::apply_move(child, move, side_to_move)) {
            throw std::logic_error("search_core received an illegal generated move");
        }
        std::vector<Position> child_line;
        const auto child_value = strong_search::negamax_fixed_depth(
            child, opponent(side_to_move), depth - 1, -kFullHigh, -kFullLow, false, counter, &child_line, table);
        if (!child_value) {
            // 打ち切られた手の値は捨てる。完了した手のうち最良を参考値として返す
            result.status = status_from_counter(counter);
            result.nodes = counter.nodes;
            if (best_move) result.provisional_move = best_move;
            return result;
        }
        const int value = -*child_value;
        RootMoveResult entry;
        entry.move = move;
        entry.value = value;
        entry.pv.push_back(move);
        entry.pv.insert(entry.pv.end(), child_line.begin(), child_line.end());
        result.root_moves.push_back(std::move(entry));
        // 同点は先に出た手を残す（決定的）
        if (!best_move || value > best_value) {
            best_move = move;
            best_value = value;
        }
    }
    result.nodes = counter.nodes;
    result.value = best_value;
    result.best_move = best_move;
    return result;
}

}  // namespace kadoka::othello::search_core
