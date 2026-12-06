#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace kadoka::othello {

// 投入判定の方針の版。decide_exact_handoff の固定式を変えたら上げ、provenance に残す（#207）
inline constexpr int kExactHandoffPolicyVersion = 1;

/*
{
  "責務": { "ExactHandoffInput": "exact solver へ投入するかの判定に使う局面の特徴と予算を保持する（#207）" },
  "フィールド": {
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "empties": "空きマスの数",
    "legal_branching": "手番側の合法手の数（分岐数）",
    "odd_parity_regions": "空き領域のうち空きマス数が奇数の領域の数",
    "remaining_nodes": "この run に残っている exact の nodes 予算",
    "tt_ready": "置換表が既に温まっているか",
    "empty_threshold": "exact の対象とする空きマス数の上限（盤面サイズごと）"
  }
}
*/
struct ExactHandoffInput {
    std::size_t board_size{8};
    std::size_t empties{};
    std::size_t legal_branching{};
    std::size_t odd_parity_regions{};
    std::uint64_t remaining_nodes{};
    bool tt_ready{false};
    std::size_t empty_threshold{12};
};

/*
{
  "責務": { "ExactHandoffDecision": "投入の可否と、その理由を保持する（#207）" },
  "フィールド": {
    "invest": "exact solver を投入するか",
    "reason": "理由コード。accepted・empties_above_threshold・branching_too_high・budget_too_small・invalid_board_size のいずれか",
    "estimated_nodes": "見込みの nodes（理由が empties_above_threshold 等で評価しなかった時は 0）"
  }
}
*/
struct ExactHandoffDecision {
    bool invest{false};
    std::string reason;
    std::uint64_t estimated_nodes{};
};

/*
{
  "責務": { "decide_exact_handoff": "空きマス・分岐・予算・置換表の状態から exact solver へ投入するかを決める（#207）" },
  "処理": [
    "盤面サイズが 6・8・10 でなければ invalid_board_size で投入しない",
    "空きマスが empty_threshold より多ければ empties_above_threshold で投入しない",
    "分岐数が 8 より多ければ branching_too_high で投入しない（分岐が広い局面は見込みが立たないため）",
    "nodes の見込みを分岐数の (空きマス/2) 乗で作る。置換表が温まっていれば半分に見積もる。奇数の空き領域があれば見込みを2倍にする",
    "見込みが残りの nodes を超えれば budget_too_small で投入しない",
    "それ以外は accepted で投入する"
  ],
  "引数": { "input": "判定に使う特徴と予算" },
  "戻り値": { "ExactHandoffDecision": "投入の可否と理由" },
  "副作用": "なし",
  "補足": [
    "投入の方針は v1 の固定式。実測に基づく校正は残件",
    "exact の結果は heuristic より常に優先される（既存の relabel 側の規則）。この判定は投入するかだけを決める"
  ]
}
*/
[[nodiscard]] ExactHandoffDecision decide_exact_handoff(const ExactHandoffInput& input);

}  // namespace kadoka::othello
