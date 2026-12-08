#include <stdexcept>
#include <string>

#include "kadoka_othello/relabel_planner.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 既定の入力を作る。盤面サイズと合法手数だけ呼び出し側が変える
RelabelPlanRequest base_request(std::size_t board_size, std::size_t legal) {
    RelabelPlanRequest request;
    request.position_id = "01ARZ3NDEKTSV4RRFFQ69G5FAY@12";
    request.board_size = board_size;
    request.legal_move_count = legal;
    request.engine_count = 2;
    request.top_k = 6;
    request.negative_count = 3;
    request.requested_level = TeacherQuality::T0Exact;
    request.seed = 7;
    request.limits.max_nodes = 100000;
    request.limits.max_engines = 4;
    request.limits.full_legal_cap = 12;
    request.limits.exact_nodes = 4000;
    request.nodes_per_engine_call = 1000;
    request.exact_nodes_estimate = 2000;
    return request;
}

// 合法手の数と上限から候補モードを自動で選ぶ
void test_auto_mode_follows_full_legal_cap() {
    KADOKA_REQUIRE(choose_relabel_plan_mode(10, 12, 3) == RelabelPlanMode::FullLegal);
    KADOKA_REQUIRE(choose_relabel_plan_mode(12, 12, 3) == RelabelPlanMode::FullLegal);
    KADOKA_REQUIRE(choose_relabel_plan_mode(30, 12, 3) ==
                   RelabelPlanMode::TopKPlusRandomNegatives);
    KADOKA_REQUIRE(choose_relabel_plan_mode(30, 12, 0) == RelabelPlanMode::TopK);
}

// 6・8・10 の盤面を同じ関数で扱い、他の盤面サイズは拒否する
void test_three_board_sizes_share_the_planner() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const RelabelPlan plan = plan_relabel_position(base_request(size, 5));
        KADOKA_REQUIRE(plan.mode == RelabelPlanMode::FullLegal);
        KADOKA_REQUIRE(plan.candidate_count == 5);
    }
    bool rejected = false;
    try {
        static_cast<void>(plan_relabel_position(base_request(7, 5)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// exact の対象で有効なら T0 を達成でき、完全なラベルになる
void test_exact_candidate_meets_t0() {
    RelabelPlanRequest request = base_request(8, 5);
    request.exact_candidate = true;
    const RelabelPlan plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::Complete);
    KADOKA_REQUIRE(plan.achievable_level == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(plan.usable_level == TeacherQuality::T0Exact);
    KADOKA_REQUIRE(plan.estimated_exact_nodes == 2000);
}

// exact が無効または対象外の時、T0 を要求すると partial になり、使えるレベルを返す
void test_missing_exact_gives_partial_with_usable_level() {
    RelabelPlanRequest request = base_request(8, 5);
    request.exact_candidate = false;
    RelabelPlan plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::Partial);
    KADOKA_REQUIRE(plan.achievable_level == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(plan.usable_level == TeacherQuality::T2StrongEnsemble);
    KADOKA_REQUIRE(plan.estimated_exact_nodes == 0);

    request.exact_candidate = true;
    request.enable_exact = false;
    KADOKA_REQUIRE(plan_relabel_position(request).status == RelabelPlanStatus::Partial);

    // engine が1つだけなら達成できるのは T3 まで
    request = base_request(8, 5);
    request.exact_candidate = false;
    request.engine_count = 1;
    request.requested_level = TeacherQuality::T2StrongEnsemble;
    plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::Partial);
    KADOKA_REQUIRE(plan.usable_level == TeacherQuality::T3SingleEngine);
}

// engine 数・nodes・exact ノードの上限を超える計画は OverBudget と超過名を返す
void test_budget_overrun_is_reported() {
    RelabelPlanRequest request = base_request(8, 5);
    request.limits.max_engines = 1;
    RelabelPlan plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::OverBudget);
    KADOKA_REQUIRE(plan.overrun == "max_engines");

    request = base_request(8, 5);
    request.limits.max_nodes = 1500;
    plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::OverBudget);
    KADOKA_REQUIRE(plan.overrun == "max_nodes");

    request = base_request(8, 5);
    request.exact_candidate = true;
    request.exact_nodes_estimate = 5000;
    plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::OverBudget);
    KADOKA_REQUIRE(plan.overrun == "exact_nodes");
}

// 候補数は候補モードごとの見込みどおりになり、合法手数を超えない
void test_candidate_counts_per_mode() {
    const RelabelPlan sampled = plan_relabel_position(base_request(8, 30));
    KADOKA_REQUIRE(sampled.mode == RelabelPlanMode::TopKPlusRandomNegatives);
    KADOKA_REQUIRE(sampled.candidate_count == 9);

    const RelabelPlan small = plan_relabel_position(base_request(6, 4));
    KADOKA_REQUIRE(small.candidate_count == 4);
}

/*
{
  "責務": { "test_negative_plan_becomes_full_when_it_covers_all_moves": "負例つきの候補数が合法手数に届く時は FullLegal になり、届かない時は負例つきのままになることを確かめる（#205）" },
  "処理": ["合法手 12、上限 2、上位 2 の時、負例 10 は全手（Full）、負例 9 は候補 11 の負例つきになることを検査する"]
}
*/
void test_negative_plan_becomes_full_when_it_covers_all_moves() {
    RelabelPlanRequest covering = base_request(8, 12);
    covering.limits.full_legal_cap = 2;
    covering.top_k = 2;
    covering.negative_count = 10;
    const RelabelPlan full = plan_relabel_position(covering);
    KADOKA_REQUIRE(full.mode == RelabelPlanMode::FullLegal);
    KADOKA_REQUIRE(full.candidate_count == 12);

    RelabelPlanRequest partial = covering;
    partial.negative_count = 9;
    const RelabelPlan sampled = plan_relabel_position(partial);
    KADOKA_REQUIRE(sampled.mode == RelabelPlanMode::TopKPlusRandomNegatives);
    KADOKA_REQUIRE(sampled.candidate_count == 11);
}

// 同じ入力からは同じ計画と JSON を作り、seed が違えば識別子が変わる
void test_plan_is_deterministic() {
    const RelabelPlanRequest request = base_request(10, 40);
    const std::string first = relabel_plan_to_json(plan_relabel_position(request));
    const std::string second = relabel_plan_to_json(plan_relabel_position(request));
    KADOKA_REQUIRE(first == second);

    RelabelPlanRequest other = request;
    other.seed = 8;
    KADOKA_REQUIRE(plan_relabel_position(other).work_id !=
                   plan_relabel_position(request).work_id);
    KADOKA_REQUIRE(!plan_relabel_position(request).work_id.empty());
}

// JSON には状態・モード・上限名が含まれる
void test_plan_json_contains_status_and_mode() {
    RelabelPlanRequest request = base_request(8, 5);
    request.limits.max_engines = 1;
    const std::string json = relabel_plan_to_json(plan_relabel_position(request));
    KADOKA_REQUIRE(json.find("\"status\":\"over_budget\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"mode\":\"full_legal\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"overrun\":\"max_engines\"") != std::string::npos);
}

// 見込みと実績の差を比で表す。見込みが 0 なら比は 0
void test_telemetry_compares_estimate_and_actual() {
    const RelabelPlan plan = plan_relabel_position(base_request(8, 5));
    const RelabelCostTelemetry telemetry = compare_plan_to_actual(plan, 2, 1000, 500, 0);
    KADOKA_REQUIRE(telemetry.estimated_engine_calls == 2);
    KADOKA_REQUIRE(telemetry.actual_engine_calls == 2);
    KADOKA_REQUIRE(telemetry.estimated_nodes == 2000);
    KADOKA_REQUIRE(telemetry.nodes_ratio == 0.5);
    // 経過時間は見込み（engine 数 × 1 回の時間）と実績を比べる
    KADOKA_REQUIRE(telemetry.estimated_elapsed_ms == 2000);
    KADOKA_REQUIRE(telemetry.actual_elapsed_ms == 500);
    KADOKA_REQUIRE(telemetry.elapsed_ratio == 0.25);

    RelabelPlan empty = plan;
    empty.estimated_nodes = 0;
    empty.estimated_elapsed_ms = 0;
    const RelabelCostTelemetry zero = compare_plan_to_actual(empty, 0, 5, 7, 0);
    KADOKA_REQUIRE(zero.nodes_ratio == 0.0);
    KADOKA_REQUIRE(zero.elapsed_ratio == 0.0);
}

// 経過時間の見込みが max_elapsed_ms を超える計画は OverBudget にする
void test_elapsed_overrun_is_reported() {
    RelabelPlanRequest request = base_request(8, 5);
    request.elapsed_ms_per_engine_call = 200;
    request.limits.max_elapsed_ms = 500;
    RelabelPlan plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.estimated_elapsed_ms == 400);
    KADOKA_REQUIRE(plan.status != RelabelPlanStatus::OverBudget);

    request.elapsed_ms_per_engine_call = 300;
    request.engine_count = 2;
    plan = plan_relabel_position(request);
    KADOKA_REQUIRE(plan.estimated_elapsed_ms == 600);
    KADOKA_REQUIRE(plan.status == RelabelPlanStatus::OverBudget);
    KADOKA_REQUIRE(plan.overrun == "max_elapsed_ms");
    KADOKA_REQUIRE(relabel_plan_to_json(plan).find("\"estimated_elapsed_ms\":600") !=
                   std::string::npos);
}

// 局面ごとの比較を合計へ足すと、比は合計の見込みと実績から計算し直される
void test_cost_telemetry_adds_up() {
    const RelabelPlan plan = plan_relabel_position(base_request(8, 5));
    const RelabelCostTelemetry first = compare_plan_to_actual(plan, 2, 1000, 500, 0);
    const RelabelCostTelemetry second = compare_plan_to_actual(plan, 2, 3000, 1500, 0);
    RelabelCostTelemetry total;
    total = add_cost_telemetry(total, first);
    total = add_cost_telemetry(total, second);
    KADOKA_REQUIRE(total.estimated_nodes == 4000);
    KADOKA_REQUIRE(total.actual_nodes == 4000);
    KADOKA_REQUIRE(total.nodes_ratio == 1.0);
    KADOKA_REQUIRE(total.estimated_elapsed_ms == 4000);
    KADOKA_REQUIRE(total.actual_elapsed_ms == 2000);
    KADOKA_REQUIRE(total.elapsed_ratio == 0.5);
    KADOKA_REQUIRE(add_cost_telemetry(RelabelCostTelemetry{}, RelabelCostTelemetry{}).nodes_ratio == 0.0);
}

// 合法手の数が盤面の升目を超える入力は拒否する
void test_invalid_inputs_are_rejected() {
    bool rejected = false;
    try {
        static_cast<void>(plan_relabel_position(base_request(6, 37)));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    RelabelPlanRequest no_engine = base_request(8, 5);
    no_engine.engine_count = 0;
    try {
        static_cast<void>(plan_relabel_position(no_engine));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    test_auto_mode_follows_full_legal_cap();
    test_three_board_sizes_share_the_planner();
    test_exact_candidate_meets_t0();
    test_missing_exact_gives_partial_with_usable_level();
    test_budget_overrun_is_reported();
    test_elapsed_overrun_is_reported();
    test_cost_telemetry_adds_up();
    test_candidate_counts_per_mode();
    test_negative_plan_becomes_full_when_it_covers_all_moves();
    test_plan_is_deterministic();
    test_plan_json_contains_status_and_mode();
    test_telemetry_compares_estimate_and_actual();
    test_invalid_inputs_are_rejected();
    return 0;
}
