#include "kadoka_othello/relabel_planner.hpp"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace kadoka::othello {

namespace {

// 教師レベルを JSON 用の T0〜T4 の文字列にする
std::string level_text(TeacherQuality level) {
    switch (level) {
        case TeacherQuality::T0Exact:
            return "T0";
        case TeacherQuality::T1StrongDeterministic:
            return "T1";
        case TeacherQuality::T2StrongEnsemble:
            return "T2";
        case TeacherQuality::T3SingleEngine:
            return "T3";
        case TeacherQuality::T4OutcomeOnly:
            return "T4";
    }
    throw std::invalid_argument("unknown teacher quality");
}

// 盤面サイズの検査。対象は 6・8・10 のみ
void require_supported_board(std::size_t board_size) {
    if (board_size != 6 && board_size != 8 && board_size != 10) {
        throw std::invalid_argument("relabel plan supports only board sizes 6, 8 and 10");
    }
}

// 候補の数を、候補モードごとの見込みで決める
std::size_t candidate_count_for(const RelabelPlanRequest& request,
                                RelabelPlanMode mode) {
    const std::size_t legal = request.legal_move_count;
    std::size_t wanted = 0;
    switch (mode) {
        case RelabelPlanMode::FullLegal:
            return legal;
        case RelabelPlanMode::TopK:
            wanted = request.top_k;
            break;
        case RelabelPlanMode::PlayedPlusTopK:
            wanted = request.top_k + 1;
            break;
        case RelabelPlanMode::TopKPlusRandomNegatives:
        case RelabelPlanMode::HardNegativeProbe:
            wanted = request.top_k + request.negative_count;
            break;
    }
    return std::min(wanted, legal);
}

// 達成できる教師レベル。exact の対象で有効なら T0、engine が2つ以上なら T2、1つなら T3
TeacherQuality achievable_level_for(const RelabelPlanRequest& request) {
    if (request.exact_candidate && request.enable_exact) {
        return TeacherQuality::T0Exact;
    }
    return request.engine_count >= 2 ? TeacherQuality::T2StrongEnsemble
                                     : TeacherQuality::T3SingleEngine;
}

/*
{
  "責務": { "ratio_or_zero": "実績と見込みの比を求める。見込みが 0 の時は 0 にする（#205）" },
  "引数": {
    "actual": "実績",
    "estimated": "見込み"
  },
  "戻り値": { "double": "実績 ÷ 見込み。見込みが 0 なら 0" },
  "副作用": "なし"
}
*/
double ratio_or_zero(std::uint64_t actual, std::uint64_t estimated) {
    return estimated == 0
        ? 0.0
        : static_cast<double>(actual) / static_cast<double>(estimated);
}

// JSON の文字列用に、引用符と円記号を逃がす
std::string json_escape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

}  // namespace

std::string relabel_plan_mode_name(RelabelPlanMode mode) {
    switch (mode) {
        case RelabelPlanMode::FullLegal:
            return "full_legal";
        case RelabelPlanMode::TopK:
            return "top_k";
        case RelabelPlanMode::PlayedPlusTopK:
            return "played_plus_top_k";
        case RelabelPlanMode::TopKPlusRandomNegatives:
            return "top_k_plus_random_negatives";
        case RelabelPlanMode::HardNegativeProbe:
            return "hard_negative_probe";
    }
    throw std::invalid_argument("unknown relabel plan mode");
}

std::string relabel_plan_status_name(RelabelPlanStatus status) {
    switch (status) {
        case RelabelPlanStatus::Complete:
            return "complete";
        case RelabelPlanStatus::Partial:
            return "partial";
        case RelabelPlanStatus::OverBudget:
            return "over_budget";
    }
    throw std::invalid_argument("unknown relabel plan status");
}

RelabelPlanMode choose_relabel_plan_mode(std::size_t legal_move_count,
                                         std::size_t full_legal_cap,
                                         std::size_t negative_count) {
    if (legal_move_count <= full_legal_cap) {
        return RelabelPlanMode::FullLegal;
    }
    return negative_count > 0 ? RelabelPlanMode::TopKPlusRandomNegatives
                              : RelabelPlanMode::TopK;
}

RelabelPlan plan_relabel_position(const RelabelPlanRequest& request) {
    require_supported_board(request.board_size);
    if (request.legal_move_count > request.board_size * request.board_size) {
        throw std::invalid_argument("legal move count exceeds the number of squares");
    }
    if (request.engine_count == 0) {
        throw std::invalid_argument("relabel plan needs at least one engine");
    }

    RelabelPlan plan;
    plan.mode = choose_relabel_plan_mode(
        request.legal_move_count,
        request.limits.full_legal_cap,
        request.negative_count);
    // 候補数が合法手数に届くなら、全手を評価することになる。候補選択も Full と判定するので、計画も揃える（#205）
    if (plan.mode != RelabelPlanMode::FullLegal &&
        candidate_count_for(request, plan.mode) >= request.legal_move_count) {
        plan.mode = RelabelPlanMode::FullLegal;
    }
    plan.target_level = request.requested_level;
    plan.achievable_level = achievable_level_for(request);
    plan.candidate_count = candidate_count_for(request, plan.mode);

    // engine 1 つにつき 1 局面 1 回の呼び出しを見込む
    plan.estimated_engine_calls = request.engine_count;
    plan.estimated_nodes =
        static_cast<std::uint64_t>(request.engine_count) * request.nodes_per_engine_call;
    // 経過時間も engine 1 回ごとの見込みを足す。exact の時間は見込まない（nodes で測る）
    plan.estimated_elapsed_ms =
        static_cast<std::uint64_t>(request.engine_count) * request.elapsed_ms_per_engine_call;
    plan.estimated_exact_nodes =
        (request.exact_candidate && request.enable_exact) ? request.exact_nodes_estimate : 0;

    // 達成レベルが要求以上（数値が小さい）なら完全。足りなければ partial で、達成できるレベルを使う
    const bool meets_request =
        static_cast<int>(plan.achievable_level) <= static_cast<int>(plan.target_level);
    plan.status = meets_request ? RelabelPlanStatus::Complete : RelabelPlanStatus::Partial;
    plan.usable_level = meets_request ? plan.target_level : plan.achievable_level;

    // 上限の検査。超えた上限の名前を最初の1つだけ記録する
    if (request.engine_count > request.limits.max_engines) {
        plan.overrun = "max_engines";
    } else if (plan.estimated_nodes > request.limits.max_nodes) {
        plan.overrun = "max_nodes";
    } else if (plan.estimated_elapsed_ms > request.limits.max_elapsed_ms) {
        plan.overrun = "max_elapsed_ms";
    } else if (plan.estimated_exact_nodes > request.limits.exact_nodes) {
        plan.overrun = "exact_nodes";
    }
    if (!plan.overrun.empty()) {
        plan.status = RelabelPlanStatus::OverBudget;
    }

    // 中断再開の識別子は局面・候補モード・要求レベル・seed から決まる
    std::ostringstream work;
    work << request.position_id << '|' << relabel_plan_mode_name(plan.mode) << '|'
         << level_text(plan.target_level) << '|' << request.seed;
    plan.work_id = work.str();
    return plan;
}

std::string relabel_plan_to_json(const RelabelPlan& plan) {
    std::ostringstream out;
    out << "{\"work_id\":\"" << json_escape(plan.work_id) << "\""
        << ",\"mode\":\"" << relabel_plan_mode_name(plan.mode) << "\""
        << ",\"status\":\"" << relabel_plan_status_name(plan.status) << "\""
        << ",\"target_level\":\"" << level_text(plan.target_level) << "\""
        << ",\"achievable_level\":\"" << level_text(plan.achievable_level) << "\""
        << ",\"usable_level\":\"" << level_text(plan.usable_level) << "\""
        << ",\"candidate_count\":" << plan.candidate_count
        << ",\"estimated_engine_calls\":" << plan.estimated_engine_calls
        << ",\"estimated_nodes\":" << plan.estimated_nodes
        << ",\"estimated_elapsed_ms\":" << plan.estimated_elapsed_ms
        << ",\"estimated_exact_nodes\":" << plan.estimated_exact_nodes
        << ",\"overrun\":\"" << json_escape(plan.overrun) << "\"}";
    return out.str();
}

RelabelCostTelemetry compare_plan_to_actual(const RelabelPlan& plan,
                                            std::uint64_t actual_engine_calls,
                                            std::uint64_t actual_nodes,
                                            std::uint64_t actual_elapsed_ms,
                                            std::uint64_t actual_exact_nodes) {
    RelabelCostTelemetry telemetry;
    telemetry.estimated_engine_calls = plan.estimated_engine_calls;
    telemetry.actual_engine_calls = actual_engine_calls;
    telemetry.estimated_nodes = plan.estimated_nodes;
    telemetry.actual_nodes = actual_nodes;
    telemetry.estimated_elapsed_ms = plan.estimated_elapsed_ms;
    telemetry.actual_elapsed_ms = actual_elapsed_ms;
    telemetry.estimated_exact_nodes = plan.estimated_exact_nodes;
    telemetry.actual_exact_nodes = actual_exact_nodes;
    telemetry.nodes_ratio = ratio_or_zero(actual_nodes, plan.estimated_nodes);
    telemetry.elapsed_ratio = ratio_or_zero(actual_elapsed_ms, plan.estimated_elapsed_ms);
    return telemetry;
}

RelabelCostTelemetry add_cost_telemetry(const RelabelCostTelemetry& total,
                                        const RelabelCostTelemetry& part) {
    RelabelCostTelemetry sum;
    sum.estimated_engine_calls = total.estimated_engine_calls + part.estimated_engine_calls;
    sum.actual_engine_calls = total.actual_engine_calls + part.actual_engine_calls;
    sum.estimated_nodes = total.estimated_nodes + part.estimated_nodes;
    sum.actual_nodes = total.actual_nodes + part.actual_nodes;
    sum.estimated_elapsed_ms = total.estimated_elapsed_ms + part.estimated_elapsed_ms;
    sum.actual_elapsed_ms = total.actual_elapsed_ms + part.actual_elapsed_ms;
    sum.estimated_exact_nodes = total.estimated_exact_nodes + part.estimated_exact_nodes;
    sum.actual_exact_nodes = total.actual_exact_nodes + part.actual_exact_nodes;
    sum.nodes_ratio = ratio_or_zero(sum.actual_nodes, sum.estimated_nodes);
    sum.elapsed_ratio = ratio_or_zero(sum.actual_elapsed_ms, sum.estimated_elapsed_ms);
    return sum;
}

}  // namespace kadoka::othello
