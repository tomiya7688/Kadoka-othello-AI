#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "kadoka_othello/ai.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/runtime.hpp"

namespace kadoka::othello::simple_learning {

// package の AI の識別名（manifest の id と一致させる）
inline constexpr std::string_view kSimpleLearningAIId = "kadoka.simple_learning";

/*
{
  "責務": { "SimpleLearningAI": "mlp10 の推論で手を選ぶ 10x10 専用の AI（#315）" },
  "処理": [
    "think: 合法手 0 なら pass、1 なら推論を省いてその手、それ以外は 301 入力を作ってネットワークを通す",
    "推論の出力は有限性を検査し、合法マスクを掛けて決定的な argmax（同点は小さい添字）で手を選ぶ",
    "失敗は例外ではなく、安定したエラーコードの Error 判断で返す（Random fallback はしない）"
  ],
  "フィールド": {
    "model": "読み込み検査を通った固定の重み（対局の間で共有する読み取り専用の資源）",
    "input_": "301 次元の入力の固定バッファ（手ごとの確保をしない）",
    "legal_": "合法性マスクの固定バッファ",
    "telemetry_": "推論経路の計測値（対局ごとの実体に置く）"
  },
  "補足": [
    "乱数は使わない。同じ盤面と同じモデルなら、常に同じ手を返す",
    "value は選択に使わないため、think では計算しない（inspect の既定の経路も同じ手を返す）",
    "盤面の一辺が 10 でない・規則が標準でない時は、推論を行わず Error を返す"
  ]
}
*/
class SimpleLearningAI final : public IAIEngine {
public:
    /*
    {
      "責務": { "SimpleLearningAI": "共有モデルから 1 対局分の AI を作る（#315）" },
      "引数": { "model": "読み込み検査を通ったモデル（読み取り専用で共有する）" },
      "エラー": { "invalid_argument": "model が空の時" }
    }
    */
    explicit SimpleLearningAI(std::shared_ptr<const SimpleLearningModel> model);

    /*
    {
      "責務": { "id": "AI の識別名を返す" },
      "戻り値": { "string": "kadoka.simple_learning" }
    }
    */
    [[nodiscard]] std::string id() const override;

    /*
    {
      "責務": { "think": "盤面から手番の手を選ぶ（#315）" },
      "処理": [
        "盤面と手番を検査する（盤面が無い・10x10 でない・規則が標準でないなら Error）",
        "合法手を数え、0 なら Pass、1 なら推論を省いてその手を返す",
        "それ以外は符号化・推論・有限性の検査・合法マスクの argmax を行う"
      ],
      "引数": { "input": "盤面・手番・規則" },
      "戻り値": { "AIOutput": "手・Pass・または安定したコードの Error" },
      "副作用": "計測値を更新する",
      "補足": "例外を投げない。内部の想定外の失敗も inference_failed の Error で返す"
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override;

    /*
    {
      "責務": { "telemetry": "推論経路の計測値のコピーを返す（#315）" },
      "戻り値": { "SimpleLearningTelemetry": "計測値のコピー" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] SimpleLearningTelemetry telemetry() const noexcept;

private:
    std::shared_ptr<const SimpleLearningModel> model_;
    EncodedInput input_{};
    LegalMask legal_{};
    SimpleLearningTelemetry telemetry_{};
};

}  // namespace kadoka::othello::simple_learning
