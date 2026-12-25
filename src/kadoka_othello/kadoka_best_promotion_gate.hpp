#pragma once

#include "kadoka_othello/dan_strength_gate.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace kadoka::othello::best_gate {

// Kadoka Best の総合最強 promotion gate の profile 版（#112）。判定規則を変えたら版を上げる
inline constexpr const char* kKadokaBestPromotionGateVersion = "kadoka_best_promotion_gate.v1";

/*
{
  "責務": { "SuiteRole": "対戦相手が Champion（上回る対象）か Hall of Fame（退行を見る対象）かを表す（#112）" },
  "補足": ["Champion は Wilson 下限で上回りを要求する。Hall of Fame は得点率の点推定で退行しないことを要求する"]
}
*/
enum class SuiteRole {
    Champion,
    HallOfFame,
};

/*
{
  "責務": { "SliceResult": "色や盤面サイズなど、overall とは別の切り口で分けた成績を保持する（#112）" },
  "フィールド": {
    "label": "切り口の名前（例: black・white・8x8・10x10）。報告に残す",
    "stat": "その切り口の対戦成績"
  }
}
*/
struct SliceResult {
    std::string label;
    dan_gate::MatchStat stat;
};

/*
{
  "責務": { "OpponentResult": "1 つの対戦相手（Champion または Hall of Fame）に対する成績と時間設定を保持する（#112）" },
  "フィールド": {
    "name": "対戦相手の名前。報告に残す",
    "role": "Champion か Hall of Fame か",
    "time_profile": "この相手との対局に使った時間 profile の名前",
    "overall": "全体の成績",
    "phases": "序盤・中盤・終盤に分けた成績",
    "slices": "色・盤面サイズなどに分けた成績",
    "glicko_advantage": "全体の Glicko で見た候補の優位（候補の rating - 相手の rating）。正なら優位"
  }
}
*/
struct OpponentResult {
    std::string name;
    SuiteRole role{SuiteRole::Champion};
    std::string time_profile;
    dan_gate::MatchStat overall;
    dan_gate::PhaseSlices phases;
    std::vector<SliceResult> slices;
    double glicko_advantage{0.0};
};

/*
{
  "責務": { "ComponentVerdict": "既存の個別 gate（昇格・強さ・退行・exact・blunder・latency など）の合否を1件保持する（#112）" },
  "フィールド": {
    "name": "個別 gate の名前（報告に残す）",
    "passed": "その gate が合格だったか",
    "reason": "不合格の理由。合格なら空"
  },
  "補足": ["個別 gate の計算はこの関数の外で行い、結果の合否だけを受け取る。総合判定は結果を束ねるだけにする"]
}
*/
struct ComponentVerdict {
    std::string name;
    bool passed{false};
    std::string reason;
};

/*
{
  "責務": { "KadokaBestPromotionInput": "総合最強 gate の入力（相手ごとの成績・時間設定・既存 gate の合否）を保持する（#112）" },
  "フィールド": {
    "expected_time_profile": "同じ時間 profile として比べる基準の名前。相手の time_profile と一致しなければ不合格",
    "opponents": "Champion suite と Hall of Fame の成績",
    "components": "既存 gate の合否の一覧"
  },
  "補足": ["実対局は行わない。合成の成績を入力として判定を検査する"]
}
*/
struct KadokaBestPromotionInput {
    std::string expected_time_profile;
    std::vector<OpponentResult> opponents;
    std::vector<ComponentVerdict> components;
};

/*
{
  "責務": { "BestGateProfile": "総合最強 gate の判定規則（閾値・信頼度・最小対局数）を保持する（#112）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "min_games": "上回りや退行を判定するのに必要な overall の最小対局数。足りなければ insufficient_evidence",
    "min_games_per_slice": "phase・slice ごとの最小対局数。足りなければ insufficient_evidence",
    "z": "信頼区間の z 値（既定 1.96 は両側 95%）",
    "champion_score_threshold": "Champion に対する得点率の Wilson 下限がこの値を超えたら上回りとみなす",
    "hall_of_fame_floor": "Hall of Fame に対する得点率の点推定がこの値以上なら退行なしとみなす",
    "major_regression_upper": "phase・slice の得点率の Wilson 上限がこの値未満なら重大な弱点・退行とみなす"
  }
}
*/
struct BestGateProfile {
    std::string version{kKadokaBestPromotionGateVersion};
    std::size_t min_games{200};
    std::size_t min_games_per_slice{60};
    double z{1.96};
    double champion_score_threshold{0.5};
    double hall_of_fame_floor{0.5};
    double major_regression_upper{0.4};
};

/*
{
  "責務": { "BestGateCheck": "総合 gate の 1 つの判定条件の結果を保持する（#112）" },
  "フィールド": {
    "name": "判定条件の名前（例: champion:Tuned Tree・phase:Evaluate Learning:endgame）",
    "passed": "条件を満たせば true",
    "reason": "不合格の理由（insufficient_evidence・not_superior・time_profile_mismatch など）。合格なら空"
  }
}
*/
struct BestGateCheck {
    std::string name;
    bool passed{false};
    std::string reason;
};

/*
{
  "責務": { "KadokaBestPromotionReport": "総合最強 gate の判定結果を保持する（#112）" },
  "フィールド": {
    "passed": "すべての必須条件を満たした時だけ true",
    "profile_version": "使った判定規則の版",
    "checks": "判定条件ごとの結果",
    "failed": "不合格の条件の名前の一覧。合格なら空"
  }
}
*/
struct KadokaBestPromotionReport {
    bool passed{false};
    std::string profile_version;
    std::vector<BestGateCheck> checks;
    std::vector<std::string> failed;
};

/*
{
  "責務": { "wilson_upper_bound": "得点率の Wilson 上限を返す（#112。dan_gate の下限と同じ近似の対になる式）" },
  "処理": [
    "得点率 p と対局数 n から、中心 p + z²/2n と幅 z·√(p(1-p)/n + z²/4n²) を求める",
    "(中心 + 幅) / (1 + z²/n) を上限として返す（0 以上 1 以下に収める）"
  ],
  "引数": {
    "stat": "対戦成績",
    "z": "信頼区間の z 値"
  },
  "戻り値": { "double": "上限。対局数が 0 なら 1（情報が無いので上限は最大）" },
  "エラー": "stat の内訳と対局数が一致しなければ std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
[[nodiscard]] double wilson_upper_bound(const dan_gate::MatchStat& stat, double z);

/*
{
  "責務": { "evaluate_kadoka_best_promotion_gate": "Champion suite と Hall of Fame の成績、既存 gate の合否から、Kadoka Best が主要 AI を総合的に上回るかを判定する（#112）" },
  "処理": [
    "Champion が1つ以上、Hall of Fame が1つ以上あること（無ければ不合格）を確かめる",
    "各相手の時間 profile が expected_time_profile と一致することを確かめる",
    "Champion には、対局数が min_games 以上で得点率の Wilson 下限が champion_score_threshold を超えることを要求する（上回り）",
    "Hall of Fame には、対局数が min_games 以上で得点率が hall_of_fame_floor 以上であることを要求する（退行なし）",
    "全相手に対し overall の Glicko 優位が正であることを要求する",
    "全相手の序盤・中盤・終盤と各 slice に、対局数が min_games_per_slice 以上あり、Wilson 上限が major_regression_upper 以上であることを要求する（重大な弱点なし）",
    "components が1件以上あり、すべて合格であることを要求する（exact・blunder・latency などを含む。空は不合格）",
    "必須条件がすべて合格の時だけ passed を真にする。途中で止めず全条件を検査する"
  ],
  "引数": {
    "input": "相手ごとの成績・時間設定・既存 gate の合否",
    "profile": "判定規則"
  },
  "戻り値": { "KadokaBestPromotionReport": "判定結果（不合格の理由を含む）" },
  "エラー": "成績の内訳と対局数が一致しなければ std::invalid_argument を投げる。それ以外の不足は不合格として報告する（例外は投げない）",
  "副作用": "なし",
  "補足": ["上限（強すぎること）は判定しない。相手に勝つことは失格にしない（dan_strength_gate と同じ方針）"]
}
*/
[[nodiscard]] KadokaBestPromotionReport evaluate_kadoka_best_promotion_gate(
    const KadokaBestPromotionInput& input,
    const BestGateProfile& profile = {});

}  // namespace kadoka::othello::best_gate
