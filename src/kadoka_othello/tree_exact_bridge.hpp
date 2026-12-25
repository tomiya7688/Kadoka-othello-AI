#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/exact_handoff.hpp"
#include "kadoka_othello/exact_solver.hpp"
#include "kadoka_othello/pure_tree.hpp"
#include "kadoka_othello/training_sample.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::tree_exact {

// 木の終盤連携の版。投入の方針や出力の形を変えたら上げる（Issue #116）
inline constexpr int kTreeExactBridgeVersion = 1;

// 投入判定の理由コード（exact_handoff の理由に加えて、この連携だけが使うもの）
// 一辺が 8 を超える盤面は bitboard 版の exact solver が扱えないため、投入せずこの理由を返す
inline constexpr const char* kReasonBoardTooLargeForBitboard = "board_too_large_for_bitboard";

/*
{
  "責務": { "TreeExactPolicy": "木の終盤局面で exact を引くかを決める方針と予算を保持する（#116）" },
  "フィールド": {
    "empty_threshold": "exact の対象とする空きマス数の上限。これより多い局面は exact を引かない（既定は盤面共通の 12）",
    "min_visits": "exact を引く対象ノードの訪問数の下限。訪問が少ないノードは引かない（既定 1）",
    "max_nodes": "1 局面の exact に使うノード上限。0 なら exact を引かない",
    "budget_nodes": "この収集全体で使える exact のノードの合計上限。使い切ったら以後は引かない",
    "tt_ready": "exact solver の置換表が温まっているか。判定の見積もりにだけ使う"
  },
  "補足": ["方針の値は exact_handoff の判定へそのまま渡す。exact の値そのものは変えない"]
}
*/
struct TreeExactPolicy {
    std::size_t empty_threshold{12};
    std::uint64_t min_visits{1};
    std::uint64_t max_nodes{2000000};
    std::uint64_t budget_nodes{20000000};
    bool tt_ready{false};
};

/*
{
  "責務": { "TreeExactLookup": "1 局面について exact を引いた結果。投入の判定・値・使ったノード数を保持する（#116）" },
  "フィールド": {
    "decision": "exact_handoff の投入判定（投入しない時も理由を残す）",
    "exact": "根の値が厳密に求まったか。投入しない時・打ち切りの時は偽",
    "wdl": "手番側視点の勝敗引分け。exact が偽なら空",
    "disc_difference": "手番側視点の最終石差。exact が偽なら空",
    "best_moves": "最善の手集合（盤のマス順）。pass・終局・exact が偽の時は空",
    "root_pass": "手番側だけ合法手が無い局面か（相手が指す pass の根）",
    "terminal": "両者とも合法手が無い終局か",
    "nodes": "この局面の exact に使ったノード数"
  }
}
*/
struct TreeExactLookup {
    ExactHandoffDecision decision;
    bool exact{false};
    std::optional<standard_exact::ExactWdl> wdl;
    std::optional<int> disc_difference;
    std::vector<Position> best_moves;
    bool root_pass{false};
    bool terminal{false};
    std::uint64_t nodes{0};
};

/*
{
  "責務": { "TreeExactCollectReport": "木の終盤収集の集計。対象・投入・厳密・スキップの件数と使ったノード数を保持する（#116）" },
  "フィールド": {
    "nodes_seen": "走査したノード数（根を含む）",
    "candidates": "訪問数の下限と一致し、盤面を復元して判定の対象にしたノード数",
    "invested": "exact solver を実際に呼んだ局面数",
    "exact_hits": "厳密な値が求まり、学習の例を作った局面数",
    "skipped_by_threshold": "空きマスが empty_threshold を超えて投入しなかった局面数",
    "skipped_by_decision": "exact_handoff の判定（分岐・予算・盤サイズ等）で投入しなかった局面数",
    "skipped_by_budget": "収集全体の budget_nodes を使い切ったため投入しなかった局面数",
    "nodes_used": "使ったノード数の合計"
  }
}
*/
struct TreeExactCollectReport {
    std::size_t nodes_seen{0};
    std::size_t candidates{0};
    std::size_t invested{0};
    std::size_t exact_hits{0};
    std::size_t skipped_by_threshold{0};
    std::size_t skipped_by_decision{0};
    std::size_t skipped_by_budget{0};
    std::uint64_t nodes_used{0};
};

/*
{
  "責務": { "TreeExactCollectResult": "木の終盤収集の出力。作った学習の例（TrainingSample）と集計を保持する（#116）" },
  "フィールド": {
    "samples": "厳密な値が求まった局面の学習の例。走査順（ノードの添字の昇順）に並ぶ",
    "report": "集計"
  }
}
*/
struct TreeExactCollectResult {
    std::vector<TrainingSample> samples;
    TreeExactCollectReport report;
};

/*
{
  "責務": { "lookup_tree_exact": "1 局面について exact_handoff の判定を行い、投入するなら exact solver で厳密な値を引く（#116）" },
  "処理": [
    "盤の一辺が 8 を超えれば、bitboard 版が扱えないので投入せず kReasonBoardTooLargeForBitboard を返す",
    "空きマス数・手番側の合法手数・奇数の空き領域数・残りのノード予算から ExactHandoffInput を作り、decide_exact_handoff で判定する",
    "投入しないなら、理由を decision に残して返す（exact は引かない）",
    "投入するなら solver へ、最善手集合と合法手ごとの石差を要求して solve する",
    "solver の結果（exact・WDL・石差・最善手・使ったノード数）を写して返す"
  ],
  "引数": {
    "board": "局面の盤面（一辺は 6・8・10 のいずれか）",
    "side": "手番側",
    "policy": "exact を引く方針（empty_threshold・max_nodes・tt_ready を使う）",
    "remaining_nodes": "この局面に使ってよいノード数の上限（収集全体の残り予算）",
    "solver": "exact solver（ExactSolver の実装）"
  },
  "戻り値": { "TreeExactLookup": "判定と exact の結果" },
  "副作用": "なし（solver は const 参照で呼ぶ）",
  "エラー": { "なし": "盤サイズや予算が不正でも例外にせず、判定の理由として返す" },
  "補足": [
    "一辺が 8 を超える盤面（10）は投入せず kReasonBoardTooLargeForBitboard を返す（例外にしない。収集を続けられるように）",
    "exact が偽（ノード上限で打ち切り）の時は、部分結果を exact として扱わない",
    "remaining_nodes が 0 の時は判定で budget_too_small となり、exact は引かない"
  ]
}
*/
[[nodiscard]] TreeExactLookup lookup_tree_exact(
    const Board& board,
    Player side,
    const TreeExactPolicy& policy,
    std::uint64_t remaining_nodes,
    const standard_exact::ExactSolver& solver);

/*
{
  "責務": { "training_sample_from_exact_lookup": "厳密な結果から、探索内部の学習の例（exact 出所・T0）を作る（#116）" },
  "処理": [
    "lookup が厳密でなければ空を返す（部分結果を学習の例にしない）",
    "policy は最善手集合の一様分布。最善手が無い（pass・終局）なら policy は空",
    "value は WDL から決める（勝ち 1、引き分け 0、負け -1）。手番側の視点",
    "final_disc_difference に手番側視点の石差を入れ、validate_training_sample で検査してから返す"
  ],
  "引数": {
    "lookup": "lookup_tree_exact の結果",
    "board": "局面の盤面（盤サイズの決定に使う）",
    "side": "手番側",
    "ply": "対局内の手数（0 始まり）",
    "label_id": "学習の例の ID（木の出所を表す。収集内で一意であること）",
    "game_id": "元の対局の ID（木の由来を表す文字列）"
  },
  "戻り値": { "optional<TrainingSample>": "厳密な結果があれば学習の例、無ければ空" },
  "エラー": { "std::invalid_argument": "作った例が検査で落ちる時" },
  "補足": ["出所は TargetSource::Exact、品質は T0Exact。search 系の値とは混ぜない"]
}
*/
[[nodiscard]] std::optional<TrainingSample> training_sample_from_exact_lookup(
    const TreeExactLookup& lookup,
    const Board& board,
    Player side,
    std::size_t ply,
    std::string label_id,
    std::string game_id);

/*
{
  "責務": { "collect_tree_exact_samples": "Pure Tree の終盤のノードを走査し、空きマスが少ないノードで exact を引いて学習の例を作る（#116）" },
  "処理": [
    "根の盤面を、木の根の手番から始め、ノードの添字の昇順に走査する（決定的な順序）",
    "各ノードは根からの着手列（辺）を rules::apply_move で再生して盤面を復元する",
    "訪問数が min_visits 未満、または空きマスが empty_threshold を超えるノードは対象外にする",
    "対象は lookup_tree_exact で引き、残り予算（budget_nodes）を実際に使ったノード数で減らす",
    "厳密な結果がある局面だけ training_sample_from_exact_lookup で学習の例にする"
  ],
  "引数": {
    "tree": "Pure Tree（木の根の盤面と手番は root_board と root_side に一致すること）",
    "root_board": "木の根の盤面（盤サイズは tree.board_size() と一致すること）",
    "root_side": "木の根の手番",
    "policy": "exact を引く方針",
    "solver": "exact solver",
    "game_id": "学習の例に入れる由来の文字列"
  },
  "戻り値": { "TreeExactCollectResult": "学習の例と集計" },
  "副作用": "なし（tree と root_board は変更しない）",
  "エラー": { "std::invalid_argument": "根の盤面・手番・盤サイズが木と一致しない時（盤サイズ 10 の木は例外にせず、全ノードを投入しない扱いにする）" },
  "補足": [
    "ノードの手番は木に保存された値を使い、盤面の再生が木の統計と矛盾しないことを前提にする",
    "同じ入力・同じ木なら結果は一致する（exact も決定的）"
  ]
}
*/
[[nodiscard]] TreeExactCollectResult collect_tree_exact_samples(
    const PureTree& tree,
    const Board& root_board,
    Player root_side,
    const TreeExactPolicy& policy,
    const standard_exact::ExactSolver& solver,
    std::string_view game_id);

/*
{
  "責務": { "tree_exact_samples_to_jsonl": "学習の例の列を JSON Lines（1 行 1 例）の文字列にする（#116）" },
  "処理": ["各例を training_sample_to_json で 1 行にし、改行で連ねる。例が無ければ空文字列"],
  "引数": { "samples": "書き出す学習の例の列" },
  "戻り値": { "string": "JSON Lines の文字列（末尾も改行で終わる）" },
  "エラー": { "invalid_argument": "例が検査で落ちる時" }
}
*/
[[nodiscard]] std::string tree_exact_samples_to_jsonl(const std::vector<TrainingSample>& samples);

}  // namespace kadoka::othello::tree_exact
