#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::othello::simple_learning {

// path-history 系 variant の採否 gate の判定規則の版。判定規則を変えたら版を上げる（#103）
inline constexpr const char* kPathVariantGateVersion = "kadoka.simple_learning.path_variant_gate.v1";

/*
{
  "責務": { "PathVariantGateProfile": "path-history 系 variant の採否 gate の閾値を保持する（#103）" },
  "フィールド": {
    "min_target_gain_lower": "対象スライスの改善量の下限がこの値を超えること（position-only との差。既定は 0 より大きいこと）",
    "max_variance_increase": "転置局面の value のばらつきの増加量の上限（position-only との差）",
    "max_unseen_regression": "unseen-history スライスの退行量の上限（正の値。0 なら退行を許さない）",
    "max_global_regression": "global holdout の退行量の上限（正の値）",
    "max_league_regression": "position-only Champion との League の退行量の上限（正の値）",
    "min_ablation_drop": "経路を shuffle した時の性能低下量がこの値を超えること（経路の寄与の確認）"
  },
  "補足": ["閾値は初期値であり、最終値は実測で校正する。既定は退行を許さず、改善と寄与の確認を必須にする"]
}
*/
struct PathVariantGateProfile {
    double min_target_gain_lower{0.0};
    double max_variance_increase{0.0};
    double max_unseen_regression{0.0};
    double max_global_regression{0.0};
    double max_league_regression{0.0};
    double min_ablation_drop{0.0};
};

/*
{
  "責務": { "PathVariantEvidence": "path-history 系 variant 1 つについて、position-only control との比較の実測値を保持する（#103）" },
  "フィールド": {
    "variant_name": "比べる variant の識別子（例: path-conditioned）",
    "same_compute": "control と同じ計算量・容量で学習したか。false なら比較として無効",
    "target_gain": "対象スライス（opening-route・opponent-style）での position-only との差。正なら改善",
    "target_gain_lower": "target_gain の統計的な下限（信頼区間の下側）",
    "variance_delta": "転置局面の value のばらつき（mean_variance）の position-only との差。正なら悪化",
    "unseen_gain": "unseen-history スライスでの position-only との差。負なら退行",
    "global_delta": "global holdout での position-only との差。負なら退行",
    "league_evaluated": "position-only Champion との League を実施したか",
    "league_delta": "League での position-only との差。負なら退行",
    "ablation_evaluated": "経路の shuffle・remove の対照を実施したか",
    "shuffle_drop": "経路を shuffle した時の性能低下量。正なら経路の寄与がある"
  },
  "補足": ["未実施の比較（league_evaluated・ablation_evaluated が false）は合格にしない（fail closed）"]
}
*/
struct PathVariantEvidence {
    std::string variant_name;
    bool same_compute{false};
    double target_gain{0.0};
    double target_gain_lower{0.0};
    double variance_delta{0.0};
    double unseen_gain{0.0};
    double global_delta{0.0};
    bool league_evaluated{false};
    double league_delta{0.0};
    bool ablation_evaluated{false};
    double shuffle_drop{0.0};
};

/*
{
  "責務": { "PathVariantCheck": "採否 gate の 1 つの判定条件の結果を保持する（#103）" },
  "フィールド": {
    "name": "判定条件の名前（固定の英字の識別子）",
    "pass": "この条件を満たしたか",
    "reason": "合否の理由（人が読む短い文）"
  }
}
*/
struct PathVariantCheck {
    std::string name;
    bool pass{false};
    std::string reason;
};

/*
{
  "責務": { "PathVariantDecision": "採否の結論を表す。Adopt は正式採用、KeepPositionOnly は position-only の維持" },
  "補足": ["KeepPositionOnly は失敗ではなく、path variant を採用しない結論。結果と不採用理由を保存する"]
}
*/
enum class PathVariantDecision {
    AdoptPathVariant,
    KeepPositionOnly,
};

/*
{
  "責務": { "PathVariantGateReport": "採否 gate の結果（結論・全条件の一覧・不採用理由）を保持する（#103）" },
  "フィールド": {
    "version": "判定規則の版（kPathVariantGateVersion）",
    "variant_name": "判定した variant の識別子",
    "decision": "採否の結論",
    "checks": "全条件の一覧（順序は固定）",
    "rejection_reasons": "不合格の条件の理由（採用時は空）"
  }
}
*/
struct PathVariantGateReport {
    std::string version;
    std::string variant_name;
    PathVariantDecision decision{PathVariantDecision::KeepPositionOnly};
    std::vector<PathVariantCheck> checks;
    std::vector<std::string> rejection_reasons;
};

/*
{
  "責務": { "evaluate_path_variant_gate": "path-history 系 variant を position-only control と比べ、採否を決める（#103）" },
  "処理": [
    "同じ計算量・容量でない時は比較が無効なので、全条件を不合格として KeepPositionOnly を返す",
    "対象スライスの改善・転置一致・unseen-history・global・League・経路 shuffle の 6 条件を順に調べる",
    "未実施の League・対照は不合格にする（fail closed）",
    "全条件が合格した時だけ AdoptPathVariant を返す"
  ],
  "引数": {
    "evidence": "比較の実測値",
    "profile": "判定の閾値"
  },
  "戻り値": { "PathVariantGateReport": "結論と全条件の一覧" },
  "副作用": "なし",
  "補足": ["採用しない結論は失敗ではない。position-only を正式採用してよい（#103 の方針）"]
}
*/
[[nodiscard]] PathVariantGateReport evaluate_path_variant_gate(
    const PathVariantEvidence& evidence,
    const PathVariantGateProfile& profile = {});

/*
{
  "責務": { "path_variant_gate_report_json": "採否 gate の報告を固定の順の JSON 文字列にする（#103）" },
  "処理": ["version・variant・decision・checks（name・pass・reason）・rejection_reasons の順に書く"],
  "引数": { "report": "採否 gate の報告" },
  "戻り値": { "string": "報告の JSON 文字列。同じ入力なら同じ文字列になる" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string path_variant_gate_report_json(const PathVariantGateReport& report);

}  // namespace kadoka::othello::simple_learning
