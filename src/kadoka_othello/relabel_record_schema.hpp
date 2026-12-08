#pragma once

#include <string>
#include <vector>

#include "kadoka_othello/relabel.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "validate_relabel_record_schema": "再ラベルの記録が schema の不変条件を満たすかを検査し、違反を理由の一覧で返す（#206）" },
  "処理": [
    "盤面サイズは 6・8・10 のいずれか",
    "engine ごとに model_id が空でなく、rating は有限、rating_deviation は有限で正",
    "同じ model_id・model_version・seed の engine が2つ以上あれば重複として拒否する（engine 別の結果を潰さないため、重複は作らせない）",
    "engine の診断のキーは重複させない（JSON のオブジェクトとして読み戻せるように）",
    "engine の候補は同じ手を2回持たない。value と q は有限、policy は 0 以上 1 以下",
    "disagreement の値は有限で、distinct_selected_moves は engine の数以下",
    "exact が完了していれば final_disc_difference を持つ。合法手が1つでもある局面では selected_move も持つ（パス・終局は手を持たない）",
    "after が exact なら exact が完了していなければならない"
  ],
  "引数": { "record": "検査する記録" },
  "戻り値": { "vector<string>": "違反の理由の一覧。空なら schema に適合する" },
  "副作用": "なし",
  "補足": ["検査は行うが、記録を書き換えない。書き出し側（relabel_record_to_json）は変更しない"]
}
*/
[[nodiscard]] std::vector<std::string> validate_relabel_record_schema(
    const RelabelRecord& record);

}  // namespace kadoka::othello
