#include "kadoka_othello/candidate_verification.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"

namespace kadoka::othello::candidate_verification {

namespace {

// 根の全窓（strong_search・search_core と同じ範囲）
constexpr int kFullLow = std::numeric_limits<int>::min() / 2;
constexpr int kFullHigh = std::numeric_limits<int>::max() / 2;

/*
{
  "責務": { "status_from_counter": "打ち切られた計数から停止理由を決める（search_core と同じ優先順位）" },
  "引数": { "counter": "打ち切り後の計数" },
  "戻り値": { "CompletionStatus": "キャンセル > 期限 > ノード上限 の順" }
}
*/
CompletionStatus status_from_counter(const strong_search::SearchCounter& counter) {
    if (counter.cancel_hit) return CompletionStatus::Cancelled;
    if (counter.deadline_hit) return CompletionStatus::Deadline;
    return CompletionStatus::NodeLimit;
}

/*
{
  "責務": { "mark_incomplete": "検証を未完了にし、部分的な最善手・候補を捨てる" },
  "処理": [
    "status に停止理由を書く",
    "検証の最善手・値・候補・照合の結果を空にする（未完了の値を最善として扱わない）",
    "浅い読みの最善手と値は残す（浅い読みは完了している）"
  ],
  "引数": {
    "result": "書き換える結果",
    "status": "停止理由",
    "verify_nodes": "検証で使ったノード数"
  }
}
*/
void mark_incomplete(VerificationResult& result, CompletionStatus status, std::uint64_t verify_nodes) {
    result.status = status;
    result.verified_best.reset();
    result.verified_value.reset();
    result.same_best = false;
    result.value_shift.reset();
    result.candidates.clear();
    result.nodes += verify_nodes;
}

}  // namespace

/*
{
  "責務": { "verify_top_candidates": "浅い読みで並べた根の手の上位 k 件を、深い PVS・NWS で読み直す（詳細は candidate_verification.hpp）" },
  "引数": { "board": "根の盤面", "side_to_move": "手番", "options": "読みの深さと候補の範囲", "context": "上限・期限・時計", "table": "置換表。null なら使わない" },
  "戻り値": { "VerificationResult": "検証の結果" },
  "副作用": { "table": "完了した節だけを格納する" },
  "エラー": "shallow_depth・verify_depth が 0 なら std::invalid_argument"
}
*/
VerificationResult verify_top_candidates(
    const Board& board,
    Player side_to_move,
    const VerificationOptions& options,
    const search_core::SearchContext& context,
    TranspositionTable* table) {
    if (options.shallow_depth == 0 || options.verify_depth == 0) {
        throw std::invalid_argument("candidate_verification requires shallow_depth and verify_depth >= 1");
    }

    VerificationResult result;

    // 1. 浅い全窓の読みで根の手を並べる（未完了なら検証しない）
    const auto shallow = search_core::search_root_fixed_depth(
        board, side_to_move, options.shallow_depth, context, table);
    result.status = shallow.status;
    result.nodes = shallow.nodes;
    if (!shallow.is_exact()) {
        result.status = shallow.status;
        return result;
    }
    result.shallow_best = shallow.best_move;
    result.shallow_value = shallow.value;

    // 合法手が無い（パス・終局）時は、検証する手が無いので完了として返す
    if (shallow.root_moves.empty()) {
        result.status = CompletionStatus::Complete;
        return result;
    }

    // 2. 浅い値の大きい順に並べる。同点は生成順を保つ（stable_sort）
    std::vector<search_core::RootMoveResult> ordered = shallow.root_moves;
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.value > rhs.value;
    });
    const std::size_t count = (options.top_k == kAllRootMoves || options.top_k > ordered.size())
        ? ordered.size()
        : options.top_k;
    ordered.resize(count);

    // 3. 深い読みの計数。最初から上限・期限・キャンセルに当たっていれば何も読まない
    SearchDeadline deadline_storage;
    strong_search::SearchCounter counter = search_core::make_counter(context, deadline_storage);
    if (counter.max_nodes == 0) {
        mark_incomplete(result, CompletionStatus::NodeLimit, 0);
        return result;
    }
    if (deadline_storage.cancelled) {
        mark_incomplete(result, CompletionStatus::Cancelled, 0);
        return result;
    }
    if (deadline_storage.deadline) {
        const auto now = context.now_fn ? context.now_fn() : SearchDeadline::Clock::now();
        if (deadline_storage.is_expired(now)) {
            mark_incomplete(result, CompletionStatus::Deadline, 0);
            return result;
        }
    }

    // 4. 候補を順に検証する。最善値（best_value）を超えるかを NWS で調べ、超えた時だけ全窓で読み直す
    std::optional<Position> best_move;
    int best_value = 0;
    const Player child_side = opponent(side_to_move);
    const auto child_depth = static_cast<std::size_t>(options.verify_depth - 1);

    for (const auto& entry : ordered) {
        Board child = board;
        if (!rules::apply_move(child, entry.move, side_to_move)) {
            throw std::logic_error("candidate_verification received an illegal generated move");
        }

        CandidateVerdict verdict;
        verdict.move = entry.move;
        verdict.shallow_value = entry.value;

        // 最初の候補、または NWS を使わない時は全窓で厳密に読む
        if (!options.use_null_window || !best_move) {
            const auto child_value = strong_search::negamax_pvs_fixed_depth(
                child, child_side, child_depth, -kFullHigh, -kFullLow, false, counter, nullptr, table);
            if (!child_value) {
                mark_incomplete(result, status_from_counter(counter), counter.nodes);
                return result;
            }
            verdict.verified_value = -*child_value;
            verdict.exact = true;
        } else {
            // NWS: 最善値より大きいかだけを調べる（窓は [best, best+1] の根の空窓）
            ++result.null_window_probes;
            const int threshold = best_value + 1;
            const auto probe = strong_search::negamax_pvs_fixed_depth(
                child, child_side, child_depth, -threshold, -best_value, false, counter, nullptr, table);
            if (!probe) {
                mark_incomplete(result, status_from_counter(counter), counter.nodes);
                return result;
            }
            // 根の値の上界。整数なので best より大きければ最善以上、そうでなければ最善以下になる
            const int bound = -*probe;
            if (bound <= best_value) {
                // 最善を超えない候補。上界として記録する（厳密な値は求めない）
                verdict.verified_value = bound;
                verdict.exact = false;
            } else {
                // 最善を超えたので、全窓で読み直して厳密な値にする
                ++result.re_searches;
                verdict.re_searched = true;
                const auto child_value = strong_search::negamax_pvs_fixed_depth(
                    child, child_side, child_depth, -kFullHigh, -kFullLow, false, counter, nullptr, table);
                if (!child_value) {
                    mark_incomplete(result, status_from_counter(counter), counter.nodes);
                    return result;
                }
                verdict.verified_value = -*child_value;
                verdict.exact = true;
            }
        }

        // 厳密な値だけで最善を更新する。同点は先の手を残す（浅い並びの順）
        if (verdict.exact && (!best_move || verdict.verified_value > best_value)) {
            best_move = entry.move;
            best_value = verdict.verified_value;
        }
        result.candidates.push_back(verdict);
    }

    // 5. 完了。最善手・値・浅い読みとの一致を報告する
    result.status = CompletionStatus::Complete;
    result.nodes += counter.nodes;
    result.verified_best = best_move;
    result.verified_value = best_move ? std::optional<int>(best_value) : std::nullopt;
    result.same_best = best_move && result.shallow_best && *best_move == *result.shallow_best;
    if (best_move) {
        const auto found = std::find_if(ordered.begin(), ordered.end(), [&](const auto& entry) {
            return entry.move == *best_move;
        });
        if (found != ordered.end()) result.value_shift = best_value - found->value;
    }
    return result;
}

}  // namespace kadoka::othello::candidate_verification
