#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/parity_evaluator.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::late {

// 強制列の追跡で許す step 数（手と pass の合計）の上限。設定値はこの範囲に収める
inline constexpr std::size_t kMaxForcedPliesLimit = 64;

/*
{
  "責務": { "LateWdl": "終局（exact terminal）の勝敗を表す。非終局は None" },
  "補足": ["None は終局でない局面。heuristic の値を勝敗として扱わない（#384）"]
}
*/
enum class LateWdl : std::uint8_t {
    None,
    Win,
    Draw,
    Loss,
};

/*
{
  "責務": { "ForcedLineStatus": "強制列の追跡が止まった理由を表す" },
  "フィールド": {
    "Disabled": "強制列の追跡が無効（enabled = false）で、局面は終局ではない",
    "Terminal": "強制列の末端で実際に終局に達した",
    "BranchStopped": "手番側の合法手が 2 以上になったため止めた（分岐は探索しない）",
    "CapReached": "max_forced_plies の上限に達したため止めた",
    "NotForced": "最初の時点で強制の step が無く、止めた"
  }
}
*/
enum class ForcedLineStatus : std::uint8_t {
    Disabled,
    Terminal,
    BranchStopped,
    CapReached,
    NotForced,
};

/*
{
  "責務": { "LateWeights": "late 評価の各項目の基準 weight を保持する。disc と stable は alpha（late_weight）を掛けて使い、parity は alpha で減らさない" },
  "フィールド": {
    "disc_weight": "disc_diff_after に掛ける基準 weight（有限・0 以上）",
    "stable_weight": "proven_stable_delta に掛ける基準 weight（有限・0 以上）",
    "parity_weight": "parity_score に掛ける weight（有限・0 以上）。late でも一定に残す"
  }
}
*/
struct LateWeights {
    double disc_weight{1.0};
    double stable_weight{2.0};
    double parity_weight{1.0};
};

/*
{
  "責務": { "LateConfig": "late 評価器の識別子・強制列の有効条件・weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "forced_line_enabled": "強制列の追跡を行うか。false でも即時の終局判定は行う",
    "max_forced_plies": "強制列の追跡で進める step 数（手と pass の合計）の上限（0 ～ kMaxForcedPliesLimit）",
    "weights": "各項目の基準 weight"
  },
  "補足": ["fingerprint は canonical_late_config の文字列から作る"]
}
*/
struct LateConfig {
    std::string profile_id{"late_v1"};
    std::uint32_t profile_version{1};
    bool forced_line_enabled{true};
    std::size_t max_forced_plies{8};
    LateWeights weights{};
};

/*
{
  "責務": { "ProvenStableCounts": "確定石（proven stable）の数を、手番側と相手側に分けて保持する" },
  "フィールド": {
    "own": "手番側の確定石の数",
    "opponent": "相手側の確定石の数"
  },
  "補足": ["推測の安定石は含めない。確実に反転しない石だけを数える（false positive を作らない）"]
}
*/
struct ProvenStableCounts {
    std::size_t own{0};
    std::size_t opponent{0};
};

/*
{
  "責務": { "ForcedLineResult": "強制列の追跡の結果を保持する。終局に達した時だけ exact な結果を持つ" },
  "フィールド": {
    "status": "追跡が止まった理由",
    "plies": "追跡で進めた step 数（手と pass の合計。上限以下）",
    "terminal": "強制列の末端が実際の終局か",
    "wdl": "終局の勝敗（root の手番側から見た値。非終局は None）",
    "exact_final_disc_diff": "終局の石差（root の手番側から見た値。残りの空きは勝者の石として数える）。非終局は 0"
  }
}
*/
struct ForcedLineResult {
    ForcedLineStatus status{ForcedLineStatus::Disabled};
    std::size_t plies{0};
    bool terminal{false};
    LateWdl wdl{LateWdl::None};
    int exact_final_disc_diff{0};
};

/*
{
  "責務": { "CandidateLate": "候補手 1 手について、late の raw feature・寄与・強制列の結果・score を保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "late_alpha": "#327 の late_weight（0 ～ 1）",
    "disc_diff_after": "候補適用後の手番側の石数 - 相手の石数（手番側の視点）",
    "proven_stable_delta": "候補適用後の手番側の確定石数 - 相手の確定石数",
    "parity_score": "#329 の parity_score（手番側の視点）",
    "parity_component": "parity_weight * parity_score（late でも alpha で減らさない）",
    "forced_line": "強制列の追跡の結果",
    "exact_terminal": "候補適用後の（強制列を含む）末端が実際の終局か",
    "heuristic_score": "disc・stable・parity の寄与の和（±kHeuristicClamp に収めた値）。終局では使わない",
    "heuristic_clamped": "heuristic_score が上限で切られたか",
    "terminal_bonus": "終局の時だけ、勝敗の順位（Win=2, Draw=1, Loss=-1）× kTerminalStep と石差を足した値。非終局は 0",
    "late_score": "選択に使う値。exact 終局は terminal_bonus、非終局は heuristic_score（大きいほど手番側に良い）",
    "score": "ScoreValue。非終局は Heuristic・Estimated、終局は DiscDifference・Exact として表す"
  },
  "補足": ["全て手番側から見た値。exact と heuristic は semantic と certainty で必ず区別する"]
}
*/
struct CandidateLate {
    Position move{};
    double late_alpha{0.0};
    int disc_diff_after{0};
    int proven_stable_delta{0};
    double parity_score{0.0};
    double parity_component{0.0};
    ForcedLineResult forced_line{};
    bool exact_terminal{false};
    double heuristic_score{0.0};
    bool heuristic_clamped{false};
    double terminal_bonus{0.0};
    double late_score{0.0};
    ScoreValue score{};
};

/*
{
  "責務": { "validate_late_config": "late 評価の設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "max_forced_plies が kMaxForcedPliesLimit 以下であることを確認する",
    "全 weight が有限で 0 以上であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_late_config(const LateConfig& config);

/*
{
  "責務": { "late_evaluation_enabled": "late_weight から late 評価を行うかを決める（phase-gated compute）" },
  "処理": ["late_alpha が 0 より大きい時だけ true にする"],
  "引数": {
    "late_alpha": "phase（#327）の late_weight（0 ～ 1）",
    "config": "評価の設定"
  },
  "戻り値": { "bool": "計算するなら true。10 空きより前（alpha が 0）では false" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "late_alpha が有限でない、または 0 ～ 1 の外の時" },
  "補足": ["呼び出し側はこの関数が false の時、late 評価を呼ばずに中盤の評価へ任せる"]
}
*/
[[nodiscard]] bool late_evaluation_enabled(double late_alpha, const LateConfig& config);

/*
{
  "責務": { "count_proven_stable": "盤面の確定石（確実に反転しない石）を手番側と相手側に分けて数える" },
  "処理": [
    "角は常に確定石とする（4 方向すべてで片側が盤外のため）",
    "各石について 4 本の線（横・縦・斜め 2 本）の各々で、片側が盤外か、同色の確定石が隣にあるかを見る",
    "全ての線で条件を満たした石を確定石に加え、増えなくなるまで繰り返す（最小不動点）",
    "確定石の色を手番の色と比べて、own と opponent に数える"
  ],
  "引数": {
    "board": "数える盤面",
    "side": "手番のプレイヤー（own の色）"
  },
  "戻り値": { "ProvenStableCounts": "手番側と相手側の確定石の数" },
  "副作用": "なし",
  "補足": [
    "この判定は false positive を作らない。隣の確定石は反転しないので、同じ線上の石も反転しない（帰納）",
    "推測（頭打ちの近似など）は使わない。#394 の stable primitive が入るまでの最小実装"
  ]
}
*/
[[nodiscard]] ProvenStableCounts count_proven_stable(const Board& board, Player side);

/*
{
  "責務": { "resolve_forced_line": "手番側に選択肢が無い強制列だけを追跡し、終局に達したかを決める（Minimax ではない）" },
  "処理": [
    "強制列の上限 cap を、enabled なら max_forced_plies、無効なら 0 とする（0 でも即時の終局判定は行う）",
    "現在の手番側に合法手が無く、相手にも無ければ終局として止める",
    "現在の手番側に合法手が無く、相手にあれば pass を 1 step として数え、手番を移す",
    "合法手が 2 以上なら分岐として止める（分岐は探索しない）",
    "合法手が 1 つなら、その手を適用して 1 step として数える",
    "step が cap に達したら止める"
  ],
  "引数": {
    "board": "強制列の起点の盤面（候補適用後）",
    "to_move": "起点で手番のプレイヤー",
    "root": "root の手番側（終局の勝敗と石差の視点）",
    "config": "評価の設定"
  },
  "戻り値": { "ForcedLineResult": "止まった理由・step 数・終局の exact 結果" },
  "副作用": "なし（board は変更しない）",
  "エラー": { "std::invalid_argument": "設定が不正な時" },
  "補足": ["終局の石差は、残りの空きを勝者の石として数える（終局の標準的な数え方）。引き分けは 0"]
}
*/
[[nodiscard]] ForcedLineResult resolve_forced_line(
    const Board& board,
    Player to_move,
    Player root,
    const LateConfig& config);

/*
{
  "責務": { "evaluate_late_candidate": "指定した合法手 1 手を、late の石差・確定石・parity・強制列から評価する" },
  "処理": [
    "設定と late_alpha を検査し、手が合法かを rules::is_legal_move で確かめる",
    "board の copy に手を適用し、候補適用後の石差と確定石差を数える",
    "parity は #329 の evaluate_parity_candidate の parity_score を使う（alpha で減らさない）",
    "候補適用後の局面から resolve_forced_line で強制列を追跡する",
    "終局なら exact な勝敗と石差を使い、heuristic を加えない",
    "非終局なら heuristic_score = alpha * (disc_weight * disc_diff_after + stable_weight * stable_delta) + parity_component を ±kHeuristicClamp に収める"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー（視点）",
    "move": "評価する候補手",
    "late_alpha": "phase の late_weight（0 ～ 1）",
    "config": "late 評価の設定",
    "parity_config": "parity 評価の設定（#329）"
  },
  "戻り値": { "CandidateLate": "raw feature・寄与・強制列・score" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面・設定・late_alpha が不正な時、または move が合法手でない時",
    "std::domain_error": "late_score が有限でない時"
  },
  "補足": ["探索はしない。強制列は選択肢の無い手だけを追う"]
}
*/
[[nodiscard]] CandidateLate evaluate_late_candidate(
    const Board& board,
    Player side,
    Position move,
    double late_alpha,
    const LateConfig& config,
    const parity::ParityConfig& parity_config);

/*
{
  "責務": { "evaluate_late": "手番側の全合法手を late 評価し、候補ごとの結果を返す" },
  "処理": ["rules::legal_moves の順序のまま、候補ごとに evaluate_late_candidate を呼ぶ"],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "late_alpha": "phase の late_weight（0 ～ 1）",
    "config": "late 評価の設定",
    "parity_config": "parity 評価の設定"
  },
  "戻り値": { "vector<CandidateLate>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定・late_alpha が不正な時" }
}
*/
[[nodiscard]] std::vector<CandidateLate> evaluate_late(
    const Board& board,
    Player side,
    double late_alpha,
    const LateConfig& config,
    const parity::ParityConfig& parity_config);

/*
{
  "責務": { "select_best_late_candidate": "評価結果のうち late_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、late_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_late の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_best_late_candidate(
    const std::vector<CandidateLate>& candidates);

/*
{
  "責務": { "late_diagnostics": "候補 1 手の late 評価の診断を、inspect 用のキーと文字列の組にする（late.* の名前）" },
  "処理": [
    "late_alpha・disc_diff_after・proven_stable_delta・parity_component・heuristic を late.* の名前で並べる",
    "強制列の plies・terminal・status、終局の wdl と exact_final_disc_diff を並べる",
    "最後に late_score を付ける",
    "数値は小数点以下 6 桁の固定書式にする"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> late_diagnostics(const CandidateLate& evaluation);

/*
{
  "責務": { "canonical_late_config": "設定を固定の書式の文字列にする（fingerprint の元）" },
  "形式": "kadoka.late.v1|profile_id=...|profile_version=...|forced_line_enabled=...|max_forced_plies=...|disc_weight=...|stable_weight=...|parity_weight=...",
  "引数": { "config": "変換する設定" },
  "戻り値": { "string": "固定の書式の文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string canonical_late_config(const LateConfig& config);

/*
{
  "責務": { "late_config_fingerprint": "設定の fingerprint を返す（強制列の有効条件・上限・weight・識別子をすべて含む）" },
  "処理": ["canonical_late_config の文字列を fingerprint_bytes へ渡す"],
  "引数": { "config": "対象の設定" },
  "戻り値": { "string": "fingerprint 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string late_config_fingerprint(const LateConfig& config);

}  // namespace kadoka::othello::late
