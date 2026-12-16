#include "kadoka_othello/time_control.hpp"

#include <chrono>
#include <limits>
#include <string>
#include <stdexcept>

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "add_ms": "時刻にミリ秒を足す。桁あふれを避けるため極端に大きい値は丸める" },
  "引数": { "base": "基準時刻", "ms": "足すミリ秒" },
  "戻り値": "base + ms",
  "副作用": "なし"
}
*/
SearchDeadline::Clock::time_point add_ms(SearchDeadline::Clock::time_point base, std::uint64_t ms) noexcept {
    // 2^40 ミリ秒（約 34 年）を超える値は丸める。実用上は無制限と同じ
    constexpr std::uint64_t kMaxMs = 1ULL << 40;
    if (ms > kMaxMs) ms = kMaxMs;
    return base + std::chrono::milliseconds(static_cast<std::int64_t>(ms));
}

}  // namespace

std::optional<std::string_view> validate_time_control(const TimeControl& control) noexcept {
    switch (control.mode) {
        case TimeControlMode::Unlimited:
            if (control.move_limit_ms != 0 || control.bank_ms != 0) {
                return "unlimited must not have move_limit_ms or bank_ms";
            }
            return std::nullopt;
        case TimeControlMode::PerMove:
            if (control.move_limit_ms == 0) return "per_move requires move_limit_ms >= 1";
            if (control.bank_ms != 0) return "per_move and bank cannot be combined";
            return std::nullopt;
        case TimeControlMode::Bank:
            if (control.bank_ms == 0) return "bank requires bank_ms >= 1";
            if (control.move_limit_ms != 0) return "per_move and bank cannot be combined";
            return std::nullopt;
    }
    return "unknown time control mode";
}

TimeControl make_time_control(
    std::optional<std::uint64_t> move_limit_ms,
    std::optional<std::uint64_t> bank_ms,
    TimeoutPolicy on_timeout) {
    const std::uint64_t move = move_limit_ms.value_or(0);
    const std::uint64_t bank = bank_ms.value_or(0);
    if (move != 0 && bank != 0) {
        throw std::invalid_argument("per_move and bank cannot be combined");
    }
    TimeControl control;
    control.on_timeout = on_timeout;
    if (move != 0) {
        control.mode = TimeControlMode::PerMove;
        control.move_limit_ms = move;
    } else if (bank != 0) {
        control.mode = TimeControlMode::Bank;
        control.bank_ms = bank;
    }
    return control;
}

TimeControlSnapshot make_time_snapshot(
    const TimeControl& control,
    std::uint64_t bank_remaining_ms,
    SearchDeadline::Clock::time_point now) noexcept {
    TimeControlSnapshot snapshot;
    snapshot.mode = control.mode;
    snapshot.on_timeout = control.on_timeout;
    if (control.mode == TimeControlMode::PerMove) {
        snapshot.remaining_ms = control.move_limit_ms;
        snapshot.decision_deadline = add_ms(now, control.move_limit_ms);
    } else if (control.mode == TimeControlMode::Bank) {
        snapshot.remaining_ms = bank_remaining_ms;
        snapshot.decision_deadline = add_ms(now, bank_remaining_ms);
    }
    return snapshot;
}

SearchDeadline search_deadline_from_snapshot(const TimeControlSnapshot& snapshot) noexcept {
    SearchDeadline deadline;
    deadline.deadline = snapshot.decision_deadline;
    return deadline;
}

TimeoutVerdict judge_decision_time(
    const TimeControl& control,
    std::uint64_t bank_remaining_ms,
    SearchDeadline::Clock::time_point started,
    SearchDeadline::Clock::time_point now) noexcept {
    TimeoutVerdict verdict;
    verdict.policy = control.on_timeout;
    const auto elapsed = now - started;
    if (elapsed.count() > 0) {
        verdict.elapsed_ms = static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
    }
    if (control.mode == TimeControlMode::Unlimited) return verdict;

    const std::uint64_t limit = control.mode == TimeControlMode::PerMove
        ? control.move_limit_ms
        : bank_remaining_ms;
    SearchDeadline deadline;
    deadline.deadline = add_ms(started, limit);
    verdict.exceeded = deadline.is_expired(now);
    if (control.mode == TimeControlMode::Bank) {
        verdict.bank_remaining_ms = (verdict.exceeded || verdict.elapsed_ms >= limit)
            ? 0
            : limit - verdict.elapsed_ms;
    }
    return verdict;
}

namespace {

/*
{
  "責務": { "parse_spec_number": "時間制御の指定値を 0 以上の整数として読む" },
  "引数": { "key": "エラー文に使うキー名", "text": "値の文字列" },
  "戻り値": "読んだ値",
  "エラー": "std::invalid_argument（空、数字以外を含む、符号付き、桁あふれ）"
}
*/
std::uint64_t parse_spec_number(std::string_view key, std::string_view text) {
    if (text.empty()) {
        throw std::invalid_argument("time control: empty value for '" + std::string(key) + "'");
    }
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument(
                "time control: value for '" + std::string(key) + "' must be a non-negative integer: " +
                std::string(text));
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::invalid_argument("time control: value for '" + std::string(key) + "' is too large");
        }
        value = value * 10 + digit;
    }
    return value;
}

}  // namespace

TimeControl parse_time_control_spec(std::string_view spec) {
    if (spec.empty()) throw std::invalid_argument("time control: empty spec");
    std::optional<std::uint64_t> move_ms;
    std::optional<std::uint64_t> bank_ms;
    std::optional<TimeoutPolicy> policy;
    std::size_t pos = 0;
    while (pos <= spec.size()) {
        std::size_t end = spec.find(',', pos);
        if (end == std::string_view::npos) end = spec.size();
        const std::string_view item = spec.substr(pos, end - pos);
        pos = end + 1;
        const std::size_t eq = item.find('=');
        if (eq == std::string_view::npos) {
            throw std::invalid_argument("time control: expected key=value: " + std::string(item));
        }
        const std::string_view key = item.substr(0, eq);
        const std::string_view value = item.substr(eq + 1);
        if (key.empty()) throw std::invalid_argument("time control: empty key");
        if (key == "move" || key == "bank") {
            auto& slot = key == "move" ? move_ms : bank_ms;
            if (slot) throw std::invalid_argument("time control: duplicate key '" + std::string(key) + "'");
            slot = parse_spec_number(key, value);
        } else if (key == "policy") {
            if (policy) throw std::invalid_argument("time control: duplicate key 'policy'");
            if (value == "loss") {
                policy = TimeoutPolicy::Loss;
            } else if (value == "auto_move") {
                policy = TimeoutPolicy::AutoMove;
            } else {
                throw std::invalid_argument(
                    "time control: policy must be loss or auto_move: " + std::string(value));
            }
        } else {
            throw std::invalid_argument("time control: unknown key '" + std::string(key) + "'");
        }
    }
    if (move_ms && bank_ms) {
        throw std::invalid_argument("time control: move and bank cannot be specified together");
    }
    return make_time_control(move_ms, bank_ms, policy.value_or(TimeoutPolicy::Loss));
}

std::string_view to_string(TimeControlMode mode) noexcept {
    switch (mode) {
        case TimeControlMode::Unlimited: return "unlimited";
        case TimeControlMode::PerMove: return "per_move";
        case TimeControlMode::Bank: return "bank";
    }
    return "unknown";
}

std::string_view to_string(TimeoutPolicy policy) noexcept {
    switch (policy) {
        case TimeoutPolicy::Loss: return "loss";
        case TimeoutPolicy::AutoMove: return "auto_move";
    }
    return "unknown";
}

}  // namespace kadoka::othello
