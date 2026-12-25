#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai_decision.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/defensive_selection.hpp"
#include "kadoka_othello/risk_calibration.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kPessimisticSearchFormat = "kadoka.pessimistic_search.v1";

/*
{
  "責務": { "PositionValueFunction": "局面を、根の手番側の視点の評価値（有限の実数）にする関数を表す（#282）" },
  "引数": {
    "board": "評価する盤面",
    "root": "根で手を選ぶ側。値はこの側から見た良さとする"
  },
  "戻り値": "有限の評価値。非有限の値は探索側が invalid_argument で拒否する",
  "補足": [
    "評価関数は差し替え可能な外部の関数であり、本モジュールは評価の中身を決めない"
  ]
}
*/
using PositionValueFunction = std::function<double(const Board& board, Player root)>;

/*
{
  "責務": { "PessimisticScoring": "候補手のスコア化の方式を表す。方式を差し替えて比較できるよう列挙にする（#282）" },
  "処理": [
    "kNormalValue は相手の応手を見ない1手評価（通常評価値）であり、探索をしない比較用の既定方式",
    "kWorstCase は相手の全応手のうち最も悪い値（worst-case baseline）",
    "kLowerQuantile は応手の値を昇順に並べた時の alpha 分位の値（下側分位）",
    "kCvar は最悪側 alpha 割の平均（CVaR の下側版）"
  ]
}
*/
enum class PessimisticScoring {
    kNormalValue,
    kWorstCase,
    kLowerQuantile,
    kCvar,
};

/*
{
  "責務": { "pessimistic_scoring_name": "スコア方式の名前を JSON・診断用の snake_case 文字列で返す" },
  "引数": { "scoring": "名前を返すスコア方式" },
  "戻り値": { "string": "normal_value・worst_case・lower_quantile・cvar のいずれか" },
  "エラー": { "std::invalid_argument": "未知のスコア方式の時" }
}
*/
[[nodiscard]] std::string pessimistic_scoring_name(PessimisticScoring scoring);

/*
{
  "責務": { "PessimisticOptions": "悲観的な浅い探索の方式・深さ・分位・破局の閾値を保持する（#282）" },
  "フィールド": {
    "scoring": "候補手のスコア化の方式。既定は worst_case",
    "punishment_depth": "相手の報復の深さ。1 は相手の応手後の評価、2 は加えて自分の最善の返し（1 か 2 のみ）",
    "quantile_alpha": "lower_quantile の分位と cvar の割合（0〜1。cvar は 0 より大きい必要がある）",
    "catastrophe_threshold": "未指定でなければ、スコアがこれ以下の候補を探索が証明した破局とする"
  },
  "補足": [
    "既定値は差替え可能な初期値であり、正しい定義ではない"
  ]
}
*/
struct PessimisticOptions {
    PessimisticScoring scoring{PessimisticScoring::kWorstCase};
    int punishment_depth{1};
    double quantile_alpha{0.25};
    std::optional<double> catastrophe_threshold;
};

/*
{
  "責務": { "PessimisticLatencyMetrics": "探索1回の遅延と作業量の指標を保持する（#282 の遅延指標）" },
  "フィールド": {
    "elapsed_ms": "探索の開始から終了までの経過時間（ミリ秒。now 関数で測る）",
    "root_move_count": "根の合法手の件数",
    "one_ply_evaluations": "1手評価に使った評価関数の呼び出し回数（予算の対象外で、合法手の件数以下）",
    "search_nodes": "相手の応手以降の探索で評価した葉の件数（予算の対象）",
    "evaluated_candidates": "スコアが確定した候補手の件数（途中で止まると全件未満になる）"
  },
  "補足": [
    "時間は実行環境に依存するため、テストでは fake clock を渡して決定的に確かめる"
  ]
}
*/
struct PessimisticLatencyMetrics {
    double elapsed_ms{};
    std::size_t root_move_count{};
    std::uint64_t one_ply_evaluations{};
    std::uint64_t search_nodes{};
    std::size_t evaluated_candidates{};
};

/*
{
  "責務": { "PessimisticCandidateScore": "1つの根の候補手について、1手評価・確定したスコア・破局判定を表す（#282）" },
  "フィールド": {
    "move": "根の合法手",
    "one_ply": "相手の応手を見ない評価値（kNormalValue の値であり、探索順にも使う）",
    "score": "選択方式で決めたスコア。確定していない時は未指定",
    "complete": "この候補の応手の探索が最後まで終わり、score が確定した時 true",
    "proven_catastrophic": "catastrophe_threshold 以下の score が確定した時 true"
  },
  "補足": [
    "途中で止まった候補は score を持たない。部分的な最悪値を exact として扱わないため"
  ]
}
*/
struct PessimisticCandidateScore {
    Position move{};
    double one_ply{};
    std::optional<double> score;
    bool complete{false};
    bool proven_catastrophic{false};
};

/*
{
  "責務": { "PessimisticSearchResult": "悲観的な浅い探索の結果（判断・候補ごとのスコア・停止理由・遅延指標）を表す（#282）" },
  "フィールド": {
    "decision": "Move または Pass の判断結果。validate_ai_decision の不変条件を満たす",
    "chosen_index": "選んだ候補の添字（candidates の添字）。パスの時は未指定",
    "candidates": "候補ごとのスコア（根の合法手と同じ順）",
    "status": "探索の停止理由。Complete 以外では全候補が確定していない",
    "completed_depth": "完了した報復の深さ（kNormalValue は 0）",
    "fallback_used": "スコアが1件も確定せず、1手評価の最大の手を選んだ時 true",
    "metrics": "遅延と作業量の指標"
  },
  "補足": [
    "is_exact() は status が Complete の時だけ真で、部分結果を exact として扱わない"
  ]
}
*/
struct PessimisticSearchResult {
    AIDecision decision;
    std::optional<std::size_t> chosen_index;
    std::vector<PessimisticCandidateScore> candidates;
    CompletionStatus status{CompletionStatus::Complete};
    int completed_depth{0};
    bool fallback_used{false};
    PessimisticLatencyMetrics metrics;

    // 探索が上限・期限・キャンセルに邪魔されず完了したかを返す
    [[nodiscard]] bool is_exact() const noexcept;
};

/*
{
  "責務": { "select_pessimistic_move": "根の合法手を、相手の報復を見た悲観的なスコアで評価して1手を選ぶ（#282）" },
  "処理": [
    "合法手が無ければ Pass を返す",
    "各候補の1手評価を求める（予算の対象外。合法手の件数分だけ評価する）",
    "kNormalValue の時はここで終わり、1手評価の最大の手を選ぶ",
    "1手評価の高い順に候補を探索し、相手の各応手（と depth 2 では自分の返し）の葉を評価してスコアにする",
    "予算または期限で止まったら、その候補は破棄し、確定済みの候補だけで選ぶ。1件も確定しなければ1手評価の最大の手を fallback とする",
    "catastrophe_threshold 以下のスコアの候補は proven_catastrophic とし、選択で後回しにする"
  ],
  "引数": {
    "board": "根の盤面",
    "to_move": "根で手を選ぶ側",
    "value": "局面の評価関数（根の手番側の視点）",
    "options": "スコア方式・報復の深さ・分位・破局の閾値",
    "budget": "探索ノード数の上限（max_nodes）と時間の上限（max_time_ms）。max_time_ms は期限が無い時だけ開始時刻から換算する",
    "deadline": "外部の期限とキャンセル",
    "now": "monotonic clock の現在時刻を返す関数。既定は steady_clock。テストでは fake clock を渡す"
  },
  "戻り値": { "result": "判断・候補ごとのスコア・停止理由・遅延指標" },
  "副作用": { "なし": "引数の盤面は変更しない。now 関数を呼ぶ" },
  "エラー": {
    "std::invalid_argument": "報復の深さが 1 か 2 でない・分位が範囲外・評価値が非有限・閾値が非有限の時"
  },
  "補足": [
    "予算の対象は相手の応手以降の葉の評価だけで、1手評価は合法手の件数分として別に計上する",
    "同じ入力と同じ now の列からは同じ結果を返す（候補の順序は合法手の順、探索順は1手評価と添字で決める）"
  ]
}
*/
[[nodiscard]] PessimisticSearchResult select_pessimistic_move(
    const Board& board,
    Player to_move,
    const PositionValueFunction& value,
    const PessimisticOptions& options,
    const SearchBudget& budget,
    const SearchDeadline& deadline,
    const std::function<SearchDeadline::Clock::time_point()>& now = {});

/*
{
  "責務": { "apply_pessimistic_risk_filter": "探索結果と #280・#281 の校正済み risk を合わせ、危険手を除いて1手を選ぶ（#282）" },
  "処理": [
    "calibrated の各手について探索のスコアを求める。破局と証明された手は p_catastrophic を 1、p_safe_within_regret を 0 に置き換える",
    "select_defensive_move で hard reject と least_bad を判定する（#281 の規則）",
    "least_bad でなければ、除外後に残った候補のうちリスク調整後の効用（score − risk_weight × p_catastrophic）が最大の手を選ぶ（同点は添字の小さい方）",
    "risk_weight が 0 の時は効用がスコアと一致し、リスクを探索の評価に反映しない（既定の動作）"
  ],
  "引数": {
    "search": "select_pessimistic_move の結果",
    "calibrated": "合法手ごとの校正済み risk と routing。手は search の候補と同じ集合でなければならない",
    "profile": "適用する threshold profile",
    "risk_weight": "探索の評価へ反映するリスクの重み（0 以上の有限値）。既定 0 はリスクを反映しない。大きいほど p_catastrophic の高い手を避ける"
  },
  "戻り値": "探索で確定した全候補を使った選択結果。探索が途中で止まっていた時は nullopt（部分結果と学習 risk を混ぜない）",
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "calibrated と search の候補の集合が一致しない、profile が不正な時、risk_weight が負または非有限の時"
  },
  "補足": [
    "探索が証明した破局は学習モデルの校正値より優先する。これは校正値ではなく探索の結果による上書きである",
    "nullopt の時、呼び出し側は search.decision（fallback を含む）を使う"
  ]
}
*/
[[nodiscard]] std::optional<DefensiveSelectionResult> apply_pessimistic_risk_filter(
    const PessimisticSearchResult& search,
    const std::vector<DefensiveCandidate>& calibrated,
    const RiskThresholdProfile& profile,
    double risk_weight = 0.0);

/*
{
  "責務": { "pessimistic_search_to_json": "悲観的探索の結果を診断用の JSON 文字列にする（#282）" },
  "処理": [
    "format・判断の種類・選んだ手・停止理由・深さ・fallback の有無を書く",
    "遅延指標と、候補ごとの1手評価・スコア・完了・破局の有無を書く"
  ],
  "引数": { "result": "探索結果" },
  "戻り値": { "string": "kadoka.pessimistic_search.v1 の JSON 文字列" },
  "補足": [
    "非有限の数値は書き出さず、スコアが無い候補は null と書く"
  ]
}
*/
[[nodiscard]] std::string pessimistic_search_to_json(const PessimisticSearchResult& result);

}  // namespace kadoka::othello
