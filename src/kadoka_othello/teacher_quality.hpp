#pragma once

#include <cstdint>

namespace kadoka::othello {

/*
{
  "責務": { "TeacherQuality": "教師ラベルの品質階層を表す。小さい値ほど強い教師である" },
  "補足": [
    "T0 Exact: 完全読みが全候補を終えた結果",
    "T1 StrongDeterministic: 深い決定的探索（完了深さ・PV・安定性が必要。build_strong_teacher_label で割り当てる）",
    "T2 StrongEnsemble: 2つ以上の合法なエンジン評価の集約",
    "T3 SingleEngine: 合法なエンジン評価が1つだけ",
    "T4 OutcomeOnly: エンジン評価がなく、対局結果だけに頼る弱い教師"
  ]
}
*/
enum class TeacherQuality {
    T0Exact = 0,
    T1StrongDeterministic = 1,
    T2StrongEnsemble = 2,
    T3SingleEngine = 3,
    T4OutcomeOnly = 4,
};

}  // namespace kadoka::othello
