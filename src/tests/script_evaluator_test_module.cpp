#include "kadoka_othello/script_evaluator_abi.h"

/*
{
  "責務": { "kadoka_script_evaluator_v1": "テスト用のネイティブ評価器。候補の id が小さいほど評価が高い（#450 の think/inspect テスト）" },
  "引数": {
    "cases": "評価する候補",
    "case_count": "候補の数",
    "sink": "結果を返す先"
  },
  "戻り値": { "int": "成功なら 0" }
}
*/
extern "C" int kadoka_script_evaluator_v1(
    const KadokaScriptEvaluatorCaseV1* cases,
    size_t case_count,
    const KadokaScriptEvaluatorSinkV1* sink) {
    for (size_t index = 0; index < case_count; ++index) {
        if (sink->begin_result(sink->context, cases[index].id) != 0) return 1;
        // id が 0 の候補が最も高い評価になる
        if (sink->value(sink->context, "score", -static_cast<double>(cases[index].id)) != 0) return 1;
        if (sink->end_result(sink->context) != 0) return 1;
    }
    return 0;
}
