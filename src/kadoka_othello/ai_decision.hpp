#pragma once

#include <optional>
#include <string_view>
#include <string>
#include <utility>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "AIDecisionKind": "AI の判断結果の種類（手・パス・エラー・タイムアウト・キャンセル）を表す" }
}
*/
enum class AIDecisionKind {
    Move,
    Pass,
    Error,
    Timeout,
    Cancelled,
};

/*
{
  "責務": { "to_string": "判断結果の種類を診断用の文字列にする" },
  "引数": { "kind": "判断結果の種類" },
  "戻り値": { "string_view": "種類の名前" }
}
*/
inline std::string_view to_string(AIDecisionKind kind) noexcept {
    switch (kind) {
        case AIDecisionKind::Move:
            return "Move";
        case AIDecisionKind::Pass:
            return "Pass";
        case AIDecisionKind::Error:
            return "Error";
        case AIDecisionKind::Timeout:
            return "Timeout";
        case AIDecisionKind::Cancelled:
            return "Cancelled";
    }
    return "Error";
}

/*
{
  "責務": { "AIError": "AI の失敗を安定したコードと診断メッセージで表す" },
  "フィールド": {
    "code": "安定した失敗コード。処理の分岐はこれを見る",
    "message": "診断用の説明文。処理の分岐には使わない"
  }
}
*/
struct AIError {
    std::string code;
    std::string message;
};

/*
{
  "責務": { "AIDecision": "AI の判断結果を、種類ごとに必要な情報とともに保持する" },
  "フィールド": {
    "kind": "判断結果の種類",
    "move": "Move のときだけ必要な手",
    "error": "Error のときだけ必要な失敗情報"
  },
  "補足": ["不変条件は validate_ai_decision で検査する"]
}
*/
struct AIDecision {
    AIDecisionKind kind{AIDecisionKind::Error};
    std::optional<Position> move;
    std::optional<AIError> error;
};

/*
{
  "責務": { "validate_ai_decision": "判断結果が種類ごとの不変条件を満たすかを検査する" },
  "処理": [
    "Move は手を必要とし、エラーを持たない",
    "Pass は手もエラーも持たない",
    "Error は安定したエラーコードを必要とし、手を持たない",
    "Timeout と Cancelled は手もエラーも持たない"
  ],
  "引数": { "decision": "検査する判断結果" },
  "戻り値": { "bool": "不変条件を満たせば true" }
}
*/
inline bool validate_ai_decision(const AIDecision& decision) noexcept {
    switch (decision.kind) {
        case AIDecisionKind::Move:
            return decision.move.has_value() && !decision.error.has_value();
        case AIDecisionKind::Pass:
            return !decision.move.has_value() && !decision.error.has_value();
        case AIDecisionKind::Error:
            return !decision.move.has_value() && decision.error.has_value() && !decision.error->code.empty();
        case AIDecisionKind::Timeout:
        case AIDecisionKind::Cancelled:
            return !decision.move.has_value() && !decision.error.has_value();
    }
    return false;
}

/*
{
  "責務": { "decision_from_move": "従来の「手だけを返す」AI の出力を Move の判断結果にする（互換用）" },
  "処理": ["手を持つ Move の判断結果を作る"],
  "引数": { "move": "AI が選んだ手" },
  "戻り値": { "AIDecision": "Move の判断結果" },
  "補足": ["この互換変換は標準規則の手の提案専用。Pass や失敗は表せないため、新しい経路では使わない"]
}
*/
inline AIDecision decision_from_move(Position move) noexcept {
    AIDecision decision;
    decision.kind = AIDecisionKind::Move;
    decision.move = move;
    return decision;
}

/*
{
  "責務": { "decision_pass": "パスの判断結果を作る" },
  "戻り値": { "AIDecision": "Pass の判断結果" }
}
*/
inline AIDecision decision_pass() noexcept {
    AIDecision decision;
    decision.kind = AIDecisionKind::Pass;
    return decision;
}

/*
{
  "責務": { "decision_timeout": "応答時間切れの判断結果を作る" },
  "戻り値": { "AIDecision": "Timeout の判断結果。失敗コードは持たない" },
  "補足": ["Timeout は手もエラーも持たない（validate_ai_decision の不変条件）"]
}
*/
inline AIDecision decision_timeout() noexcept {
    AIDecision decision;
    decision.kind = AIDecisionKind::Timeout;
    return decision;
}

/*
{
  "責務": { "decision_error": "安定したコードで失敗を表す判断結果を作る" },
  "引数": {
    "code": "安定した失敗コード",
    "message": "診断用の説明文"
  },
  "戻り値": { "AIDecision": "Error の判断結果" }
}
*/
inline AIDecision decision_error(std::string code, std::string message) {
    AIDecision decision;
    decision.kind = AIDecisionKind::Error;
    decision.error = AIError{std::move(code), std::move(message)};
    return decision;
}

}  // namespace kadoka::othello
