#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/score_value.hpp"

namespace kadoka::othello {

// 共通診断 envelope（diagnostic_envelope.hpp）。AIInspection が不完全型のまま参照する（#387）
struct DiagnosticEnvelope;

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

// AIInspection の形式の版。v2 から、候補の型付きスコアと診断の版を持つ（#450）
inline constexpr std::uint32_t kAIInspectionSchemaVersion = 2;

// 候補の尺度が未確定のときの仮の scale_id（producer が尺度を確定するまで使う）
inline constexpr std::string_view kAICandidateUnspecifiedScaleId = "ai.candidate.unspecified.v1";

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
    "producerごとの確定は doc/ai-protocol.md の表で行い、型付きの読み取りは candidate_value_score / candidate_q_score で行う"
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

/*
{
  "責務": { "candidate_value_score": "候補の value を型付きの ScoreValue として読む（#450）" },
  "処理": [
    "value・value_semantic・value_perspective をそのまま ScoreValue へ写す",
    "certainty は Estimated とし、scale_id は kAICandidateUnspecifiedScaleId を使う"
  ],
  "引数": { "candidate": "読む候補" },
  "戻り値": { "ScoreValue": "候補の推定スコア" },
  "補足": [
    "scale_id は producer が尺度を確定するまでの仮の識別子であり、尺度の意味を表さない",
    "value の値域は semantic によって違うため、この関数では検査しない"
  ]
}
*/
inline ScoreValue candidate_value_score(const AICandidate& candidate) {
    ScoreValue score;
    score.value = candidate.value;
    score.semantic = candidate.value_semantic;
    score.perspective = candidate.value_perspective;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = std::string(kAICandidateUnspecifiedScaleId);
    return score;
}

/*
{
  "責務": { "candidate_q_score": "候補の Q を型付きの ScoreValue として読む（#450）" },
  "処理": [
    "Q を提供しない候補は空を返す",
    "Q の semantic は Q、perspective は value と同じ値を使う"
  ],
  "引数": { "candidate": "読む候補" },
  "戻り値": { "optional<ScoreValue>": "Q があれば推定スコア、なければ空" },
  "補足": [
    "Q の値域は producer が定めるため、validate_score は呼ばない（有限性は validate_ai_candidate が検査する）"
  ]
}
*/
inline std::optional<ScoreValue> candidate_q_score(const AICandidate& candidate) {
    if (!candidate.q) return std::nullopt;
    ScoreValue score;
    score.value = *candidate.q;
    score.semantic = ScoreSemantic::Q;
    score.perspective = candidate.value_perspective;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = std::string(kAICandidateUnspecifiedScaleId);
    return score;
}

struct AIDiagnostic {
    std::string key;
    std::string value;
};

/*
{
  "責務": { "AIInspection": "解析用に、判断結果・候補・診断をまとめて保持する（#450）" },
  "フィールド": {
    "output": "判断結果と標準の計測値",
    "candidates": "候補一覧。think() では作らず、inspect() だけが作る",
    "diagnostics": "key と value の診断。未知の key もそのまま保持する",
    "envelope": "共通 envelope（#387）。省略可で、既定は空（nullptr）。diagnostics の写しを1つの section に入れたもの",
    "schema_version": "この構造の形式の版。既定は kAIInspectionSchemaVersion"
  },
  "補足": [
    "envelope は追加の任意フィールド。diagnostics は変えず、従来の読み手はそのまま読める",
    "envelope は diagnostic_envelope.hpp の attach_diagnostic_envelope で付ける。不完全型のままで済むよう shared_ptr で持つ（読み取り専用で共有する）",
    "ModelRecord の JSONL には envelope を書かない（Record 本体へ混ぜない）",
    "診断の標準の計測値は output.metrics へ変換して読む。変換できない値は受理しない",
    "schema_version を変えるのは、フィールドの意味が変わる時だけ"
  ]
}
*/
struct AIInspection {
    std::uint32_t schema_version{kAIInspectionSchemaVersion};
    AIOutput output{};
    std::vector<AICandidate> candidates;
    std::vector<AIDiagnostic> diagnostics;
    std::shared_ptr<const DiagnosticEnvelope> envelope;
};

/*
{
  "責務": { "MatchAIContext": "1対局の中で AI の実体を作る時に渡す、対局ごとの文脈を保持する（#444）" },
  "フィールド": {
    "game_id": "対局の識別子。空の時は実体が自分で作る（外部プロセスの対局識別に使う）",
    "participant_id": "参加者の識別子。表示や記録の照合に使い、動作には使わない",
    "seed": "この対局専用の乱数 seed。同じ package でも対局ごとに変えてよい",
    "reusable_process": "true なら外部プロセスを対局の間で残し、start_game ごとに game_id を変えて再利用する（#45）。V2 の persistent だけ効く"
  },
  "補足": [
    "対局の状態（乱数・直前の手の記憶・セッション）は対局ごとの IAIEngine の実体に置く",
    "盤面・規則・時間の情報は AIInput で手ごとに渡すため、ここには含めない"
  ]
}
*/
struct MatchAIContext {
    std::string game_id;
    std::string participant_id;
    std::uint64_t seed{0};
    // 外部プロセスを対局の間で残すかどうか。既定は対局ごとに作り直す（#45）
    bool reusable_process{false};
};

class IAIEngine {
public:
    virtual ~IAIEngine() = default;

    [[nodiscard]] virtual std::string id() const = 0;
    [[nodiscard]] virtual AIOutput think(const AIInput& input) = 0;

    // Development tools may request candidates and diagnostics. Games should use think() only.
    [[nodiscard]] virtual AIInspection inspect(const AIInput& input);

    /*
    {
      "責務": { "start_game": "対局の開始を実体へ伝える。既定では何もしない（#444）" },
      "処理": [
        "対局専用の実体は、ここで対局の状態を用意してよい",
        "対局の状態を持たない実体（RandomAI など）は何もしなくてよい"
      ],
      "引数": { "context": "対局の文脈" },
      "副作用": "外部プロセスの実体では、start_game の送信と ACK の確認を行う",
      "エラー": "実体が失敗を判断結果として返す時は例外を投げず、次の think で Error を返す"
    }
    */
    virtual void start_game(const MatchAIContext& context);

    /*
    {
      "責務": { "end_game": "対局の終了を実体へ伝える。既定では何もしない（#444）" },
      "処理": [
        "対局専用の資源（外部プロセスなど）をここで解放してよい",
        "終了後に think を呼んだ時の挙動は実体ごとに決める"
      ],
      "副作用": "外部プロセスの実体では、プロセスを終了させる",
      "補足": ["league は対局ごとに実体を作り直し、対局の終わりに end_game を呼ぶ"]
    }
    */
    virtual void end_game();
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
