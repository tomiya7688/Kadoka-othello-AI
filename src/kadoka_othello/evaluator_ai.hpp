#pragma once

#include <string>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/model_descriptor.hpp"
#include "kadoka_othello/script_evaluator.hpp"

namespace kadoka::othello {

class EvaluatorAI final : public IAIEngine {
public:
    EvaluatorAI(std::string package_id, const ModelRootDescriptor& model);
    /*
    {
      "責務": { "EvaluatorAI(evaluator)": "評価器を直接受け取って評価AIを作る。テストと差し替え用" },
      "引数": {
        "package_id": "AI の識別子",
        "evaluator": "評価器"
      }
    }
    */
    EvaluatorAI(std::string package_id, ScriptEvaluator evaluator);

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] AIOutput think(const AIInput& input) override;
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

private:
    /*
    {
      "責務": { "evaluate": "評価器に全候補を評価させ、手を選ぶ（#450）" },
      "処理": [
        "全候補の結果を検査し、評価値が最大の手を選ぶ",
        "materialize_candidates が true の時だけ候補一覧と診断を作る（#44）",
        "結果の id 照合と全候補の検証は両方で行う"
      ],
      "引数": {
        "input": "AI 入力",
        "materialize_candidates": "候補一覧と診断を作るかどうか。think() は作らない"
      },
      "戻り値": { "AIInspection": "選んだ手と、要求された時の候補・診断" }
    }
    */
    [[nodiscard]] AIInspection evaluate(const AIInput& input, bool materialize_candidates);

    std::string package_id_;
    ScriptEvaluator evaluator_;
};

}  // namespace kadoka::othello
