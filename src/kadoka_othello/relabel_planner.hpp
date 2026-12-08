#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "kadoka_othello/relabel_checkpoint.hpp"
#include "kadoka_othello/teacher_quality.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "RelabelPlanMode": "1局面で評価する候補手の選び方を表す（#205）" },
  "値": {
    "FullLegal": "全ての合法手を評価する",
    "TopK": "方策の上位 k 手だけを評価する",
    "PlayedPlusTopK": "実際に指された手と上位 k 手を評価する",
    "TopKPlusRandomNegatives": "上位 k 手と、乱数で選んだ負例を評価する",
    "HardNegativeProbe": "危険そうに見える手を負例として評価する"
  },
  "補足": ["JSON の名前は relabel_plan_mode_name を正本とする"]
}
*/
enum class RelabelPlanMode : std::uint8_t {
    FullLegal = 0,
    TopK = 1,
    PlayedPlusTopK = 2,
    TopKPlusRandomNegatives = 3,
    HardNegativeProbe = 4,
};

/*
{
  "責務": { "RelabelPlanStatus": "計画が要求どおり完了できるかを表す（#205）" },
  "値": {
    "Complete": "要求した教師レベルを達成できる見込み",
    "Partial": "予算や条件のため、達成できるのは要求より低い教師レベルだけ。通常の完全ラベルと混同しない",
    "OverBudget": "予算の上限を超えるため実行してはならない"
  }
}
*/
enum class RelabelPlanStatus : std::uint8_t {
    Complete = 0,
    Partial = 1,
    OverBudget = 2,
};

/*
{
  "責務": { "RelabelPlanRequest": "計画の入力を保持する。すべて数値と既存の型だけで、盤面の解析は呼び出し側が行う（#205）" },
  "フィールド": {
    "position_id": "局面の識別子（game_id@ply）。work id の一部になる",
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "legal_move_count": "合法手の数（分岐数）",
    "exact_candidate": "exact 完全読みの対象か（空きマスが閾値以下で、有効な時だけ真）",
    "enable_exact": "exact の計算を許すか",
    "engine_count": "評価に使う engine の数",
    "top_k": "上位 k 手の数",
    "negative_count": "負例として確保する手の数",
    "requested_level": "要求する教師レベル",
    "seed": "負例の乱数 seed。同じ入力・seed からは同じ計画を作る",
    "limits": "1局面の上限（nodes・時間・engine 数・full-legal の合法手数・exact ノード）",
    "nodes_per_engine_call": "engine 1 回の呼び出しで見込む nodes の推定値",
    "elapsed_ms_per_engine_call": "engine 1 回の呼び出しで見込む経過時間（ミリ秒）の推定値",
    "exact_nodes_estimate": "exact 1 局面で見込む nodes の推定値"
  }
}
*/
struct RelabelPlanRequest {
    std::string position_id;
    std::size_t board_size{8};
    std::size_t legal_move_count{};
    bool exact_candidate{false};
    bool enable_exact{true};
    std::size_t engine_count{1};
    std::size_t top_k{6};
    std::size_t negative_count{0};
    TeacherQuality requested_level{TeacherQuality::T2StrongEnsemble};
    std::uint64_t seed{1};
    WorkBudgetLimits limits{};
    std::uint64_t nodes_per_engine_call{1000};
    std::uint64_t elapsed_ms_per_engine_call{1000};
    std::uint64_t exact_nodes_estimate{0};
};

/*
{
  "責務": { "RelabelPlan": "1局面ぶんの計画（評価する手の数・教師レベル・予算の判定）を保持する（#205）" },
  "フィールド": {
    "work_id": "中断再開に使う識別子。局面・候補モード・教師レベル・seed から決まる",
    "mode": "選んだ候補モード",
    "status": "完了・partial・予算超過のいずれか",
    "target_level": "要求した教師レベル",
    "achievable_level": "この計画で達成できる教師レベル",
    "usable_level": "partial の時に利用できる教師レベル。Complete の時は要求レベル",
    "candidate_count": "評価する手の数の見込み",
    "estimated_engine_calls": "engine の呼び出し回数の見込み",
    "estimated_nodes": "engine の nodes の見込み",
    "estimated_elapsed_ms": "engine の経過時間（ミリ秒）の見込み。上限 max_elapsed_ms と比べる",
    "estimated_exact_nodes": "exact の nodes の見込み（exact の対象でない時は 0）",
    "overrun": "予算を超えた上限の名前（空なら超過なし）"
  }
}
*/
struct RelabelPlan {
    std::string work_id;
    RelabelPlanMode mode{RelabelPlanMode::FullLegal};
    RelabelPlanStatus status{RelabelPlanStatus::Complete};
    TeacherQuality target_level{TeacherQuality::T2StrongEnsemble};
    TeacherQuality achievable_level{TeacherQuality::T2StrongEnsemble};
    TeacherQuality usable_level{TeacherQuality::T2StrongEnsemble};
    std::size_t candidate_count{};
    std::uint64_t estimated_engine_calls{};
    std::uint64_t estimated_nodes{};
    std::uint64_t estimated_elapsed_ms{};
    std::uint64_t estimated_exact_nodes{};
    std::string overrun;
};

/*
{
  "責務": { "RelabelCostTelemetry": "計画の見込みと実際の消費量の差を保持する（#205）" },
  "フィールド": {
    "estimated_*": "計画の見込み",
    "actual_*": "実行後に測った消費量",
    "nodes_ratio": "実際の nodes ÷ 見込みの nodes。見込みが 0 の時は 0",
    "elapsed_ratio": "実際の経過時間 ÷ 見込みの経過時間。見込みが 0 の時は 0"
  }
}
*/
struct RelabelCostTelemetry {
    std::uint64_t estimated_engine_calls{};
    std::uint64_t actual_engine_calls{};
    std::uint64_t estimated_nodes{};
    std::uint64_t actual_nodes{};
    std::uint64_t estimated_elapsed_ms{};
    std::uint64_t actual_elapsed_ms{};
    std::uint64_t estimated_exact_nodes{};
    std::uint64_t actual_exact_nodes{};
    double nodes_ratio{0.0};
    double elapsed_ratio{0.0};
};

/*
{
  "責務": { "relabel_plan_mode_name": "候補モードの JSON 用の名前を返す（#205）" },
  "引数": { "mode": "名前を返す候補モード" },
  "戻り値": { "string": "full_legal・top_k・played_plus_top_k・top_k_plus_random_negatives・hard_negative_probe のいずれか" }
}
*/
[[nodiscard]] std::string relabel_plan_mode_name(RelabelPlanMode mode);

/*
{
  "責務": { "relabel_plan_status_name": "計画の状態の JSON 用の名前を返す（#205）" },
  "引数": { "status": "名前を返す計画の状態" },
  "戻り値": { "string": "complete・partial・over_budget のいずれか" }
}
*/
[[nodiscard]] std::string relabel_plan_status_name(RelabelPlanStatus status);

/*
{
  "責務": { "choose_relabel_plan_mode": "合法手の数と上限から候補モードを自動で選ぶ（#205）" },
  "処理": [
    "合法手の数が full_legal_cap 以下なら FullLegal を選ぶ",
    "超える時は、上位 k 手と負例を評価する TopKPlusRandomNegatives を選ぶ",
    "負例の枠が 0 の時は TopK を選ぶ"
  ],
  "引数": {
    "legal_move_count": "合法手の数",
    "full_legal_cap": "全合法手を評価してよい上限",
    "negative_count": "負例の枠の数"
  },
  "戻り値": { "RelabelPlanMode": "選んだ候補モード" },
  "副作用": "なし"
}
*/
[[nodiscard]] RelabelPlanMode choose_relabel_plan_mode(
    std::size_t legal_move_count,
    std::size_t full_legal_cap,
    std::size_t negative_count);

/*
{
  "責務": { "plan_relabel_position": "1局面の評価計画を決める純粋関数（#205）" },
  "処理": [
    "盤面サイズと合法手の数を検査する。盤面サイズは 6・8・10 のみ受理する",
    "候補モードを選び、評価する手の数と engine の呼び出し回数を見込む。候補数が合法手数に届くなら FullLegal にする（候補選択の Full 判定と揃える）",
    "達成できる教師レベルを決める。exact の対象で exact が有効なら T0、engine が2つ以上なら T2、1つなら T3",
    "要求レベルを達成できない時は Partial とし、利用できるレベルを achievable_level にする",
    "上限（engine 数・nodes・full-legal の合法手数・exact ノード）を超えたら OverBudget と超過した上限名を返す",
    "同じ入力からは同じ計画を作る（乱数を使わない）"
  ],
  "引数": { "request": "計画の入力" },
  "戻り値": { "RelabelPlan": "計画。予算超過の時も計画を返し、status で判別する" },
  "エラー": {
    "invalid_argument": "盤面サイズが 6・8・10 以外、合法手の数が盤面の升目を超える、engine 数が 0、要求レベルが不明"
  },
  "副作用": "なし",
  "補足": ["Complete と Partial は実行してよい。OverBudget は実行してはならない"]
}
*/
[[nodiscard]] RelabelPlan plan_relabel_position(const RelabelPlanRequest& request);

/*
{
  "責務": { "relabel_plan_to_json": "計画を決定的な JSON 1行にする（#205）" },
  "引数": { "plan": "書き出す計画" },
  "戻り値": { "string": "キーの順を固定した JSON 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string relabel_plan_to_json(const RelabelPlan& plan);

/*
{
  "責務": { "compare_plan_to_actual": "計画の見込みと実際の消費量を比べる（#205）" },
  "引数": {
    "plan": "実行した計画",
    "actual_engine_calls": "実際に呼んだ engine の回数",
    "actual_nodes": "実際に使った nodes",
    "actual_elapsed_ms": "実際に使った経過時間（ミリ秒）",
    "actual_exact_nodes": "実際に使った exact の nodes"
  },
  "戻り値": { "RelabelCostTelemetry": "見込みと実績の比較" },
  "副作用": "なし"
}
*/
[[nodiscard]] RelabelCostTelemetry compare_plan_to_actual(
    const RelabelPlan& plan,
    std::uint64_t actual_engine_calls,
    std::uint64_t actual_nodes,
    std::uint64_t actual_elapsed_ms,
    std::uint64_t actual_exact_nodes);

/*
{
  "責務": { "add_cost_telemetry": "局面ごとの比較を run 全体の合計へ足す（#205）" },
  "処理": [
    "見込みと実績の各項目を足し、nodes_ratio と elapsed_ratio を合計から計算し直す",
    "見込みの合計が 0 の時の比率は 0"
  ],
  "引数": {
    "total": "足し込み先の合計",
    "part": "足す1局面ぶんの比較"
  },
  "戻り値": { "RelabelCostTelemetry": "足した後の合計" },
  "副作用": "なし"
}
*/
[[nodiscard]] RelabelCostTelemetry add_cost_telemetry(
    const RelabelCostTelemetry& total,
    const RelabelCostTelemetry& part);

}  // namespace kadoka::othello
