#pragma once

#include <cmath>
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

/*
{
  "責務": { "AIMoveMetrics": "1手の計測値を保持する（#451）" },
  "フィールド": {
    "nodes": "探索ノード数（個数）",
    "simulations": "シミュレーション数（回数）",
    "depth": "完了した探索の深さ（手数）",
    "search_effort": "AI が報告した作業量。単位は AI ごとに未定義のため、比較に使わない",
    "elapsed_ms": "Runtime が外側で測った経過時間（ミリ秒）。AI の報告は使わない"
  },
  "補足": ["search_effort と elapsed_ms は別の意味。混ぜて書かない"]
}
*/
struct AIMoveMetrics {
    std::optional<std::uint64_t> nodes;
    std::optional<std::uint64_t> simulations;
    std::optional<std::size_t> depth;
    std::optional<double> search_effort;
    std::optional<double> elapsed_ms;
};

/*
{
  "責務": { "AIOutput": "AI の出力（判断結果と計測値）を保持する" },
  "フィールド": {
    "decision": "判断結果（AIDecision）。手は decision の Move から読む",
    "metrics": "計測値"
  },
  "補足": [
    "既定値は『未設定』のエラー判断結果で、設定漏れを検出できる",
    "手から作ると decision は Move になる",
    "手は ai_output_selected_move で取り出す"
  ]
}
*/
struct AIOutput {
    AIOutput() = default;
    // 手から作る。decision は Move の判断結果になる
    AIOutput(Position chosen) : decision(decision_from_move(chosen)) {}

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

/*
{
  "責務": { "validate_ai_candidate": "AI が返した候補の数値が契約を満たすかを検査する（#450）" },
  "処理": [
    "value と q が有限数であることを確認する",
    "policy が有限で、0 以上 1 以下の確率であることを確認する"
  ],
  "引数": { "candidate": "検査する候補" },
  "戻り値": { "bool": "契約を満たせば true" },
  "補足": ["value の値域は意味によって違うため、ここでは検査しない（尺度の検査は ScoreValue が行う）"]
}
*/
inline bool validate_ai_candidate(const AICandidate& candidate) noexcept {
    if (!std::isfinite(candidate.value)) return false;
    if (!std::isfinite(candidate.policy)) return false;
    if (candidate.policy < 0.0 || candidate.policy > 1.0) return false;
    if (candidate.q && !std::isfinite(*candidate.q)) return false;
    return true;
}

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
