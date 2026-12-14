#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/risk_calibration.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kDefensiveSelectionFormat = "kadoka.defensive_selection.v1";

/*
{
  "責務": { "DefensiveCandidate": "合法手の1候補と、その校正済み risk、任意の通常評価値を持つ（#281）" },
  "フィールド": {
    "move": "候補の手（盤上の位置）",
    "risk": "校正済みの risk と routing。未校正の値は渡せない型になっている",
    "normal_value": "通常の評価値。tie-break に使う時だけ参照する。無ければ未指定のまま"
  },
  "補足": [
    "候補は合法手だけを並べる。パスは候補に含めず、候補が空の時に select_defensive_move が Pass を返す"
  ]
}
*/
struct DefensiveCandidate {
    Position move{};
    CalibratedRiskScore risk{};
    CalibratedRoutingScore routing{};
    std::optional<double> normal_value;
};

/*
{
  "責務": { "DefensiveSelectionOptions": "候補選択の任意設定を持つ（#281）" },
  "フィールド": {
    "use_normal_value_tie_break": "真なら、risk の順序で同点の候補を通常評価値の高い手で選ぶ。全候補に normal_value が無い時は無効"
  },
  "補足": [
    "既定は無効。無効時は同点を盤上の添字の小さい方で決める"
  ]
}
*/
struct DefensiveSelectionOptions {
    bool use_normal_value_tie_break{false};
};

/*
{
  "責務": { "DefensiveCandidateDiagnostic": "1候補の判定結果と、候補集合から除外されたかを表す（#281）" },
  "フィールド": {
    "move": "候補の手",
    "reason": "判定の理由。hard_reject・soft_penalty・safe・neutral のいずれか",
    "removed": "候補集合から除外された時 true（hard reject され、かつ least_bad に入らなかった）",
    "trusted・hard_rejected・soft_penalized・safe": "閾値判定の結果（RiskMoveVerdict と同じ意味）"
  }
}
*/
struct DefensiveCandidateDiagnostic {
    Position move{};
    std::string reason;
    bool removed{false};
    bool trusted{false};
    bool hard_rejected{false};
    bool soft_penalized{false};
    bool safe{false};
};

/*
{
  "責務": { "DefensiveThresholdDiagnostics": "閾値判定の件数と使った閾値を、選択結果とともに説明できるよう保持する（#281）" },
  "フィールド": {
    "profile_id": "使った threshold profile の名前",
    "hard_reject_threshold・soft_penalty_threshold・minimum_confidence・safe_probability_threshold": "使った閾値",
    "minimum_safe_moves": "使った安全手の最低数",
    "candidate_count": "候補の件数",
    "trusted_count": "hard reject の判定を信頼できた候補の件数",
    "hard_rejected_count": "hard reject された候補の件数",
    "soft_penalized_count": "soft penalty の候補の件数",
    "safe_count": "安全手の件数",
    "remaining_count": "除外後に残った候補の件数（1件以上）",
    "all_risky": "全候補が hard reject された時 true",
    "least_bad_used": "least_bad fallback で選んだ時 true"
  },
  "補足": [
    "件数は候補ごとの判定から数える。閾値の値は診断用に複写する"
  ]
}
*/
struct DefensiveThresholdDiagnostics {
    std::string profile_id;
    double hard_reject_threshold{};
    double soft_penalty_threshold{};
    double minimum_confidence{};
    double safe_probability_threshold{};
    std::size_t minimum_safe_moves{};
    std::size_t candidate_count{};
    std::size_t trusted_count{};
    std::size_t hard_rejected_count{};
    std::size_t soft_penalized_count{};
    std::size_t safe_count{};
    std::size_t remaining_count{};
    bool all_risky{false};
    bool least_bad_used{false};
};

/*
{
  "責務": { "DefensiveSelectionResult": "候補選択の結果（AI の判断・除外後の候補集合・診断）を表す（#281）" },
  "フィールド": {
    "decision": "Move または Pass の判断結果。validate_ai_decision の不変条件を満たす",
    "chosen_index": "選んだ候補の添字。パスの時は未指定",
    "remaining_indices": "除外後の候補の添字（入力と同じ順）。least_bad の時は全候補。パスの時は空",
    "candidates": "候補ごとの判定（入力と同じ順）",
    "diagnostics": "閾値判定の件数と使った閾値",
    "tie_break_by_normal_value_used": "通常評価値の tie-break で選択が決まった時 true"
  }
}
*/
struct DefensiveSelectionResult {
    AIDecision decision;
    std::optional<std::size_t> chosen_index;
    std::vector<std::size_t> remaining_indices;
    std::vector<DefensiveCandidateDiagnostic> candidates;
    DefensiveThresholdDiagnostics diagnostics;
    bool tie_break_by_normal_value_used{false};
};

/*
{
  "責務": { "select_defensive_move": "合法手の候補群から、危険な手を除いて1手を選ぶ。全手が危険なら最小 risk の手を選ぶ（#281）" },
  "処理": [
    "候補が空なら、合法手が無いものとして Pass を返す",
    "盤上の位置の重複と、通常評価値の非有限を拒否する",
    "decide_risk_filter で hard reject・安全手・least_bad を判定する",
    "options が真なら、選んだ手と risk の順序で同点の候補を集め、通常評価値の高い手を選ぶ（全候補に通常評価値がある時だけ）",
    "除外後の候補集合を作る。hard reject されずに残る候補がある時はそれだけ、無い時（least_bad）は全候補を残す"
  ],
  "引数": {
    "candidates": "合法手の候補（空なら Pass）",
    "profile": "適用する threshold profile",
    "options": "候補選択の任意設定"
  },
  "戻り値": { "result": "選んだ判断・除外後の候補集合・診断" },
  "副作用": { "なし": "入力を変更しない。同じ入力から同じ結果を返す" },
  "エラー": {
    "std::invalid_argument": "盤上の位置が重複する、通常評価値が非有限、risk や profile が不正な時"
  },
  "補足": [
    "候補集合は空にならない（合法手があれば必ず1手を返す）。空になるのは合法手が無い時の Pass だけ",
    "同点は盤上の添字の小さい方を選ぶため決定的である"
  ]
}
*/
[[nodiscard]] DefensiveSelectionResult select_defensive_move(const std::vector<DefensiveCandidate>& candidates,
                                                             const RiskThresholdProfile& profile,
                                                             const DefensiveSelectionOptions& options = {});

/*
{
  "責務": { "defensive_selection_to_json": "候補選択の結果を診断用の JSON 文字列にする（#281）" },
  "処理": [
    "format・判断の種類・選んだ手・least_bad と tie-break の有無を書く",
    "閾値の診断と、候補ごとの判定と除外の有無を書く"
  ],
  "引数": { "result": "候補選択の結果" },
  "戻り値": { "string": "kadoka.defensive_selection.v1 の JSON 文字列" },
  "補足": [
    "位置は row と col の整数で書く。確率や閾値は有限の数値として書く"
  ]
}
*/
[[nodiscard]] std::string defensive_selection_to_json(const DefensiveSelectionResult& result);

}  // namespace kadoka::othello
