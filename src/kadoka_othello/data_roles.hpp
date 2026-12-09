#pragma once

#include <set>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "DataRole": "データの役割。学習・調整・ベンチマーク・最終検証（final holdout）を分ける（#383・leakage 防止）" },
  "補足": ["役割の厳しさは Training < Tuning < Benchmark < FinalHoldout の順。派生の成果物は、親の中で最も厳しい役割を引き継ぐ"]
}
*/
enum class DataRole {
    Training,
    Tuning,
    Benchmark,
    FinalHoldout,
};

/*
{
  "責務": { "RoleAssignment": "役割と、その役割に属する対局の識別子の集合（#383）" },
  "フィールド": {
    "role": "役割",
    "game_ids": "この役割の対局の識別子"
  }
}
*/
struct RoleAssignment {
    DataRole role{DataRole::Training};
    std::set<std::string> game_ids;
};

/*
{
  "責務": { "check_role_disjoint": "役割の違う対局が同じ識別子を共有していないことを確かめる（#383・training/tuning/benchmark/final-holdout の隔離）" },
  "処理": ["全ての役割の対局の識別子を見て、2 つ以上の役割に現れる識別子があれば、その識別子と役割を含めて拒否する"],
  "引数": { "assignments": "役割ごとの対局の集合" },
  "エラー": { "invalid_argument": "同じ対局が2つの役割にある時" }
}
*/
void check_role_disjoint(const std::vector<RoleAssignment>& assignments);

/*
{
  "責務": { "inherited_role": "派生の成果物が引き継ぐ役割（親の中で最も厳しいもの）を返す（#383・role inheritance）" },
  "処理": ["親が無いなら Training。親があれば、厳しさの順で最大の役割を返す"],
  "引数": { "parents": "親の役割の並び" },
  "戻り値": { "DataRole": "派生の役割" }
}
*/
[[nodiscard]] DataRole inherited_role(const std::vector<DataRole>& parents);

/*
{
  "責務": { "check_final_holdout_isolated": "最終検証の対局が、候補の学習・調整に使われていないことを確かめる（#383・promotion final holdout の隔離）" },
  "処理": ["候補が学習・調整に使った対局（training_and_tuning）と、最終検証の対局（final_holdout）が共有する識別子が無いことを確かめる"],
  "引数": {
    "training_and_tuning": "候補の学習と調整に使った対局の識別子",
    "final_holdout": "最終検証の対局の識別子"
  },
  "エラー": { "invalid_argument": "最終検証の対局が学習・調整に使われていた時" }
}
*/
void check_final_holdout_isolated(
    const std::set<std::string>& training_and_tuning,
    const std::set<std::string>& final_holdout);

/*
{
  "責務": { "leakage_audit_json": "役割ごとの件数と、役割の重なりの検査の結果を、監査の記録（1 行の JSON）にする（#383・leakage audit artifact）" },
  "処理": [
    "check_role_disjoint を行い、結果（passed と違反の内容）を書く。違反があっても例外にせず、結果として記録する",
    "役割ごとの対局の件数を、役割の名前と一緒に書く。時刻は呼び出し側が渡す（この関数は時計を読まない）"
  ],
  "引数": {
    "assignments": "役割ごとの対局の集合",
    "at": "監査の時刻（YYYY-MM-DDTHH:MM:SSZ）。形式は呼び出し側が確かめる"
  },
  "戻り値": { "string": "1 行の JSON オブジェクト" }
}
*/
[[nodiscard]] std::string leakage_audit_json(const std::vector<RoleAssignment>& assignments, const std::string& at);

}  // namespace kadoka::othello
