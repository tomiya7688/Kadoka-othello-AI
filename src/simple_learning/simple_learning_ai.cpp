#include "simple_learning/simple_learning_ai.hpp"

#include <chrono>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::othello::simple_learning {

namespace {

// 推論の経過時間を測る時計（Runtime が外側で測る値）
using Clock = std::chrono::steady_clock;

// 合法性マスクの中の、唯一の合法手（添字）を探す
/*
{
  "責務": { "only_legal_square": "合法性マスクの中で立っている唯一の添字を返す（#315）" },
  "引数": { "legal": "合法性マスク（立っている数は 1 つであること）" },
  "戻り値": { "size_t": "立っている添字。無ければ kPassIndex" }
}
*/
std::size_t only_legal_square(const LegalMask& legal) {
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        if (legal[i]) return i;
    }
    return kPassIndex;
}

// 安定したコードの失敗を、AIOutput の Error 判断として作る（例外は投げない）
/*
{
  "責務": { "error_output": "安定したコードと説明から、Error 判断の AIOutput を作る（#315）" },
  "引数": { "code": "安定した失敗コード", "message": "診断用の説明文" },
  "戻り値": { "AIOutput": "decision が Error の出力" }
}
*/
AIOutput error_output(std::string_view code, std::string message) {
    AIOutput output;
    output.decision = decision_error(std::string(code), std::move(message));
    return output;
}

}  // namespace

SimpleLearningAI::SimpleLearningAI(std::shared_ptr<const SimpleLearningModel> model)
    : model_(std::move(model)) {
    if (!model_) {
        throw std::invalid_argument("simple_learning.invalid_model: モデルが空");
    }
}

std::string SimpleLearningAI::id() const {
    return std::string(kSimpleLearningAIId);
}

AIOutput SimpleLearningAI::think(const AIInput& input) {
    ++telemetry_.think_calls;

    // 入力の検査。盤面が無い・10x10 でない・標準規則でないものは推論せず拒否する
    if (input.board == nullptr) {
        ++telemetry_.errors;
        return error_output(kErrorInvalidInput, "盤面が無い");
    }
    if (input.board->size() != kBoardSize10) {
        ++telemetry_.errors;
        return error_output(kErrorUnsupportedBoard, "simple_learning は 10x10 だけを扱う");
    }
    if (input.rules.variant != GameVariant::Standard) {
        ++telemetry_.errors;
        return error_output(kErrorUnsupportedRules, "simple_learning は標準規則だけを扱う");
    }

    const Board& board = *input.board;
    const Player side = input.side_to_move;

    // 合法手の導出。0 なら pass、1 なら推論を省いてその手にする
    const std::size_t legal_count = compute_legal_mask(board, side, legal_);
    if (legal_count == 0) {
        ++telemetry_.passes;
        AIOutput output;
        output.decision = decision_pass();
        return output;
    }
    if (legal_count == 1) {
        ++telemetry_.forced_moves;
        telemetry_.last_inference_ns = 0;
        return AIOutput{index_to_square(only_legal_square(legal_))};
    }

    // 推論。固定バッファへ入力を書き、ネットワークを通す
    const auto started = Clock::now();
    encode_into(board, side, legal_, input_);
    const ForwardOutput output = forward(model_->network(), input_);
    ++telemetry_.inference_calls;

    // 有限性の検査。NaN・Inf の出力からは手を選ばない
    if (!std::isfinite(output.value)) {
        ++telemetry_.errors;
        return error_output(kErrorNonFiniteOutput, "value が有限でない");
    }
    for (const float logit : output.logits) {
        if (!std::isfinite(logit)) {
            ++telemetry_.errors;
            return error_output(kErrorNonFiniteOutput, "policy が有限でない");
        }
    }

    // 合法マスクを掛けた argmax（同点は小さい添字）。合法手が 2 つ以上なので必ず選べる
    const std::size_t chosen = select_legal_index(output, legal_);
    if (chosen >= kSquareCount) {
        ++telemetry_.errors;
        return error_output(kErrorInferenceFailed, "pass が選ばれた");
    }
    const auto elapsed = Clock::now() - started;
    telemetry_.last_inference_ns =
        static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count());
    return AIOutput{index_to_square(chosen)};
}

SimpleLearningTelemetry SimpleLearningAI::telemetry() const noexcept {
    return telemetry_;
}

}  // namespace kadoka::othello::simple_learning
