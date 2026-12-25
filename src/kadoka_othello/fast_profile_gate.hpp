#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello::fast_gate {

// fast profile の速度と強さの複合 gate の判定規則の版（#100）。判定規則を変えたら版を上げる
inline constexpr const char* kFastProfileGateVersion = "fast_profile_gate.v1";

// 強さの下限を見るのに必要な最小対局数（dan_strength_gate と揃える）
inline constexpr std::size_t kFastProfileMinGames = 200;

// 速度の上限比の既定値（hot_path_latency の kDefaultP95MaxRatio と同じ 1.5）
inline constexpr double kFastProfileDefaultMaxP95Ratio = 1.5;

/*
{
  "責務": { "FastProfileBoardInput": "盤サイズ 1 つ分の速度の計測値と、強さの下限の対戦成績を保持する（#100）" },
  "フィールド": {
    "board_size": "盤の一辺（gate が要求する盤サイズのどれか）",
    "baseline_p95_us": "基準の warm p95（マイクロ秒）。#99 の latency profile から読んだ値",
    "current_p95_us": "現在の warm p95（マイクロ秒）",
    "strength_floor": "strength floor（Random・Obake など、明確に上回るべき相手）に対する成績",
    "evaluate_reference": "Evaluate に対する成績。記録のみで、合否には使わない"
  },
  "補足": ["速度の計測値は合成の値でよい。実測値の確定は本 Issue の範囲外"]
}
*/
struct FastProfileBoardInput {
    std::size_t board_size{0};
    double baseline_p95_us{0.0};
    double current_p95_us{0.0};
    dan_gate::MatchStat strength_floor;
    dan_gate::MatchStat evaluate_reference;
};

/*
{
  "責務": { "FastProfileGateProfile": "fast profile の複合 gate の判定規則（盤サイズ・速度の上限比・強さの閾値）を保持する（#100）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "board_sizes": "gate が必ず判定する盤サイズの一覧（既定は 6・8・10）",
    "max_p95_ratio": "速度の上限比（現在の p95 ÷ 基準の p95 がこれを超えると速度で不合格）",
    "min_games": "強さの下限を見るのに必要な最小対局数。足りなければ insufficient_evidence",
    "z": "Wilson 下限の z 値（既定 1.96）",
    "score_threshold": "得点率の Wilson 下限がこの値を超えたら強さの下限を満たす（既定 0.5）"
  },
  "補足": ["既定値は初期値。実測後に見直すが、見直しは profile の版を上げて行う"]
}
*/
struct FastProfileGateProfile {
    std::string version{kFastProfileGateVersion};
    std::vector<std::size_t> board_sizes{6, 8, 10};
    double max_p95_ratio{kFastProfileDefaultMaxP95Ratio};
    std::size_t min_games{kFastProfileMinGames};
    double z{1.96};
    double score_threshold{0.5};
};

/*
{
  "責務": { "FastProfileBoardCheck": "盤サイズ 1 つ分の判定結果を保持する（#100）" },
  "フィールド": {
    "board_size": "盤の一辺",
    "speed_passed": "速度の上限比以下なら true",
    "speed_ratio": "現在の p95 ÷ 基準の p95",
    "strength_checked": "速度が合格した時だけ真。強さの下限を見たかどうか",
    "strength_passed": "強さの下限を満たせば true。速度で不合格の時は必ず false",
    "reason": "不合格の理由（speed_over_budget・insufficient_evidence・not_superior など）。合格なら空",
    "score_rate": "strength_floor の得点率",
    "lower_bound": "strength_floor の Wilson 下限",
    "evaluate_score_rate": "Evaluate に対する得点率（記録のみ）"
  }
}
*/
struct FastProfileBoardCheck {
    std::size_t board_size{0};
    bool speed_passed{false};
    double speed_ratio{0.0};
    bool strength_checked{false};
    bool strength_passed{false};
    std::string reason;
    double score_rate{0.0};
    double lower_bound{0.0};
    double evaluate_score_rate{0.0};
};

/*
{
  "責務": { "FastProfileGateReport": "fast profile の複合 gate の判定結果を保持する（#100）" },
  "フィールド": {
    "passed": "gate が要求する全盤サイズで速度と強さの両方を満たせば true",
    "profile_version": "使った判定規則の版",
    "checks": "盤サイズごとの判定結果（profile の board_sizes の順）",
    "failed": "不合格になった盤サイズと理由の一覧。合格なら空"
  },
  "補足": ["速度を落として勝率だけ改善した候補は、強さが良くても speed_over_budget で不合格になる"]
}
*/
struct FastProfileGateReport {
    bool passed{false};
    std::string profile_version;
    std::vector<FastProfileBoardCheck> checks;
    std::vector<std::string> failed;
};

/*
{
  "責務": { "evaluate_fast_profile_gate": "fast profile の候補が、盤サイズごとに速度の上限と強さの下限を両方満たすかを判定する（#100）" },
  "処理": [
    "profile の board_sizes の各盤サイズについて、入力が 1 つだけあるかを確かめる（無い・重複は不合格）",
    "current_p95 ÷ baseline_p95 を求め、max_p95_ratio 以下なら速度を合格にする",
    "速度が不合格なら強さは見ず、speed_over_budget で不合格にする（速度を落として勝率を上げた候補を通さないため）",
    "速度が合格の時だけ strength_floor の成績を dan_strength_gate の evaluate_superiority で判定する",
    "Evaluate に対する成績は得点率だけ記録し、合否には使わない",
    "全盤サイズが両方合格の時だけ passed を真にする"
  ],
  "引数": {
    "inputs": "盤サイズごとの入力",
    "profile": "判定規則"
  },
  "戻り値": { "FastProfileGateReport": "判定結果（不合格の理由を含む）" },
  "エラー": "baseline_p95 が 0 以下・有限でない、current_p95 が有限でない、max_p95_ratio が 1 以下または有限でない、対戦成績の内訳と対局数が一致しない、盤サイズが profile の範囲外・重複している時は std::invalid_argument を投げる。対局数不足などは不合格として報告する（例外は投げない）",
  "副作用": "なし"
}
*/
[[nodiscard]] FastProfileGateReport evaluate_fast_profile_gate(
    const std::vector<FastProfileBoardInput>& inputs,
    const FastProfileGateProfile& profile = {});

}  // namespace kadoka::othello::fast_gate
