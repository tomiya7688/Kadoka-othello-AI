#pragma once

// 上位候補の verification lane（Issue #160）。
// 浅い全窓の読みで根の手を並べ、上位 k 件（または全根手）を深い PVS・NWS で読み直して、
// 最善手が一致するか、値がどれだけ動いたかを報告する。
// 木の再帰は strong_search::negamax_pvs_fixed_depth、根の入口は search_core::search_root_fixed_depth を再利用し、重複させない。
// 浅い読みの結果は変えず、検証の結果は別の構造体として返す（元の score を壊さない）。
// 未完了の検証は最善手として扱わない（部分的な値は捨てる）。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/search_core.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::candidate_verification {

// top_k にこの値を渡すと、根の全合法手を検証する（all-root mode）
inline constexpr std::size_t kAllRootMoves = 0;

/*
{
  "責務": { "VerificationOptions": "verification lane の読みの深さと、検証する候補の範囲を保持する" },
  "フィールド": {
    "shallow_depth": "候補を並べるための浅い読みの深さ（根の手を含む手数）。1 以上",
    "verify_depth": "候補を読み直す深さ（根の手を含む手数）。1 以上。shallow_depth と同じにすると、全窓の深い読みと比べられる",
    "top_k": "検証する上位候補の数。kAllRootMoves（0）なら全根手。候補数より大きければ全部",
    "use_null_window": "真なら2つ目以降の候補を null-window（NWS）で読み、最善を超えた時だけ全窓で読み直す。偽なら全候補を全窓で読む（比較の基準）"
  },
  "補足": [
    "候補の順は浅い読みの値の大きい順。同点は浅い読みの生成順（search_core の根の並び）を保つ",
    "deep 読みの上限（ノード数・期限）は、浅い読みと検証で別々の計数に掛かる"
  ]
}
*/
struct VerificationOptions {
    std::uint32_t shallow_depth{2};
    std::uint32_t verify_depth{4};
    std::size_t top_k{3};
    bool use_null_window{true};
};

/*
{
  "責務": { "CandidateVerdict": "検証した1つの根の手の結果を保持する。厳密な値と境界を区別する" },
  "フィールド": {
    "move": "根の手",
    "shallow_value": "浅い読みで得た、その手の厳密な値（手番側視点）",
    "verified_value": "深い読みの値。exact が真なら厳密な値、偽なら上界（その手の真の値はこれ以下）",
    "exact": "verified_value が厳密な値か",
    "re_searched": "NWS で最善を超えたため、全窓で読み直したか"
  }
}
*/
struct CandidateVerdict {
    Position move{};
    int shallow_value{0};
    int verified_value{0};
    bool exact{false};
    bool re_searched{false};
};

/*
{
  "責務": { "VerificationResult": "verification lane の結果。最善手の一致・値の差・診断をまとめて報告する" },
  "フィールド": {
    "status": "停止理由。Complete の時だけ検証は完了している。それ以外は検証結果（最善手・候補）を空にする",
    "shallow_best": "浅い読みの最善手（合法手が無い時は空）",
    "shallow_value": "浅い読みの根の値（合法手が無い時は空）",
    "verified_best": "検証で最善になった手。完了し、かつ候補が1つ以上ある時だけ入る",
    "verified_value": "verified_best の厳密な値",
    "same_best": "検証の最善手が浅い読みの最善手と一致するか",
    "value_shift": "verified_best の深い値から浅い値を引いた差（同じ深さなら 0）",
    "candidates": "検証した候補（浅い読みの値の大きい順）",
    "nodes": "浅い読みと検証で使ったノード数の合計",
    "null_window_probes": "NWS で読んだ候補の数",
    "re_searches": "NWS で最善を超えて全窓で読み直した候補の数"
  },
  "補足": [
    "is_exact() は status が Complete の時だけ真。候補が無い（パス・終局）時も Complete で、verified_best は空",
    "同点の最善手は、候補の並び（浅い読みの値の大きい順、同点は生成順）で先の手を残す"
  ]
}
*/
struct VerificationResult {
    CompletionStatus status{CompletionStatus::Complete};
    std::optional<Position> shallow_best;
    std::optional<int> shallow_value;
    std::optional<Position> verified_best;
    std::optional<int> verified_value;
    bool same_best{false};
    std::optional<int> value_shift;
    std::vector<CandidateVerdict> candidates;
    std::uint64_t nodes{0};
    std::size_t null_window_probes{0};
    std::size_t re_searches{0};

    // 検証が完了しているかを返す（未完了の結果を最善手として使わないための判定）
    [[nodiscard]] bool is_exact() const noexcept { return status == CompletionStatus::Complete; }
};

/*
{
  "責務": { "verify_top_candidates": "浅い読みで並べた根の手のうち上位 k 件を、深い PVS・NWS で読み直し、最善手と値を報告する" },
  "処理": [
    "浅い読みを search_core::search_root_fixed_depth で行い、未完了なら結果を返す（検証はしない）",
    "合法手が無い（パス・終局）なら、候補無しの Complete を返す",
    "浅い読みの値の大きい順に並べ、上位 k 件（または全部）を選ぶ",
    "1つ目の候補は全窓で読んで厳密な値にする。以降は、今の最善値を超えるかを null-window で調べる",
    "null-window の上界が最善値以下なら、その候補は最善にならない（上界として記録）。超えたら全窓で読み直して厳密な値にする",
    "期限・ノード上限・キャンセルで止まったら、検証の結果（最善手・候補）を捨て、status に理由を書く"
  ],
  "引数": {
    "board": "根の盤面",
    "side_to_move": "手番",
    "options": "読みの深さと検証する候補の範囲",
    "context": "上限・期限・時計（浅い読みと検証で別々の計数に掛かる）",
    "table": "置換表。null なら使わない。使っても最善手と値は変わらない"
  },
  "戻り値": { "VerificationResult": "検証の結果。完了していれば最善手と候補の値を持つ" },
  "副作用": { "table": "完了した節だけを格納する（search_core と同じ）" },
  "エラー": "shallow_depth または verify_depth が 0 の時は std::invalid_argument を投げる",
  "補足": [
    "verify_depth と shallow_depth が同じなら、厳密な候補の値は浅い全窓の根の値と一致する（NWS の有無で値は変わらない）",
    "上界を返した候補は exact が偽。その候補の真の値は verified_value 以下である"
  ]
}
*/
[[nodiscard]] VerificationResult verify_top_candidates(
    const Board& board,
    Player side_to_move,
    const VerificationOptions& options,
    const search_core::SearchContext& context,
    TranspositionTable* table = nullptr);

}  // namespace kadoka::othello::candidate_verification
