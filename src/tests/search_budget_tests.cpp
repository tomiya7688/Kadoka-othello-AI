#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

#include "kadoka_othello/search_budget.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

using Clock = SearchDeadline::Clock;

// テスト用の fake clock。基準時刻からの経過ミリ秒で時刻を作る
Clock::time_point at_ms(std::int64_t ms) {
    return Clock::time_point(std::chrono::milliseconds(ms));
}

// 無制限の予算と期限なしの状態を返す
SearchBudget unbounded_budget() {
    return SearchBudget{};
}

// 期限・キャンセルがない状態を返す
SearchDeadline open_deadline() {
    return SearchDeadline{};
}

// 上限・期限・キャンセルが無い時は Complete を返すことを確認する
void test_unbounded_is_complete() {
    KADOKA_REQUIRE(unbounded_budget().is_unbounded());
    const auto status = decide_completion(
        unbounded_budget(), open_deadline(), SearchWorkCounts{1000000, 1000000}, at_ms(0));
    KADOKA_REQUIRE(status == CompletionStatus::Complete);
}

// ノード上限は消費量がちょうど上限に達した時点で NodeLimit になることを確認する
void test_node_limit_boundary() {
    SearchBudget budget;
    budget.max_nodes = 10;
    KADOKA_REQUIRE(!budget.is_unbounded());
    KADOKA_REQUIRE(decide_completion(budget, open_deadline(), {9, 0}, at_ms(0)) == CompletionStatus::Complete);
    KADOKA_REQUIRE(decide_completion(budget, open_deadline(), {10, 0}, at_ms(0)) == CompletionStatus::NodeLimit);
}

// シミュレーション上限は消費量がちょうど上限に達した時点で SimulationLimit になることを確認する
void test_simulation_limit_boundary() {
    SearchBudget budget;
    budget.max_simulations = 5;
    KADOKA_REQUIRE(decide_completion(budget, open_deadline(), {0, 4}, at_ms(0)) == CompletionStatus::Complete);
    KADOKA_REQUIRE(decide_completion(budget, open_deadline(), {0, 5}, at_ms(0)) == CompletionStatus::SimulationLimit);
}

// 上限 0 は作業を一切行わない予算として、消費 0 の時点で到達扱いになることを確認する
void test_zero_budget_is_exhausted_immediately() {
    SearchBudget nodes;
    nodes.max_nodes = 0;
    KADOKA_REQUIRE(decide_completion(nodes, open_deadline(), {}, at_ms(0)) == CompletionStatus::NodeLimit);

    SearchBudget simulations;
    simulations.max_simulations = 0;
    KADOKA_REQUIRE(decide_completion(simulations, open_deadline(), {}, at_ms(0)) == CompletionStatus::SimulationLimit);

    // max_time_ms = 0 は budget 側では判定せず、期限として渡された時にだけ効く
    SearchBudget time_only;
    time_only.max_time_ms = 0;
    KADOKA_REQUIRE(decide_completion(time_only, open_deadline(), {}, at_ms(0)) == CompletionStatus::Complete);
}

// 期限は fake clock の時刻が期限に達した時点で Deadline になることを確認する
void test_deadline_with_fake_clock() {
    SearchDeadline deadline;
    deadline.deadline = at_ms(100);
    KADOKA_REQUIRE(decide_completion(unbounded_budget(), deadline, {}, at_ms(99)) == CompletionStatus::Complete);
    KADOKA_REQUIRE(decide_completion(unbounded_budget(), deadline, {}, at_ms(100)) == CompletionStatus::Deadline);
    KADOKA_REQUIRE(decide_completion(unbounded_budget(), deadline, {}, at_ms(250)) == CompletionStatus::Deadline);
}

// キャンセルは期限切れや上限到達より優先されることを確認する
void test_cancel_has_highest_priority() {
    SearchBudget budget;
    budget.max_nodes = 1;
    SearchDeadline deadline;
    deadline.deadline = at_ms(0);
    deadline.cancelled = true;
    const auto status = decide_completion(budget, deadline, {5, 5}, at_ms(10));
    KADOKA_REQUIRE(status == CompletionStatus::Cancelled);
}

// 期限が上限より優先されることを確認する
void test_deadline_precedes_work_limits() {
    SearchBudget budget;
    budget.max_nodes = 1;
    budget.max_simulations = 1;
    SearchDeadline deadline;
    deadline.deadline = at_ms(10);
    KADOKA_REQUIRE(decide_completion(budget, deadline, {5, 5}, at_ms(10)) == CompletionStatus::Deadline);
}

// 残り時間は期限までのミリ秒を返し、期限後は 0、期限なしは nullopt になることを確認する
void test_remaining_time() {
    KADOKA_REQUIRE(!remaining_time_ms(std::nullopt, at_ms(0)).has_value());
    const std::optional<Clock::time_point> deadline = at_ms(500);
    KADOKA_REQUIRE(remaining_time_ms(deadline, at_ms(200)) == std::uint64_t{300});
    KADOKA_REQUIRE(remaining_time_ms(deadline, at_ms(500)) == std::uint64_t{0});
    KADOKA_REQUIRE(remaining_time_ms(deadline, at_ms(900)) == std::uint64_t{0});
}

// SearchDeadline 版の残り時間: 期限前・ちょうど・後、無制限、キャンセル済みを確認する
void test_remaining_time_of_search_deadline() {
    SearchDeadline unbounded;
    KADOKA_REQUIRE(!remaining_time_for_deadline(unbounded, at_ms(0)).has_value());
    SearchDeadline limited;
    limited.deadline = at_ms(500);
    KADOKA_REQUIRE(remaining_time_for_deadline(limited, at_ms(499)) == std::uint64_t{1});
    KADOKA_REQUIRE(remaining_time_for_deadline(limited, at_ms(500)) == std::uint64_t{0});
    KADOKA_REQUIRE(remaining_time_for_deadline(limited, at_ms(501)) == std::uint64_t{0});
    // ミリ秒未満は切り捨てる
    KADOKA_REQUIRE(remaining_time_for_deadline(limited, at_ms(499) + std::chrono::microseconds(500)) == std::uint64_t{0});
    // is_expired と整合する（残り 0 の時だけ期限切れ）
    KADOKA_REQUIRE(limited.is_expired(at_ms(500)) && !limited.is_expired(at_ms(499)));
    // キャンセル済みは期限の有無にかかわらず 0
    unbounded.cancelled = true;
    KADOKA_REQUIRE(remaining_time_for_deadline(unbounded, at_ms(0)) == std::uint64_t{0});
}

// 残り時間で受け取った期限は受信側の clock 上で同じ残り時間になることを確認する
void test_remaining_time_round_trip() {
    const auto receive_now = at_ms(1000);
    const auto deadline = deadline_from_remaining_ms(250, receive_now);
    KADOKA_REQUIRE(deadline == at_ms(1250));
    KADOKA_REQUIRE(remaining_time_ms(deadline, receive_now) == std::uint64_t{250});
    // 残り 0 の時は受信直後に期限切れになる
    KADOKA_REQUIRE(decide_completion(unbounded_budget(), {deadline, false}, {}, deadline) == CompletionStatus::Deadline);
    const auto zero = deadline_from_remaining_ms(0, receive_now);
    KADOKA_REQUIRE(zero == receive_now);
}

// 残り時間の桁あふれがクランプされ、期限が過去へ戻らないことを確認する
void test_remaining_time_saturates() {
    const auto now = at_ms(5);
    const auto deadline = deadline_from_remaining_ms(UINT64_MAX, now);
    KADOKA_REQUIRE(deadline >= now);
}

// 結果の完了判定は Complete のみを exact とし、部分結果を exact として扱わないことを確認する
void test_outcome_exactness() {
    SearchOutcome complete;
    KADOKA_REQUIRE(complete.is_exact());
    for (const auto status : {CompletionStatus::Deadline, CompletionStatus::NodeLimit,
                              CompletionStatus::SimulationLimit, CompletionStatus::Cancelled,
                              CompletionStatus::Error}) {
        SearchOutcome partial;
        partial.status = status;
        partial.completed_depth = 3;
        KADOKA_REQUIRE(!partial.is_exact());
    }
}

// 停止理由の文字列表現が全列挙値で一意であることを確認する
void test_completion_status_strings() {
    KADOKA_REQUIRE(to_string(CompletionStatus::Complete) == "Complete");
    KADOKA_REQUIRE(to_string(CompletionStatus::Deadline) == "Deadline");
    KADOKA_REQUIRE(to_string(CompletionStatus::NodeLimit) == "NodeLimit");
    KADOKA_REQUIRE(to_string(CompletionStatus::SimulationLimit) == "SimulationLimit");
    KADOKA_REQUIRE(to_string(CompletionStatus::Cancelled) == "Cancelled");
    KADOKA_REQUIRE(to_string(CompletionStatus::Error) == "Error");
}

}  // namespace

int main() {
    try {
        test_unbounded_is_complete();
        test_node_limit_boundary();
        test_simulation_limit_boundary();
        test_zero_budget_is_exhausted_immediately();
        test_deadline_with_fake_clock();
        test_cancel_has_highest_priority();
        test_deadline_precedes_work_limits();
        test_remaining_time();
        test_remaining_time_of_search_deadline();
        test_remaining_time_round_trip();
        test_remaining_time_saturates();
        test_outcome_exactness();
        test_completion_status_strings();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "search budget tests: OK\n";
    return 0;
}
