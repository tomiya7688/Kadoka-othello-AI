#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello::defensive_gate {

// 防御型AI の regression gate の判定規則の版。判定規則を変えたら版を上げる（#283）
inline constexpr const char* kDefensiveRegressionGateVersion = "defensive_regression_gate.v1";

// 防御型 gate の報告形式の識別子（JSON の format 欄）
inline constexpr const char* kDefensiveRegressionReportFormat = "kadoka.defensive_regression_gate.v1";

/*
{
  "責務": { "DefensiveMetrics": "1 つの比較対象（baseline）に対する、exact・teacher holdout 上の防御指標を保持する（#283）" },
  "フィールド": {
    "samples": "評価に使った局面数。0 の時は判定に使えない",
    "mean_regret": "最善手との値の差の平均（小さいほど良い）",
    "major_blunder_rate": "大悪手（regret が大きい手）を選んだ割合",
    "catastrophic_rate": "壊滅的な手（破局）を選んだ割合",
    "false_safe_rate": "危険なのに安全と判定して選んだ割合（見逃し）",
    "false_risk_rate": "安全なのに危険と判定して捨てた割合（過剰防御の指標）",
    "best_set_recall": "最善手の集合のうち候補に残った割合",
    "exact_accuracy": "exact endgame（終局まで読める局面）で正しい結果・石差を選んだ割合（0〜1）。未計測なら空。空の時は coverage で insufficient_evidence にする"
  },
  "補足": ["割合は 0〜1 の有限値。範囲外は検査で拒否する"]
}
*/
struct DefensiveMetrics {
    std::size_t samples{0};
    double mean_regret{0.0};
    double major_blunder_rate{0.0};
    double catastrophic_rate{0.0};
    double false_safe_rate{0.0};
    double false_risk_rate{0.0};
    double best_set_recall{0.0};
    std::optional<double> exact_accuracy;
};

/*
{
  "責務": { "BoardEvidence": "1 つの盤面サイズ（6・8・10）の判定材料を保持する（#283）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "candidate": "判定対象の防御指標",
    "baselines": "比較対象の名前から防御指標への対応（normal_evaluate など）",
    "paired_games": "比較対象の名前から、候補対 比較対象の対戦成績（候補の視点）への対応",
    "over_defense_candidate": "over-defense slice の名前から候補の過剰防御率への対応（0〜1）",
    "over_defense_reference": "同じ slice で normal Evaluate が過剰防御した割合",
    "p95_think_us": "候補の p95 思考時間（マイクロ秒）。未計測なら空"
  },
  "補足": ["同じ盤面サイズで paired_games と baselines の対象名は一致させる"]
}
*/
struct BoardEvidence {
    std::size_t board_size{8};
    DefensiveMetrics candidate;
    std::map<std::string, DefensiveMetrics> baselines;
    std::map<std::string, dan_gate::MatchStat> paired_games;
    std::map<std::string, double> over_defense_candidate;
    std::map<std::string, double> over_defense_reference;
    std::optional<double> p95_think_us;
};

/*
{
  "責務": { "DefensiveGateProfile": "防御型 gate の判定規則と閾値を保持する。profile ごとに固定する（#283）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "required_boards": "必須の盤面サイズ（6・8・10）",
    "required_baselines": "必須の比較対象（normal_evaluate・evaluate_learning・defensive_champion・classical_strong_search）",
    "required_slices": "必須の over-defense slice（winning_positions など）",
    "min_samples": "局面評価に必要な最小件数。未満は insufficient_evidence",
    "min_paired_games": "対戦に必要な最小対局数。未満は insufficient_evidence",
    "min_blunder_reduction": "大悪手率の最小の相対低減（0.10 は 10% 低減）。比較対象の率が 0 の時は増えないことを要求する",
    "max_false_safe_rate": "false-safe 率の上限（絶対値）",
    "strength_margin": "強さの非劣性の余裕。得点率が 0.5 - この値 以上であることを要求する",
    "max_over_defense_regression": "normal Evaluate に対する過剰防御率の増加の上限（絶対値）",
    "max_exact_accuracy_regression": "exact endgame accuracy の比較対象からの退行の上限（絶対値）。既定 0 は「下がらないこと」を要求する",
    "max_p95_think_us": "p95 思考時間の上限（マイクロ秒）。未設定なら latency は不合格（計測前は通さない）"
  },
  "補足": ["既定値は初期値。実測後に見直すときは version を上げる"]
}
*/
struct DefensiveGateProfile {
    std::string version{kDefensiveRegressionGateVersion};
    std::vector<std::size_t> required_boards{6, 8, 10};
    std::vector<std::string> required_baselines{"normal_evaluate", "evaluate_learning",
                                                "defensive_champion", "classical_strong_search"};
    std::vector<std::string> required_slices{"winning_positions", "safe_x_c_moves",
                                             "forced_tactical_concessions", "parity_endgame",
                                             "low_mobility_sacrifice"};
    std::size_t min_samples{200};
    std::size_t min_paired_games{200};
    double min_blunder_reduction{0.10};
    double max_false_safe_rate{0.05};
    double strength_margin{0.02};
    double z{1.96};
    double max_over_defense_regression{0.02};
    double max_exact_accuracy_regression{0.0};
    std::optional<double> max_p95_think_us;
};

/*
{
  "責務": { "DefensiveGateCheck": "1 つの判定条件の結果を保持する（#283）" },
  "フィールド": {
    "name": "判定条件の名前（blunder_reduction など。報告と設計書で一致させる）",
    "board_size": "判定した盤面サイズ。盤面に依らない条件は 0",
    "baseline": "比較対象の名前。無ければ空",
    "passed": "条件を満たせば true",
    "reason": "不合格の機械可読な理由コード（空なら合格）",
    "detail": "人が読むための補足（数値の内訳）"
  },
  "補足": ["reason は insufficient_evidence・blunder_not_reduced・catastrophe_increased・false_safe_exceeded・strength_below_floor・over_defense_regressed・exact_accuracy_regressed・latency_over_budget・latency_unmeasured のいずれか"]
}
*/
struct DefensiveGateCheck {
    std::string name;
    std::size_t board_size{0};
    std::string baseline;
    bool passed{false};
    std::string reason;
    std::string detail;
};

/*
{
  "責務": { "DefensiveGateReport": "防御型 gate の判定結果を保持する。failed が 1 件でもあれば昇格させない（#283）" },
  "フィールド": {
    "promotable": "全条件を満たせば true。false なら昇格不可（hard fail）",
    "profile_version": "使った判定規則の版",
    "checks": "判定条件ごとの結果",
    "failed": "不合格の条件の機械可読な理由コードの一覧（重複は除く。合格なら空）"
  },
  "補足": ["#5 の promotion decision artifact は、この報告を json に変換して添付する"]
}
*/
struct DefensiveGateReport {
    bool promotable{false};
    std::string profile_version;
    std::vector<DefensiveGateCheck> checks;
    std::vector<std::string> failed;
};

/*
{
  "責務": { "evaluate_defensive_regression_gate": "盤面サイズごとの証拠を profile と比べ、昇格可否と理由を返す（#283）" },
  "処理": [
    "必須の盤面サイズ・比較対象・slice の証拠が揃っているかを確認し、足りなければ insufficient_evidence にする",
    "各盤面・各比較対象で、大悪手率の相対低減（比較対象が 0 なら増えないこと）を確認する",
    "各盤面・各比較対象で、壊滅的な手の率が増えていないことを確認する",
    "各盤面・各比較対象で、exact endgame accuracy が比較対象から上限以上に下がっていないことを確認する（未計測は insufficient_evidence）",
    "候補の false-safe 率が上限以下であることを確認する（盤面・比較対象に依らない）",
    "各比較対象との対戦で、候補の得点率が 0.5 - strength_margin 以上であることを確認する",
    "over-defense slice ごとに、normal Evaluate からの過剰防御率の増加が上限以下であることを確認する",
    "p95 思考時間が上限以下であることを確認する（未計測・上限未設定は不合格）",
    "全条件を満たす時だけ promotable にする"
  ],
  "引数": {
    "profile": "判定規則",
    "evidence": "盤面サイズごとの判定材料"
  },
  "戻り値": { "DefensiveGateReport": "判定結果。failed は機械可読な理由の一覧" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "割合が有限でない・0〜1 の範囲外・対戦成績の内訳が一致しない時" },
  "補足": ["false-safe は絶対値で判定し、比較対象に依らない。強さは点推定で非劣性を判定し、Wilson 下限は報告に残す"]
}
*/
[[nodiscard]] DefensiveGateReport evaluate_defensive_regression_gate(
    const DefensiveGateProfile& profile,
    const std::vector<BoardEvidence>& evidence);

/*
{
  "責務": { "defensive_gate_report_to_json": "判定結果を kadoka.defensive_regression_gate.v1 の JSON 文字列にする" },
  "引数": { "report": "判定結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string defensive_gate_report_to_json(const DefensiveGateReport& report);

}  // namespace kadoka::othello::defensive_gate
