#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::othello::dan_gate {

// 有段者型AI の strength gate の profile 版（#333）。判定規則を変えたら版を上げる
inline constexpr const char* kDanStrengthGateProfileVersion = "dan_strength_gate.v1";

// 強さの判定に必要な最小対局数（misere の kMinGatedGames と揃える）
inline constexpr std::size_t kDanMinGames = 200;

/*
{
  "責務": { "multiple_comparison_alpha": "複数の比較を同時に行う時の、1 回の比較に使う有意水準（Bonferroni・#393）" },
  "処理": [
    "全体の有意水準 alpha が 0 より大きく 1 未満であることを確かめる",
    "比較の回数が 1 以上であることを確かめる",
    "alpha を比較の回数で割った値を返す（全体で誤判定を alpha 以下に抑える）"
  ],
  "引数": {
    "alpha": "全体の有意水準",
    "comparisons": "同時に行う比較の回数"
  },
  "戻り値": { "double": "1 回の比較の有意水準" },
  "エラー": { "invalid_argument": "alpha が範囲の外、または比較の回数が 0 の時" }
}
*/
[[nodiscard]] double multiple_comparison_alpha(double alpha, std::size_t comparisons);

// 人間校正（#441）の状態。#441 が insufficient_evidence の間は、League gate を通っても有段者相当とは表示しない
inline constexpr const char* kHumanCalibrationInsufficient = "insufficient_evidence";

/*
{
  "責務": { "DanGateProfile": "有段者型AI の strength gate の判定規則（閾値・信頼度・予算）を保持する（#333）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "min_games": "明確に上回ると判定するのに必要な最小対局数。足りなければ insufficient_evidence",
    "min_games_per_slice": "phase slice ごとの最小対局数。slice は overall より少ないので別に持つ",
    "z": "信頼区間の z 値（既定 1.96 は両側 95%）",
    "score_threshold": "得点率の 95% Wilson 下限がこの値を超えたら上回ると判定する（既定 0.5）",
    "required_passing_slices": "overall が #80 を上回る時に、上回りを示す必要がある phase slice の最小数。1 slice だけで勝つ誤魔化しを防ぐ",
    "p95_think_budget_us": "p95 思考時間の上限（マイクロ秒）。未設定なら計測前として latency 判定は不合格"
  },
  "補足": ["既定値は初期値。実測後に見直すが、見直しは profile の版を上げて行う"]
}
*/
struct DanGateProfile {
    std::string version{kDanStrengthGateProfileVersion};
    std::size_t min_games{kDanMinGames};
    std::size_t min_games_per_slice{60};
    double z{1.96};
    double score_threshold{0.5};
    std::size_t required_passing_slices{2};
    std::optional<double> p95_think_budget_us;
};

/*
{
  "責務": { "MatchStat": "片方の方策から見た対戦成績を保持する（#333）" },
  "フィールド": {
    "games": "対局数",
    "wins": "勝ち数",
    "draws": "引き分け数",
    "losses": "負け数"
  },
  "補足": ["games は wins + draws + losses と一致しなければならない（不一致は例外）"]
}
*/
struct MatchStat {
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t draws{0};
    std::size_t losses{0};
};

/*
{
  "責務": { "PhaseSlices": "#80 との比較を phase ごとに分けた成績を保持する（#333）" },
  "フィールド": {
    "opening": "序盤（定石・定石外の序盤）の成績",
    "midgame": "中盤の成績",
    "endgame": "終盤（parity・石数）の成績"
  }
}
*/
struct PhaseSlices {
    MatchStat opening;
    MatchStat midgame;
    MatchStat endgame;
};

/*
{
  "責務": { "ComputeStat": "計算量と探索しないことの検証結果を保持する（#333）" },
  "フィールド": {
    "p95_think_us": "p95 の思考時間（マイクロ秒）。計測が無ければ空",
    "invalid_moves": "非合法手を返した回数",
    "search_free": "探索を使っていないことが設定と fingerprint で検証できたかどうか"
  }
}
*/
struct ComputeStat {
    std::optional<double> p95_think_us;
    std::size_t invalid_moves{0};
    bool search_free{false};
};

/*
{
  "責務": { "DanStrengthInput": "strength gate の入力（比較対象ごとの成績と計算量）を保持する（#333）" },
  "フィールド": {
    "random": "Random AI に対する成績",
    "obake_maru": "Obake Maru に対する成績",
    "obake_kadoka": "Obake Kadoka に対する成績",
    "openness_overall": "#80 解放度専門 AI に対する全体の成績",
    "openness_slices": "#80 に対する phase 別の成績",
    "compute": "計算量と探索しない検証の結果"
  },
  "補足": ["Evaluate との比較は入力に含めない。上回っても失格にしないため、gate の判定対象ではない"]
}
*/
struct DanStrengthInput {
    MatchStat random;
    MatchStat obake_maru;
    MatchStat obake_kadoka;
    MatchStat openness_overall;
    PhaseSlices openness_slices;
    ComputeStat compute;
};

/*
{
  "責務": { "GateCheck": "1 つの判定条件の結果を保持する（#333）" },
  "フィールド": {
    "name": "判定条件の名前（報告と設計書で一致させる）",
    "passed": "条件を満たせば true",
    "reason": "不合格の理由（insufficient_evidence・not_superior・latency_over_budget など）。合格なら空",
    "score_rate": "得点率。計算できない時は 0",
    "lower_bound": "得点率の Wilson 下限。計算できない時は 0"
  }
}
*/
struct GateCheck {
    std::string name;
    bool passed{false};
    std::string reason;
    double score_rate{0.0};
    double lower_bound{0.0};
};

/*
{
  "責務": { "DanStrengthReport": "strength gate の判定結果を保持する（#333）" },
  "フィールド": {
    "passed": "すべての必須条件を満たせば true",
    "profile_version": "使った判定規則の版",
    "checks": "判定条件ごとの結果",
    "failed": "不合格の条件の名前の一覧。合格なら空",
    "human_calibration_status": "人間校正（#441）の状態。AI League の合否とは別に必ず併記する"
  },
  "補足": ["human_calibration_status は #441 が完了するまで kHumanCalibrationInsufficient を返す"]
}
*/
struct DanStrengthReport {
    bool passed{false};
    std::string profile_version;
    std::vector<GateCheck> checks;
    std::vector<std::string> failed;
    std::string human_calibration_status;
};

/*
{
  "責務": { "score_rate_of": "対戦成績の得点率（勝ち + 引き分けの半分）/ 対局数 を返す（#333）" },
  "処理": ["対局数が 0 なら 0 を返す", "引き分けを半分の勝ちとして数える"],
  "引数": { "stat": "対戦成績" },
  "戻り値": { "double": "得点率（0 以上 1 以下）" },
  "エラー": "stat の内訳と対局数が一致しなければ std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
[[nodiscard]] double score_rate_of(const MatchStat& stat);

/*
{
  "責務": { "wilson_lower_bound": "得点率の Wilson 下限を返す（#333。misere の passes_strength_gate と同じ近似）" },
  "処理": [
    "得点率 p と対局数 n から、中心 p + z²/2n と幅 z·√(p(1-p)/n + z²/4n²) を求める",
    "(中心 - 幅) / (1 + z²/n) を下限として返す"
  ],
  "引数": {
    "stat": "対戦成績",
    "z": "信頼区間の z 値"
  },
  "戻り値": { "double": "下限。対局数が 0 なら 0" },
  "エラー": "stat の内訳と対局数が一致しなければ std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
[[nodiscard]] double wilson_lower_bound(const MatchStat& stat, double z);

/*
{
  "責務": { "evaluate_superiority": "ある比較対象を明確に上回るかを判定する（#333）" },
  "処理": [
    "対局数が min_games 未満なら insufficient_evidence で不合格にする（不足は合格にしない）",
    "得点率の Wilson 下限が score_threshold を超えれば合格にする",
    "それ以外は not_superior で不合格にする"
  ],
  "引数": {
    "name": "判定条件の名前",
    "stat": "対戦成績",
    "min_games": "必要な最小対局数",
    "profile": "判定規則"
  },
  "戻り値": { "GateCheck": "判定結果" },
  "エラー": "stat の内訳と対局数が一致しなければ std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
[[nodiscard]] GateCheck evaluate_superiority(
    const std::string& name,
    const MatchStat& stat,
    std::size_t min_games,
    const DanGateProfile& profile);

/*
{
  "責務": { "evaluate_dan_strength_gate": "有段者型AI が意図した強さ帯にあるかを、AI League の成績と計算量から判定する（#333）" },
  "処理": [
    "Random・Obake Maru・Obake Kadoka のそれぞれに明確に上回るかを判定する",
    "#80 に対して overall で上回るかを判定する",
    "#80 に対する phase slice のうち上回った数を数え、required_passing_slices 未満なら single_slice_dependency とする",
    "p95 思考時間が予算以下か、非合法手が無いか、探索を使っていないと検証できたかを判定する",
    "人間校正の状態を kHumanCalibrationInsufficient として併記する",
    "必須条件がすべて合格の時だけ passed を真にする"
  ],
  "引数": {
    "input": "比較対象ごとの成績と計算量",
    "profile": "判定規則"
  },
  "戻り値": { "DanStrengthReport": "判定結果（不合格の理由を含む）" },
  "エラー": "成績の内訳と対局数が一致しなければ std::invalid_argument を投げる。それ以外の不足は不合格として報告する（例外は投げない）",
  "副作用": "なし",
  "補足": ["上限（強すぎること）は判定しない。Evaluate を上回っても失格にしない（#333）"]
}
*/
[[nodiscard]] DanStrengthReport evaluate_dan_strength_gate(
    const DanStrengthInput& input,
    const DanGateProfile& profile = {});

}  // namespace kadoka::othello::dan_gate
