#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/time_control.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

using Clock = SearchDeadline::Clock;

// テスト用の fake clock。基準時刻からの経過ミリ秒で時刻を作る
Clock::time_point at_ms(std::int64_t ms) {
    return Clock::time_point(std::chrono::milliseconds(ms));
}

// 方式の指定から正しい TimeControl が作られることを確認する
void test_make_time_control() {
    KADOKA_REQUIRE(make_time_control(std::nullopt, std::nullopt).mode == TimeControlMode::Unlimited);
    KADOKA_REQUIRE(make_time_control(0, 0).mode == TimeControlMode::Unlimited);
    const auto per_move = make_time_control(500, std::nullopt);
    KADOKA_REQUIRE(per_move.mode == TimeControlMode::PerMove && per_move.move_limit_ms == 500);
    KADOKA_REQUIRE(per_move.on_timeout == TimeoutPolicy::Loss);
    const auto bank = make_time_control(0, 60000, TimeoutPolicy::AutoMove);
    KADOKA_REQUIRE(bank.mode == TimeControlMode::Bank && bank.bank_ms == 60000);
    KADOKA_REQUIRE(bank.on_timeout == TimeoutPolicy::AutoMove);
    KADOKA_REQUIRE(!validate_time_control(per_move));
    KADOKA_REQUIRE(!validate_time_control(bank));
}

// 2方式の同時指定と不正な設定が拒否されることを確認する
void test_rejections() {
    bool thrown = false;
    try {
        make_time_control(100, 100);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);

    TimeControl bad;
    bad.mode = TimeControlMode::PerMove;
    KADOKA_REQUIRE(validate_time_control(bad).has_value());  // 上限 0
    bad.move_limit_ms = 10;
    bad.bank_ms = 10;
    KADOKA_REQUIRE(validate_time_control(bad).has_value());  // 併用
    bad.mode = TimeControlMode::Bank;
    KADOKA_REQUIRE(validate_time_control(bad).has_value());
    bad.move_limit_ms = 0;
    bad.bank_ms = 0;
    KADOKA_REQUIRE(validate_time_control(bad).has_value());  // 持ち時間 0
    bad.mode = TimeControlMode::Unlimited;
    bad.bank_ms = 5;
    KADOKA_REQUIRE(validate_time_control(bad).has_value());  // 無制限に上限
}

// 一手時間制の境界（期限の手前・ちょうど・超過）を確認する
void test_per_move_boundary() {
    const auto control = make_time_control(1000, std::nullopt);
    const auto start = at_ms(100);
    KADOKA_REQUIRE(!judge_decision_time(control, 0, start, at_ms(100)).exceeded);
    const auto before = judge_decision_time(control, 0, start, at_ms(1099));
    KADOKA_REQUIRE(!before.exceeded && before.elapsed_ms == 999);
    const auto exact = judge_decision_time(control, 0, start, at_ms(1100));
    KADOKA_REQUIRE(exact.exceeded && exact.elapsed_ms == 1000);
    KADOKA_REQUIRE(judge_decision_time(control, 0, start, at_ms(5000)).exceeded);
    KADOKA_REQUIRE(!exact.bank_remaining_ms.has_value());
}

// 持ち時間制の残りの引き算・境界・残り 0 を確認する
void test_bank_boundary() {
    const auto control = make_time_control(std::nullopt, 10000);
    const auto start = at_ms(0);
    const auto ok = judge_decision_time(control, 3000, start, at_ms(1200));
    KADOKA_REQUIRE(!ok.exceeded && ok.bank_remaining_ms == 1800);
    KADOKA_REQUIRE(!judge_decision_time(control, 3000, start, at_ms(2999)).exceeded);
    const auto exact = judge_decision_time(control, 3000, start, at_ms(3000));
    KADOKA_REQUIRE(exact.exceeded && exact.bank_remaining_ms == 0);
    // 残りが 0 の手番は経過 0 でも即超過
    const auto zero = judge_decision_time(control, 0, start, start);
    KADOKA_REQUIRE(zero.exceeded && zero.bank_remaining_ms == 0);
}

// 無制限は常に超過せず、扱いの設定だけを返すことを確認する
void test_unlimited_never_exceeds() {
    const TimeControl control;
    const auto verdict = judge_decision_time(control, 0, at_ms(0), at_ms(1000000000));
    KADOKA_REQUIRE(!verdict.exceeded);
    KADOKA_REQUIRE(verdict.policy == TimeoutPolicy::Loss);
    KADOKA_REQUIRE(!verdict.bank_remaining_ms.has_value());
}

// 超過時の扱い（loss / auto_move）が判定結果に載ることを確認する
void test_policy_in_verdict() {
    const auto loss = make_time_control(10, std::nullopt, TimeoutPolicy::Loss);
    const auto autom = make_time_control(10, std::nullopt, TimeoutPolicy::AutoMove);
    KADOKA_REQUIRE(judge_decision_time(loss, 0, at_ms(0), at_ms(10)).policy == TimeoutPolicy::Loss);
    KADOKA_REQUIRE(judge_decision_time(autom, 0, at_ms(0), at_ms(10)).policy == TimeoutPolicy::AutoMove);
}

// スナップショットと SearchDeadline への変換が判定規約（>=）と整合することを確認する
void test_snapshot_and_deadline() {
    const auto per_move = make_time_snapshot(make_time_control(500, std::nullopt), 0, at_ms(100));
    KADOKA_REQUIRE(per_move.remaining_ms == 500);
    auto deadline = search_deadline_from_snapshot(per_move);
    KADOKA_REQUIRE(!deadline.is_expired(at_ms(599)));
    KADOKA_REQUIRE(deadline.is_expired(at_ms(600)));
    KADOKA_REQUIRE(remaining_time_for_deadline(deadline, at_ms(100)) == 500);

    const auto bank = make_time_snapshot(make_time_control(std::nullopt, 9000), 0, at_ms(100));
    KADOKA_REQUIRE(bank.mode == TimeControlMode::Bank && bank.remaining_ms == 0);
    KADOKA_REQUIRE(search_deadline_from_snapshot(bank).is_expired(at_ms(100)));

    const auto unlimited = make_time_snapshot(TimeControl{}, 0, at_ms(100));
    KADOKA_REQUIRE(!unlimited.decision_deadline.has_value() && !unlimited.remaining_ms.has_value());
    KADOKA_REQUIRE(!search_deadline_from_snapshot(unlimited).is_expired(at_ms(1000000)));
    KADOKA_REQUIRE(!remaining_time_for_deadline(search_deadline_from_snapshot(unlimited), at_ms(0)).has_value());
}

// 極端に大きい上限でも桁あふれせず、期限が過去にならないことを確認する
void test_huge_limit_is_safe() {
    const auto snapshot = make_time_snapshot(
        make_time_control(std::numeric_limits<std::uint64_t>::max(), std::nullopt), 0, at_ms(0));
    KADOKA_REQUIRE(!search_deadline_from_snapshot(snapshot).is_expired(at_ms(1000)));
}

// AIInput の既定は time_control が空で、直列化に影響しないことを確認する
void test_ai_input_default() {
    const CoreStateView view{nullptr, Player::Black, {}, RulesetIdentity{}};
    KADOKA_REQUIRE(!view.time_control.has_value());
}

// 文字列化を確認する
void test_strings() {
    KADOKA_REQUIRE(to_string(TimeControlMode::PerMove) == "per_move");
    KADOKA_REQUIRE(to_string(TimeControlMode::Bank) == "bank");
    KADOKA_REQUIRE(to_string(TimeControlMode::Unlimited) == "unlimited");
    KADOKA_REQUIRE(to_string(TimeoutPolicy::Loss) == "loss");
    KADOKA_REQUIRE(to_string(TimeoutPolicy::AutoMove) == "auto_move");
}

}  // namespace

// 指定文字列を拒否することを確認する補助。拒否されれば真
bool spec_rejected(const std::string& spec) {
    try {
        (void)parse_time_control_spec(spec);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 指定文字列の正常系（move のみ、bank のみ、policy、0 は無制限）を確認する
void test_parse_spec_accepts() {
    const auto per_move = parse_time_control_spec("move=500");
    KADOKA_REQUIRE(per_move.mode == TimeControlMode::PerMove && per_move.move_limit_ms == 500);
    KADOKA_REQUIRE(per_move.on_timeout == TimeoutPolicy::Loss);
    const auto bank = parse_time_control_spec("bank=60000");
    KADOKA_REQUIRE(bank.mode == TimeControlMode::Bank && bank.bank_ms == 60000);
    const auto auto_move = parse_time_control_spec("bank=1000,policy=auto_move");
    KADOKA_REQUIRE(auto_move.mode == TimeControlMode::Bank && auto_move.on_timeout == TimeoutPolicy::AutoMove);
    const auto reordered = parse_time_control_spec("policy=loss,move=7");
    KADOKA_REQUIRE(reordered.mode == TimeControlMode::PerMove && reordered.move_limit_ms == 7);
    KADOKA_REQUIRE(parse_time_control_spec("move=0").mode == TimeControlMode::Unlimited);
    KADOKA_REQUIRE(parse_time_control_spec("policy=auto_move").mode == TimeControlMode::Unlimited);
}

// 指定文字列の拒否系を確認する
void test_parse_spec_rejects() {
    KADOKA_REQUIRE(spec_rejected(""));
    KADOKA_REQUIRE(spec_rejected("speed=5"));
    KADOKA_REQUIRE(spec_rejected("move=abc"));
    KADOKA_REQUIRE(spec_rejected("move=1.5"));
    KADOKA_REQUIRE(spec_rejected("move="));
    KADOKA_REQUIRE(spec_rejected("move=-5"));
    KADOKA_REQUIRE(spec_rejected("move=+5"));
    KADOKA_REQUIRE(spec_rejected("move=99999999999999999999"));
    KADOKA_REQUIRE(spec_rejected("move=5,bank=5"));
    KADOKA_REQUIRE(spec_rejected("move=0,bank=5"));
    KADOKA_REQUIRE(spec_rejected("=5"));
    KADOKA_REQUIRE(spec_rejected("move=5,,policy=loss"));
    KADOKA_REQUIRE(spec_rejected("move=5,"));
    KADOKA_REQUIRE(spec_rejected("move"));
    KADOKA_REQUIRE(spec_rejected("move=5,move=6"));
    KADOKA_REQUIRE(spec_rejected("move=5,policy=win"));
}

int main() {
    try {
        test_make_time_control();
        test_rejections();
        test_per_move_boundary();
        test_bank_boundary();
        test_unlimited_never_exceeds();
        test_policy_in_verdict();
        test_snapshot_and_deadline();
        test_huge_limit_is_safe();
        test_ai_input_default();
        test_strings();
        test_parse_spec_accepts();
        test_parse_spec_rejects();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "time control tests: OK\n";
    return 0;
}
