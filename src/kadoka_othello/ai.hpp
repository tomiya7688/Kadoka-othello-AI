#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/score_value.hpp"

namespace kadoka::othello {

using AIInput = CoreStateView;

struct AIMoveMetrics {
    std::optional<std::uint64_t> nodes;
    std::optional<std::uint64_t> simulations;
    std::optional<std::size_t> depth;
    std::optional<double> search_effort;
};

/*
{
  "責務": { "AIOutput": "AI の出力（判断結果と計測値）を保持する" },
  "フィールド": {
    "move": "従来の手（互換用）。decision の Move と一致する",
    "decision": "判断結果（AIDecision）。新しい経路はこちらを見る",
    "metrics": "計測値"
  },
  "補足": [
    "既定値は『未設定』のエラー判断結果で、設定漏れを検出できる",
    "手だけから作ると decision は Move になり、move と一致する",
    "move は移行完了まで残す"
  ]
}
*/
struct AIOutput {
    AIOutput() = default;
    // 手から作る。decision は Move の判断結果になり、move と一致する
    AIOutput(Position chosen) : move(chosen), decision(decision_from_move(chosen)) {}

    Position move{};
    AIDecision decision{decision_error("not_set", "AI decision was not set")};
    AIMoveMetrics metrics;
};

/*
{
  "責務": { "ai_output_selected_move": "AIOutput が指定した手を判断結果から取り出す。Move 以外は手が無い" },
  "処理": ["判断結果が Move なら、その手を返す", "それ以外は空を返す"],
  "引数": { "output": "AI の出力" },
  "戻り値": { "optional<Position>": "指した手。Pass・Error・Timeout・Cancelled は空" },
  "補足": ["従来の move フィールドは読まない。手が無い判断で既定値の手を誤って使わないため"]
}
*/
inline std::optional<Position> ai_output_selected_move(const AIOutput& output) noexcept {
    if (output.decision.kind != AIDecisionKind::Move) return std::nullopt;
    return output.decision.move;
}

/*
{
  "責務": { "ai_output_is_consistent": "AIOutput の従来の手と判断結果が一致するかを検査する" },
  "処理": ["decision が Move で、その手が move と一致するかを確認する"],
  "引数": { "output": "検査する AI 出力" },
  "戻り値": { "bool": "一致していれば true" }
}
*/
inline bool ai_output_is_consistent(const AIOutput& output) noexcept {
    return output.decision.kind == AIDecisionKind::Move &&
           output.decision.move.has_value() &&
           *output.decision.move == output.move;
}

void apply_standard_ai_metric(
    AIOutput& output,
    std::string_view key,
    std::string_view value);

/*
{
  "責務": { "AICandidate": "解析用に、AIが返した合法候補1手の評価を保持する" },
  "フィールド": {
    "move": "候補の手",
    "value": "候補の評価値（数値本体）",
    "policy": "候補の方策確率",
    "q": "任意のQ値。提供しないAIでは空",
    "value_semantic": "valueが何を表すか。既定はHeuristic",
    "value_perspective": "valueの符号基準。既定はSideToMove"
  },
  "補足": [
    "value_semantic と value_perspective の既定値は、既存producerの実際の意味を確認するまでの仮定である",
    "producerごとの確定と型付けは Issue #450 で行う"
  ]
}
*/
struct AICandidate {
    Position move{};
    double value{};
    double policy{};
    std::optional<double> q;
    // 既定値は仮定。producerの実際の意味が確定したら各producerで設定する
    ScoreSemantic value_semantic{ScoreSemantic::Heuristic};
    ScorePerspective value_perspective{ScorePerspective::SideToMove};
};

struct AIDiagnostic {
    std::string key;
    std::string value;
};

struct AIInspection {
    AIOutput output{};
    std::vector<AICandidate> candidates;
    std::vector<AIDiagnostic> diagnostics;
};

class IAIEngine {
public:
    virtual ~IAIEngine() = default;

    [[nodiscard]] virtual std::string id() const = 0;
    [[nodiscard]] virtual AIOutput think(const AIInput& input) = 0;

    // Development tools may request candidates and diagnostics. Games should use think() only.
    [[nodiscard]] virtual AIInspection inspect(const AIInput& input);
};

class RandomAI final : public IAIEngine {
public:
    explicit RandomAI(std::uint64_t seed = 0);

    [[nodiscard]] std::string id() const override;
    [[nodiscard]] AIOutput think(const AIInput& input) override;
    [[nodiscard]] AIInspection inspect(const AIInput& input) override;

private:
    std::mt19937_64 rng_;
};

struct AIPackage {
    IAIEngine* engine{nullptr};
};

[[nodiscard]] AIOutput invoke_ai(
    AIPackage package,
    const AIInput& input);

[[nodiscard]] AIInspection inspect_ai(
    AIPackage package,
    const AIInput& input);

}  // namespace kadoka::othello
