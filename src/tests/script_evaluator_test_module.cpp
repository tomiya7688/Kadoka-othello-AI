#include <cmath>
#include <cstring>
#include <limits>

#include "kadoka_othello/script_evaluator_abi.h"

namespace {

/*
{
  "責務": { "fault_mode_of": "候補の特徴量から、テスト用に壊す結果の種類を読む（#52）" },
  "処理": ["key が fault:nan・fault:inf・fault:duplicate の特徴量を探す", "見つからなければ正常系の null を返す"],
  "引数": { "item": "評価する候補" },
  "戻り値": { "const char*": "壊す種類の名前。正常系なら null" },
  "副作用": "なし"
}
*/
const char* fault_mode_of(const KadokaScriptEvaluatorCaseV1& item) {
    for (size_t i = 0; i < item.feature_count; ++i) {
        const char* key = item.features[i].key;
        if (std::strcmp(key, "fault:nan") == 0) return "nan";
        if (std::strcmp(key, "fault:inf") == 0) return "inf";
        if (std::strcmp(key, "fault:duplicate") == 0) return "duplicate";
    }
    return nullptr;
}

}  // namespace

/*
{
  "責務": { "kadoka_script_evaluator_v1": "テスト用のネイティブ評価器。候補の id が小さいほど評価が高い（#450 の think/inspect テスト）。fault:* の特徴量があれば不正な結果を返す（#52）" },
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
        const char* fault = fault_mode_of(cases[index]);
        const double score = -static_cast<double>(cases[index].id);
        if (fault != nullptr && std::strcmp(fault, "nan") == 0) {
            if (sink->value(sink->context, "score", std::numeric_limits<double>::quiet_NaN()) != 0) return 1;
        } else if (fault != nullptr && std::strcmp(fault, "inf") == 0) {
            if (sink->value(sink->context, "score", std::numeric_limits<double>::infinity()) != 0) return 1;
        } else if (fault != nullptr && std::strcmp(fault, "duplicate") == 0) {
            if (sink->value(sink->context, "score", score) != 0) return 1;
            if (sink->value(sink->context, "score", score) != 0) return 1;
        } else {
            // id が 0 の候補が最も高い評価になる
            if (sink->value(sink->context, "score", score) != 0) return 1;
        }
        if (sink->end_result(sink->context) != 0) return 1;
    }
    return 0;
}
