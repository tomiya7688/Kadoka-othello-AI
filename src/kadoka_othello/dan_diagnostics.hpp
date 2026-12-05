#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/candidate_randomizer.hpp"
#include "kadoka_othello/late_evaluator.hpp"
#include "kadoka_othello/midgame_evaluator.hpp"
#include "kadoka_othello/parity_evaluator.hpp"
#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/seed_context.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::dan {

// 有段者型 AI の trace 全体の形式名。inspect 専用の出力であり、think() の結果には含めない（#332）
inline constexpr const char* kDanTraceSchemaId = "kadoka.dan_trace.v1";

// trace の形式の版。診断の key の意味が変わる時だけ上げる
inline constexpr std::uint32_t kDanTraceSchemaVersion = 1;

// 候補の合成 score の尺度 ID。評価器ごとの尺度が未統一のため暫定の値（#384 の尺度 contract で置き換える）
inline constexpr const char* kDanCompositionScaleId = "dan.blend.provisional.v1";

// 診断の section 版。各評価器の診断を束ねる時の版の印として出す（#332）
inline constexpr const char* kDanSectionPhase = "dan.phase.v1";
inline constexpr const char* kDanSectionMidgame = "dan.midgame.v1";
inline constexpr const char* kDanSectionParity = "dan.parity.v1";
inline constexpr const char* kDanSectionLate = "dan.late.v1";
inline constexpr const char* kDanSectionSelection = "dan.selection.v1";

/*
{
  "責務": { "DanTraceConfig": "trace の構築に使う各評価器と選択 profile の設定を 1 つにまとめる（#332）" },
  "フィールド": {
    "midgame": "中盤評価器の設定（#328）",
    "parity": "偶数理論の評価器の設定（#329）。late の評価にも使う",
    "late": "終盤評価器の設定（#330）",
    "selection": "候補選択の profile（#331）。既定は dan_like_standard"
  },
  "補足": ["設定の既定値は各評価器の既定値に従う。強さの調整は #333 / #441 で行う"]
}
*/
struct DanTraceConfig {
    midgame::MidgameConfig midgame{};
    parity::ParityConfig parity{};
    late::LateConfig late{};
    randomizer::RandomizerProfile selection{randomizer::make_default_profile("dan_like_standard")};
};

/*
{
  "責務": { "DanCandidateTrace": "候補 1 手について、各評価器の結果・合成 score・選択の結果を保持する（#332）" },
  "フィールド": {
    "move": "候補手の位置",
    "total_score": "phase blend で重み付けした合成 score（暫定の尺度）",
    "blend": "根局面の phase から決まった評価 weight（PhaseDecision の blend をそのまま写す）",
    "raw_features": "中盤の raw feature。midgame.raw.* の名前から接頭辞を除いた名前と値の組",
    "weighted_contributions": "中盤の寄与に midgame weight を掛けた値。名前は midgame.contribution.* から接頭辞を除いたもの",
    "component_diagnostics": "各評価器の診断を評価器の key のまま持つ（midgame・parity・late の順）。候補単位の接頭辞は dan_trace_diagnostics で付ける",
    "eligible": "randomizer の閾値と件数制限を通り、選択の対象になったか",
    "probability": "randomizer が出した選択確率。対象外は 0",
    "selected": "この候補が選ばれたか",
    "reject_reason": "対象外の理由（absolute_gap・relative_gap・candidate_limit）。対象なら空"
  },
  "補足": [
    "評価器が呼ばれなかった成分（weight が 0 の parity・late）は component_diagnostics に入らない",
    "total_score の尺度は暫定であり、評価器ごとの score を weight で足した値である"
  ]
}
*/
struct DanCandidateTrace {
    Position move{};
    double total_score{0.0};
    phase::PhaseBlend blend{};
    std::vector<std::pair<std::string, double>> raw_features;
    std::vector<std::pair<std::string, double>> weighted_contributions;
    std::vector<AIDiagnostic> component_diagnostics;
    bool eligible{false};
    double probability{0.0};
    bool selected{false};
    std::string reject_reason;
};

/*
{
  "責務": { "DanTrace": "1 局面の inspect 結果（phase・候補ごとの trace・選択結果）を保持する（#332）" },
  "フィールド": {
    "schema_id": "trace の形式名（kDanTraceSchemaId）",
    "schema_version": "trace の形式の版",
    "phase": "根局面の phase 判定",
    "candidates": "合法手ごとの trace。合法手の順序（rules::legal_moves の順）を保つ",
    "selected": "選ばれた手。合法手が無い時は空",
    "selected_index": "candidates の中で選ばれた候補の添字",
    "rng_draws": "randomizer が消費した乱数の回数",
    "selection_profile_id": "使った選択 profile の名前",
    "selection_profile_fingerprint": "使った選択 profile の fingerprint（replay の metadata に残す）"
  },
  "補足": ["trace は think() の経路から作らない。think の結果と trace は互いに影響しない"]
}
*/
struct DanTrace {
    std::string schema_id{kDanTraceSchemaId};
    std::uint32_t schema_version{kDanTraceSchemaVersion};
    phase::PhaseDecision phase{};
    std::vector<DanCandidateTrace> candidates;
    std::optional<Position> selected;
    std::size_t selected_index{0};
    std::size_t rng_draws{0};
    std::string selection_profile_id;
    std::string selection_profile_fingerprint;
};

/*
{
  "責務": { "inspect_dan": "局面の合法手ごとに中盤・偶数理論・終盤の評価を集め、候補単位の trace を組む（#332）" },
  "処理": [
    "盤面が 8x8 であることを確認する。合法手は rules::legal_moves で盤面と手番から派生する",
    "中盤の評価を全合法手について行い、raw feature と寄与を取り出す（重みが 0 でも raw feature は残す）",
    "decision の blend の parity_weight が有効なら偶数理論を、late_weight が有効なら終盤を評価する。無効な成分は呼ばない",
    "候補ごとに blend の重みで評価値を足し、暫定の尺度の ScoreValue にする",
    "randomizer::select_candidate で選択し、entries の確率・対象判定を候補へ写す",
    "対象外の理由を gap と件数制限から決める"
  ],
  "引数": {
    "board": "評価する局面の盤面",
    "side": "手番のプレイヤー",
    "decision": "根局面の phase 判定（detect_phase の結果）",
    "config": "評価器と選択 profile の設定",
    "seed": "候補選択の乱数の文脈。Softmax・RankWeights で候補が 2 つ以上の時は必須"
  },
  "戻り値": { "DanTrace": "phase・候補ごとの trace・選択結果" },
  "副作用": "なし（盤面は変更しない。乱数は関数の中で新しい stream を作るため呼び出し側に影響しない）",
  "エラー": {
    "std::invalid_argument": "盤面が 8x8 でない、設定が不正、seed が不足している時（randomizer と評価器の検査に従う）",
    "std::domain_error": "評価値が有限でない時"
  },
  "補足": ["合法手が無い時は candidates が空で、selected は空になる"]
}
*/
[[nodiscard]] DanTrace inspect_dan(const Board& board,
                                   Player side,
                                   const phase::PhaseDecision& decision,
                                   const DanTraceConfig& config,
                                   const std::optional<SeedContext>& seed);

/*
{
  "責務": { "dan_trace_diagnostics": "DanTrace を inspect 用の key と value の組に変換する（#332）" },
  "処理": [
    "trace の形式名と版、各 section の版（dan.section.*）を先頭に入れる",
    "phase.* は phase_diagnostics をそのまま使う",
    "候補ごとに dan.candidate.<手>.* の接頭辞を付け、選択の情報（total・probability・eligible・selected・reject_reason）を入れる",
    "各評価器の診断は、その評価器の診断関数の出力に接頭辞を付けて入れる"
  ],
  "引数": { "trace": "inspect_dan の結果" },
  "戻り値": { "vector<AIDiagnostic>": "key と value の組。key は一意" },
  "副作用": "なし",
  "補足": ["数値は小数点以下 6 桁の固定書式にする（phase_diagnostics と同じ書式）"]
}
*/
[[nodiscard]] std::vector<AIDiagnostic> dan_trace_diagnostics(const DanTrace& trace);

/*
{
  "責務": { "move_notation": "手の位置を盤面の記号（列 a-h・行 1-8、例: d6）にする（fixture と診断で使う）" },
  "引数": { "move": "手の位置（row・col とも 0 始まり、8x8 の範囲内）" },
  "戻り値": { "string": "例: a1 は row 0・col 0" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "8x8 の範囲外の時" }
}
*/
[[nodiscard]] std::string move_notation(Position move);

/*
{
  "責務": { "parse_move_notation": "盤面の記号（a1 から h8）を手の位置にする（move_notation の逆）" },
  "引数": { "text": "列 a-h と行 1-8 からなる 2 文字の記号" },
  "戻り値": { "Position": "row = 行 - 1、col = 列の a からの距離" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記号の形式が不正な時" }
}
*/
[[nodiscard]] Position parse_move_notation(const std::string& text);

}  // namespace kadoka::othello::dan
