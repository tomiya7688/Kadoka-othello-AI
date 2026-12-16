#include "kadoka_othello/search_budget.hpp"

#include <algorithm>
#include <chrono>

namespace kadoka::othello {

bool SearchBudget::is_unbounded() const noexcept {
    // 3 つの上限がいずれも未指定なら無制限
    return !max_nodes.has_value() && !max_simulations.has_value() && !max_time_ms.has_value();
}

bool SearchDeadline::is_expired(Clock::time_point now) const noexcept {
    // 期限が未指定なら決して期限切れにならない
    return deadline.has_value() && now >= *deadline;
}

bool SearchOutcome::is_exact() const noexcept {
    // Complete 以外の停止理由を持つ結果は、途中までの部分結果である
    return status == CompletionStatus::Complete;
}

CompletionStatus decide_completion(
    const SearchBudget& budget,
    const SearchDeadline& deadline,
    const SearchWorkCounts& work,
    SearchDeadline::Clock::time_point now) noexcept {
    // キャンセルは利用者の明示的な要求なので、期限や上限より優先する
    if (deadline.cancelled) {
        return CompletionStatus::Cancelled;
    }
    if (deadline.is_expired(now)) {
        return CompletionStatus::Deadline;
    }
    // 上限は 0 でも到達扱いにする（その作業を行わない上限）
    if (budget.max_nodes.has_value() && work.nodes >= *budget.max_nodes) {
        return CompletionStatus::NodeLimit;
    }
    if (budget.max_simulations.has_value() && work.simulations >= *budget.max_simulations) {
        return CompletionStatus::SimulationLimit;
    }
    return CompletionStatus::Complete;
}

std::optional<std::uint64_t> remaining_time_ms(
    const std::optional<SearchDeadline::Clock::time_point>& deadline,
    SearchDeadline::Clock::time_point now) noexcept {
    if (!deadline.has_value()) {
        return std::nullopt;
    }
    if (now >= *deadline) {
        return std::uint64_t{0};
    }
    // ミリ秒未満は切り捨てる（残り時間を過大に伝えないため）
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(*deadline - now);
    return static_cast<std::uint64_t>(remaining.count());
}

std::optional<std::uint64_t> remaining_time_for_deadline(
    const SearchDeadline& deadline,
    SearchDeadline::Clock::time_point now) noexcept {
    // キャンセル済みは残り 0。期限なしかつ未キャンセルは無制限
    if (deadline.cancelled) {
        return std::uint64_t{0};
    }
    return remaining_time_ms(deadline.deadline, now);
}

SearchDeadline::Clock::time_point deadline_from_remaining_ms(
    std::uint64_t remaining_ms,
    SearchDeadline::Clock::time_point now) noexcept {
    // 桁あふれを避けるため、表現可能な上限でクランプする
    const auto max_ms = static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            SearchDeadline::Clock::time_point::max() - now)
            .count());
    const auto clamped = std::min(remaining_ms, max_ms);
    return now + std::chrono::milliseconds(static_cast<std::int64_t>(clamped));
}

std::string_view to_string(CompletionStatus status) noexcept {
    switch (status) {
        case CompletionStatus::Complete:
            return "Complete";
        case CompletionStatus::Deadline:
            return "Deadline";
        case CompletionStatus::NodeLimit:
            return "NodeLimit";
        case CompletionStatus::SimulationLimit:
            return "SimulationLimit";
        case CompletionStatus::Cancelled:
            return "Cancelled";
        case CompletionStatus::Error:
            return "Error";
    }
    return "Error";
}

}  // namespace kadoka::othello
