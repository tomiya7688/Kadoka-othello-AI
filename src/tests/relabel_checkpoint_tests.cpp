#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/relabel_checkpoint.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "expect_invalid": "関数が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "投げることを期待する処理" },
  "処理": ["処理を実行し、std::invalid_argument が投げられたら成功、投げられなければ失敗にする"],
  "副作用": "テストの成否を記録する"
}
*/
template <typename Action>
void expect_invalid(Action action, const char* expression, const char* file, int line) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    ::kadoka::othello::test::require(thrown, expression, file, line);
}

#define EXPECT_INVALID(expression) expect_invalid([&]() { static_cast<void>(expression); }, #expression, __FILE__, __LINE__)

/*
{
  "責務": { "item": "テスト用の work item を作る" },
  "引数": {
    "family_id": "正準 family_id",
    "engine_id": "エンジン識別子",
    "kind": "作業の種類"
  },
  "戻り値": { "WorkItem": "テスト用の work item" }
}
*/
WorkItem item(std::uint64_t family_id, const char* engine_id, WorkKind kind = WorkKind::Engine) {
    WorkItem value;
    value.family_id = family_id;
    value.engine_id = engine_id;
    value.kind = kind;
    return value;
}

/*
{
  "責務": { "test_same_key_for_same_work_item": "同じ family・エンジン・種類からは同じ work item key ができ、違う入力では違う key になることを確かめる" },
  "処理": [
    "同じ入力を2回作ると key が一致する",
    "family_id・engine_id・kind のどれかが違えば key が違う",
    "10進数の family_id がそのまま key に入る"
  ]
}
*/
void test_same_key_for_same_work_item() {
    const std::string first = work_item_key(item(12345, "engine-a"));
    KADOKA_REQUIRE(first == work_item_key(item(12345, "engine-a")));
    KADOKA_REQUIRE(first == "12345/engine-a/engine");
    KADOKA_REQUIRE(first != work_item_key(item(12346, "engine-a")));
    KADOKA_REQUIRE(first != work_item_key(item(12345, "engine-b")));
    KADOKA_REQUIRE(first != work_item_key(item(12345, "engine-a", WorkKind::Exact)));
    KADOKA_REQUIRE(work_item_key(item(0, "exact-solver", WorkKind::Exact)) == "0/exact-solver/exact");
}

/*
{
  "責務": { "test_invalid_engine_id_is_rejected": "key の区切りや制御文字を含む engine_id、空の engine_id を拒否することを確かめる" },
  "処理": ["空・'/' を含む・制御文字を含む・129文字の engine_id が拒否される"]
}
*/
void test_invalid_engine_id_is_rejected() {
    EXPECT_INVALID(work_item_key(item(1, "")));
    EXPECT_INVALID(work_item_key(item(1, "a/b")));
    EXPECT_INVALID(work_item_key(item(1, "a\nb")));
    EXPECT_INVALID(work_item_key(item(1, std::string(129, 'x').c_str())));
}

/*
{
  "責務": { "test_checkpoint_json_round_trip": "checkpoint を JSON にして読み戻すと内容が一致し、大きい整数も失わないことを確かめる" },
  "処理": [
    "大きい nodes・family_id を含む checkpoint を書き出し、読み戻す",
    "読み戻した checkpoint の完了済み件数・key・消費量が一致する",
    "書き出しの format が kadoka.relabel_checkpoint.v2 である"
  ]
}
*/
void test_checkpoint_json_round_trip() {
    const std::uint64_t huge = std::numeric_limits<std::uint64_t>::max();
    RelabelCheckpoint checkpoint;
    checkpoint.run_id = "run-2026-01";
    checkpoint = record_completed_work_item(checkpoint, "run-2026-01", item(huge, "engine-a"), WorkItemUsage{huge, 7}, "{\"result\":1}");
    checkpoint = record_completed_work_item(checkpoint, "run-2026-01", item(3, "exact", WorkKind::Exact), WorkItemUsage{900, 1}, "{\"result\":1}");

    const std::string json = relabel_checkpoint_to_json(checkpoint);
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.relabel_checkpoint.v2\"") != std::string::npos);
    const RelabelCheckpoint parsed = relabel_checkpoint_from_json(json);

    KADOKA_REQUIRE(parsed.run_id == "run-2026-01");
    KADOKA_REQUIRE(parsed.completed.size() == 2);
    KADOKA_REQUIRE(work_item_key(parsed.completed[0].item) == work_item_key(checkpoint.completed[0].item));
    KADOKA_REQUIRE(work_item_key(parsed.completed[1].item) == work_item_key(checkpoint.completed[1].item));
    KADOKA_REQUIRE(parsed.completed[0].usage.nodes == huge);
    KADOKA_REQUIRE(parsed.completed[0].usage.elapsed_ms == 7);
    KADOKA_REQUIRE(parsed.completed[1].item.kind == WorkKind::Exact);
    KADOKA_REQUIRE(relabel_checkpoint_to_json(parsed) == json);
}

/*
{
  "責務": { "test_completed_work_item_is_skipped_without_double_counting": "完了済みの work item は再実行されず、消費量が二重計上されないことを確かめる" },
  "処理": [
    "A を完了として記録し（nodes 10・1ms）、A と B を計画する",
    "A は skipped、B は pending になる",
    "carried_usage は A の分（10）だけで、二重に数えない",
    "B を記録した後に再計画すると、carried_usage は A と B の合計になり、A は再び skipped になる"
  ]
}
*/
void test_completed_work_item_is_skipped_without_double_counting() {
    RelabelCheckpoint checkpoint;
    checkpoint.run_id = "run-a";
    const WorkItem a = item(1, "engine-a");
    const WorkItem b = item(2, "engine-a");
    checkpoint = record_completed_work_item(checkpoint, "run-a", a, WorkItemUsage{10, 1}, "{\"result\":1}");

    const ResumePlan plan = plan_resume(checkpoint, "run-a", {a, b});
    KADOKA_REQUIRE(plan.skipped.size() == 1);
    KADOKA_REQUIRE(work_item_key(plan.skipped[0]) == work_item_key(a));
    KADOKA_REQUIRE(plan.pending.size() == 1);
    KADOKA_REQUIRE(work_item_key(plan.pending[0]) == work_item_key(b));
    KADOKA_REQUIRE(plan.carried_usage.nodes == 10);
    KADOKA_REQUIRE(plan.carried_usage.elapsed_ms == 1);
    KADOKA_REQUIRE(plan.carried_usage.engine_ids.size() == 1);

    checkpoint = record_completed_work_item(checkpoint, "run-a", b, WorkItemUsage{5, 2}, "{\"result\":1}");
    const ResumePlan again = plan_resume(checkpoint, "run-a", {a, b});
    KADOKA_REQUIRE(again.pending.empty());
    KADOKA_REQUIRE(again.skipped.size() == 2);
    KADOKA_REQUIRE(again.carried_usage.nodes == 15);
    KADOKA_REQUIRE(again.carried_usage.elapsed_ms == 3);
}

/*
{
  "責務": { "test_same_work_item_cannot_be_recorded_twice": "同じ work item を2回記録すると拒否し、消費量の二重計上を防ぐことを確かめる" },
  "処理": ["同じ key を2回 record すると invalid_argument になる"]
}
*/
void test_same_work_item_cannot_be_recorded_twice() {
    RelabelCheckpoint checkpoint;
    checkpoint.run_id = "run-b";
    const WorkItem a = item(9, "engine-a");
    checkpoint = record_completed_work_item(checkpoint, "run-b", a, WorkItemUsage{1, 1}, "{\"result\":1}");
    EXPECT_INVALID(record_completed_work_item(checkpoint, "run-b", a, WorkItemUsage{1, 1}, "{\"result\":1}"));
}

/*
{
  "責務": { "test_resume_rejects_other_run_and_duplicate_plan": "別の run の checkpoint と、計画内の重複を拒否することを確かめる" },
  "処理": [
    "run_id が違う checkpoint で再開すると拒否する",
    "計画に同じ work item が2件あると拒否する"
  ]
}
*/
void test_resume_rejects_other_run_and_duplicate_plan() {
    RelabelCheckpoint checkpoint;
    checkpoint.run_id = "run-c";
    EXPECT_INVALID(plan_resume(checkpoint, "run-d", {item(1, "engine-a")}));
    EXPECT_INVALID(plan_resume(checkpoint, "run-c", {item(1, "engine-a"), item(1, "engine-a")}));
}

/*
{
  "責務": { "test_budget_limits_are_checked_per_scope": "nodes・時間・エンジン数・exact の各上限の超過を、理由付きで判定することを確かめる" },
  "処理": [
    "上限内の使用量は Allowed",
    "nodes が超えると NodesExceeded、elapsed が超えると ElapsedExceeded",
    "異なるエンジンが上限を超えると EnginesExceeded",
    "exact のノードが上限を超えると ExactNodesExceeded",
    "判定の理由名が固定文字列になる"
  ]
}
*/
void test_budget_limits_are_checked_per_scope() {
    WorkBudgetLimits limits;
    limits.max_nodes = 100;
    limits.max_elapsed_ms = 50;
    limits.max_engines = 2;
    limits.exact_nodes = 20;
    limits.full_legal_cap = 10;

    BudgetUsage usage;
    usage.nodes = 100;
    usage.elapsed_ms = 50;
    KADOKA_REQUIRE(check_budget_usage(limits, usage) == BudgetVerdict::Allowed);

    usage.nodes = 101;
    KADOKA_REQUIRE(check_budget_usage(limits, usage) == BudgetVerdict::NodesExceeded);
    KADOKA_REQUIRE(budget_verdict_name(check_budget_usage(limits, usage)) == "nodes_exceeded");

    usage.nodes = 10;
    usage.elapsed_ms = 51;
    KADOKA_REQUIRE(check_budget_usage(limits, usage) == BudgetVerdict::ElapsedExceeded);

    usage.elapsed_ms = 1;
    usage = charge_work_item(usage, item(1, "a"), WorkItemUsage{0, 0});
    usage = charge_work_item(usage, item(1, "b"), WorkItemUsage{0, 0});
    KADOKA_REQUIRE(check_budget_usage(limits, usage) == BudgetVerdict::Allowed);
    usage = charge_work_item(usage, item(1, "c"), WorkItemUsage{0, 0});
    KADOKA_REQUIRE(check_budget_usage(limits, usage) == BudgetVerdict::EnginesExceeded);

    BudgetUsage exact_usage;
    exact_usage = charge_work_item(exact_usage, item(1, "exact", WorkKind::Exact), WorkItemUsage{21, 0});
    KADOKA_REQUIRE(exact_usage.exact_nodes == 21);
    KADOKA_REQUIRE(exact_usage.engine_ids.empty());
    KADOKA_REQUIRE(check_budget_usage(limits, exact_usage) == BudgetVerdict::ExactNodesExceeded);
}

/*
{
  "責務": { "test_full_legal_cap_is_checked_per_position_and_run": "full-legal の合法手数上限と、run 単位の局面数上限を確かめる" },
  "処理": [
    "合法手数が position の上限以下で、run の残りがあれば Allowed",
    "合法手数が上限を超えると FullLegalCapExceeded",
    "run の full_legal_uses が上限に達していれば FullLegalCapExceeded"
  ]
}
*/
void test_full_legal_cap_is_checked_per_position_and_run() {
    WorkBudgetLimits position;
    position.full_legal_cap = 32;
    WorkBudgetLimits run;
    run.full_legal_cap = 2;

    BudgetUsage usage;
    KADOKA_REQUIRE(check_full_legal_admission(position, run, usage, 32) == BudgetVerdict::Allowed);
    KADOKA_REQUIRE(check_full_legal_admission(position, run, usage, 33) == BudgetVerdict::FullLegalCapExceeded);

    usage.full_legal_uses = 2;
    KADOKA_REQUIRE(check_full_legal_admission(position, run, usage, 10) == BudgetVerdict::FullLegalCapExceeded);
}

/*
{
  "責務": { "test_invalid_budget_limits_are_rejected": "0 の上限と exact_nodes > max_nodes を拒否し、安全側の既定値は受け付けることを確かめる" },
  "処理": [
    "既定値は有効",
    "どれか1つでも0なら拒否する",
    "exact_nodes が max_nodes を超えたら拒否する"
  ]
}
*/
void test_invalid_budget_limits_are_rejected() {
    WorkBudgetLimits defaults;
    validate_work_budget_limits(defaults);
    WorkBudgetLimits zero_nodes;
    zero_nodes.max_nodes = 0;
    EXPECT_INVALID(validate_work_budget_limits(zero_nodes));
    WorkBudgetLimits exact_over;
    exact_over.exact_nodes = exact_over.max_nodes + 1;
    EXPECT_INVALID(validate_work_budget_limits(exact_over));
    BudgetUsage usage;
    EXPECT_INVALID(check_budget_usage(zero_nodes, usage));
}

/*
{
  "責務": { "test_old_or_broken_checkpoint_is_rejected": "旧形式・未知の format・壊れた数値・重複・不正な kind の checkpoint を拒否することを確かめる" },
  "処理": [
    "format が無い（旧形式）・別の版の format を拒否する",
    "10進数の先頭に0がある値、数字以外を含む値、uint64 を超える値を拒否する",
    "kind が exact・engine 以外、completed に同じ work item が2件ある時を拒否する",
    "JSON の末尾に余分な文字がある時を拒否する"
  ]
}
*/
void test_old_or_broken_checkpoint_is_rejected() {
    const std::string row =
        "{\"family_id\":\"1\",\"engine_id\":\"a\",\"kind\":\"engine\",\"nodes\":\"5\",\"elapsed_ms\":\"1\",\"result\":\"{}\"}";
    const std::string ok = "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[" + row + "]}";
    KADOKA_REQUIRE(relabel_checkpoint_from_json(ok).completed.size() == 1);

    // v1（結果を持たない旧形式）は読み替えず拒否する
    const std::string v1 = "{\"format\":\"kadoka.relabel_checkpoint.v1\",\"run_id\":\"r\",\"completed\":[]}";
    EXPECT_INVALID(relabel_checkpoint_from_json(v1));
    // 結果の無い行は拒否する
    EXPECT_INVALID(relabel_checkpoint_from_json(
        "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[{\"family_id\":\"1\",\"engine_id\":\"a\",\"kind\":\"engine\",\"nodes\":\"5\",\"elapsed_ms\":\"1\"}]}"));

    EXPECT_INVALID(relabel_checkpoint_from_json("{\"run_id\":\"r\",\"completed\":[]}"));
    EXPECT_INVALID(relabel_checkpoint_from_json(
        "{\"format\":\"kadoka.relabel_checkpoint.v0\",\"run_id\":\"r\",\"completed\":[]}"));

    const std::string leading_zero = "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[" +
        std::string("{\"family_id\":\"01\",\"engine_id\":\"a\",\"kind\":\"engine\",\"nodes\":\"5\",\"elapsed_ms\":\"1\"}") +
        "]}";
    EXPECT_INVALID(relabel_checkpoint_from_json(leading_zero));

    const std::string overflow = "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[" +
        std::string("{\"family_id\":\"1\",\"engine_id\":\"a\",\"kind\":\"engine\",\"nodes\":\"18446744073709551616\",\"elapsed_ms\":\"1\"}") +
        "]}";
    EXPECT_INVALID(relabel_checkpoint_from_json(overflow));

    const std::string bad_kind = "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[" +
        std::string("{\"family_id\":\"1\",\"engine_id\":\"a\",\"kind\":\"other\",\"nodes\":\"5\",\"elapsed_ms\":\"1\"}") +
        "]}";
    EXPECT_INVALID(relabel_checkpoint_from_json(bad_kind));

    const std::string duplicate = "{\"format\":\"kadoka.relabel_checkpoint.v2\",\"run_id\":\"r\",\"completed\":[" +
        row + "," + row + "]}";
    EXPECT_INVALID(relabel_checkpoint_from_json(duplicate));

    EXPECT_INVALID(relabel_checkpoint_from_json(ok + " x"));
}

/*
{
  "責務": { "test_work_item_result_is_required_and_round_trips": "完了の結果は必須で、JSON オブジェクトでなければ拒否し、JSON に書いて読み戻しても一致することを確かめる" },
  "処理": [
    "結果が空の記録は拒否する",
    "結果が JSON として不正、または配列の時は拒否する",
    "結果を持つ記録は JSON に書いて読み戻すと、結果の文字列が一致する"
  ]
}
*/
void test_work_item_result_is_required_and_round_trips() {
    RelabelCheckpoint empty;
    empty.run_id = "run-r";
    EXPECT_INVALID(record_completed_work_item(empty, "run-r", item(1, "engine-a"), WorkItemUsage{1, 1}, ""));
    EXPECT_INVALID(record_completed_work_item(empty, "run-r", item(1, "engine-a"), WorkItemUsage{1, 1}, "{broken"));
    EXPECT_INVALID(record_completed_work_item(empty, "run-r", item(1, "engine-a"), WorkItemUsage{1, 1}, "[1]"));

    const std::string result = "{\"model_id\":\"engine-a\",\"x\":\"a\\\"b\"}";
    RelabelCheckpoint checkpoint = record_completed_work_item(empty, "run-r", item(1, "engine-a"), WorkItemUsage{1, 1}, result);
    const RelabelCheckpoint parsed = relabel_checkpoint_from_json(relabel_checkpoint_to_json(checkpoint));
    KADOKA_REQUIRE(parsed.completed.size() == 1);
    KADOKA_REQUIRE(parsed.completed[0].result_json == result);
}

}  // namespace

int main() {
    test_same_key_for_same_work_item();
    test_invalid_engine_id_is_rejected();
    test_checkpoint_json_round_trip();
    test_completed_work_item_is_skipped_without_double_counting();
    test_same_work_item_cannot_be_recorded_twice();
    test_resume_rejects_other_run_and_duplicate_plan();
    test_budget_limits_are_checked_per_scope();
    test_full_legal_cap_is_checked_per_position_and_run();
    test_invalid_budget_limits_are_rejected();
    test_old_or_broken_checkpoint_is_rejected();
    test_work_item_result_is_required_and_round_trips();
    return 0;
}
