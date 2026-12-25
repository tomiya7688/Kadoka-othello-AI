#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/time_allocation.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// 同梱の 5sec profile を取り出す（無ければテストを失敗させる）
TimeProfile five_sec_profile() {
    const auto profile = find_builtin_time_profile("5sec");
    KADOKA_REQUIRE(profile.has_value());
    return *profile;
}

// 同梱の fast profile を取り出す
TimeProfile fast_profile() {
    const auto profile = find_builtin_time_profile("fast");
    KADOKA_REQUIRE(profile.has_value());
    return *profile;
}

// 同梱の offline profile を取り出す
TimeProfile offline_profile() {
    const auto profile = find_builtin_time_profile("strongest_offline");
    KADOKA_REQUIRE(profile.has_value());
    return *profile;
}

// 配分の合計が期限と一致し、期限が hard_ms を超えないことを確かめる
void expect_consistent(const TimeProfile& profile, const MoveAllocation& allocation) {
    KADOKA_REQUIRE(!allocation.unbounded);
    KADOKA_REQUIRE(allocation.deadline_ms.has_value());
    KADOKA_REQUIRE(*allocation.deadline_ms <= profile.hard_ms);
    KADOKA_REQUIRE(allocation.search_ms + allocation.mc_ms + allocation.exact_ms == *allocation.deadline_ms);
    KADOKA_REQUIRE(allocation.carry_used_ms <= profile.carry_cap_ms);
}

// 同梱の profile の一覧と検索を確かめる
void test_builtin_profiles() {
    const auto all = builtin_time_profiles();
    KADOKA_REQUIRE(all.size() == 3);
    for (const TimeProfile& profile : all) {
        validate_time_profile(profile);
    }
    KADOKA_REQUIRE(find_builtin_time_profile("fast").has_value());
    KADOKA_REQUIRE(find_builtin_time_profile("5sec").has_value());
    KADOKA_REQUIRE(find_builtin_time_profile("strongest_offline").has_value());
    KADOKA_REQUIRE(!find_builtin_time_profile("missing").has_value());
    KADOKA_REQUIRE(five_sec_profile().hard_ms == 5000);
}

// 契約を外れた profile が拒否されることを確かめる
void test_validation_rejects() {
    const auto rejected = [](const TimeProfile& profile) {
        try {
            validate_time_profile(profile);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    TimeProfile base = five_sec_profile();
    KADOKA_REQUIRE(!rejected(base));

    TimeProfile empty_id = base;
    empty_id.id = "";
    KADOKA_REQUIRE(rejected(empty_id));

    TimeProfile bad_char = base;
    bad_char.id = "5 sec";
    KADOKA_REQUIRE(rejected(bad_char));

    TimeProfile zero_nominal = base;
    zero_nominal.nominal_ms = 0;
    KADOKA_REQUIRE(rejected(zero_nominal));

    TimeProfile nominal_over_hard = base;
    nominal_over_hard.nominal_ms = base.hard_ms + 1;
    KADOKA_REQUIRE(rejected(nominal_over_hard));

    TimeProfile cap_over_nominal = base;
    cap_over_nominal.carry_cap_ms = base.nominal_ms + 1;
    KADOKA_REQUIRE(rejected(cap_over_nominal));

    TimeProfile reserve_over_hard = base;
    reserve_over_hard.endgame_reserve_ms = base.hard_ms + 1;
    KADOKA_REQUIRE(rejected(reserve_over_hard));

    TimeProfile zero_use = base;
    zero_use.opening_use_permille = 0;
    KADOKA_REQUIRE(rejected(zero_use));

    TimeProfile over_use = base;
    over_use.opening_use_permille = 1001;
    KADOKA_REQUIRE(rejected(over_use));

    TimeProfile huge_hard = base;
    huge_hard.hard_ms = 3600001;
    KADOKA_REQUIRE(rejected(huge_hard));

    TimeProfile offline_with_nominal = offline_profile();
    offline_with_nominal.nominal_ms = 1;
    KADOKA_REQUIRE(rejected(offline_with_nominal));
}

// fingerprint が同じ設定で同じ値になり、設定が違えば別の値になることを確かめる
void test_fingerprint_identity() {
    const std::string first = time_profile_fingerprint(five_sec_profile());
    const std::string second = time_profile_fingerprint(five_sec_profile());
    KADOKA_REQUIRE(first == second);
    KADOKA_REQUIRE(first != time_profile_fingerprint(fast_profile()));
    KADOKA_REQUIRE(first != time_profile_fingerprint(offline_profile()));

    TimeProfile changed = five_sec_profile();
    changed.endgame_reserve_ms += 1;
    KADOKA_REQUIRE(first != time_profile_fingerprint(changed));

    TimeProfile invalid = five_sec_profile();
    invalid.hard_ms = 0;
    bool threw = false;
    try {
        (void)time_profile_fingerprint(invalid);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 段階の境界（序盤 48 以上、終盤 14 以下）を確かめる
void test_phase_boundaries() {
    const TimeProfile profile = five_sec_profile();
    KADOKA_REQUIRE(allocate_move_budget(profile, 60, 0).phase == EmptyPhase::Opening);
    KADOKA_REQUIRE(allocate_move_budget(profile, 48, 0).phase == EmptyPhase::Opening);
    KADOKA_REQUIRE(allocate_move_budget(profile, 47, 0).phase == EmptyPhase::Midgame);
    KADOKA_REQUIRE(allocate_move_budget(profile, 15, 0).phase == EmptyPhase::Midgame);
    KADOKA_REQUIRE(allocate_move_budget(profile, 14, 0).phase == EmptyPhase::Endgame);
    KADOKA_REQUIRE(allocate_move_budget(profile, 0, 0).phase == EmptyPhase::Endgame);

    bool threw = false;
    try {
        (void)allocate_move_budget(profile, 61, 0);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 5sec の代表的な手の配分が固定の値になることを確かめる
void test_exact_allocations() {
    const TimeProfile profile = five_sec_profile();

    // 序盤: 4000 * 50% = 2000 を期限にし、探索 30%・MC 70%
    const MoveAllocation opening = allocate_move_budget(profile, 60, 0);
    KADOKA_REQUIRE(opening.deadline_ms == 2000);
    KADOKA_REQUIRE(opening.search_ms == 600 && opening.mc_ms == 1400 && opening.exact_ms == 0);
    expect_consistent(profile, opening);

    // 中盤・持ち越し無し: 期限 4000、探索 50%・MC 50%
    const MoveAllocation midgame = allocate_move_budget(profile, 30, 0);
    KADOKA_REQUIRE(midgame.deadline_ms == 4000);
    KADOKA_REQUIRE(midgame.search_ms == 2000 && midgame.mc_ms == 2000 && midgame.carry_used_ms == 0);

    // 中盤・持ち越し 5000 は上限 1000 だけ使い、期限は hard 5000 に収まる
    const MoveAllocation carried = allocate_move_budget(profile, 30, 5000);
    KADOKA_REQUIRE(carried.deadline_ms == 5000);
    KADOKA_REQUIRE(carried.carry_used_ms == 1000);
    expect_consistent(profile, carried);

    // 終盤: exact に 1500 を確保し、残り 2500 を探索 50%・MC 50% に割る
    const MoveAllocation endgame = allocate_move_budget(profile, 10, 0);
    KADOKA_REQUIRE(endgame.phase == EmptyPhase::Endgame);
    KADOKA_REQUIRE(endgame.deadline_ms == 4000);
    KADOKA_REQUIRE(endgame.exact_ms == 1500 && endgame.search_ms == 1250 && endgame.mc_ms == 1250);
    expect_consistent(profile, endgame);

    // fast: 期限 300、終盤は exact 100 を確保
    const TimeProfile fast = fast_profile();
    const MoveAllocation fast_endgame = allocate_move_budget(fast, 5, 0);
    KADOKA_REQUIRE(fast_endgame.deadline_ms == 300);
    KADOKA_REQUIRE(fast_endgame.exact_ms == 100 && fast_endgame.search_ms == 100 && fast_endgame.mc_ms == 100);
    expect_consistent(fast, fast_endgame);
}

// 任意の空きマス数と持ち越しで、期限が hard を超えず、配分の合計が期限と一致することを確かめる
void test_sum_and_hard_limit_sweep() {
    const TimeProfile profiles[] = {fast_profile(), five_sec_profile()};
    const std::uint64_t carries[] = {0, 1, 999, 1000, 5000, 4000000000ULL};
    for (const TimeProfile& profile : profiles) {
        for (std::size_t empties = 0; empties <= 60; ++empties) {
            for (const std::uint64_t carry : carries) {
                const MoveAllocation allocation = allocate_move_budget(profile, empties, carry);
                expect_consistent(profile, allocation);
            }
        }
    }
}

// offline は壁時計を使わず、配分も持ち越しも無制限・空になることを確かめる
void test_offline_is_unbounded() {
    const TimeProfile profile = offline_profile();
    const MoveAllocation allocation = allocate_move_budget(profile, 30, 123456);
    KADOKA_REQUIRE(allocation.unbounded);
    KADOKA_REQUIRE(!allocation.deadline_ms.has_value());
    KADOKA_REQUIRE(next_carry_ms(profile, allocation, 0, 123456) == 0);
    KADOKA_REQUIRE(!is_deadline_overrun(allocation, 999999));

    const MoveBudgets budgets = to_move_budgets(allocation);
    KADOKA_REQUIRE(!budgets.search.max_time_ms.has_value());
    KADOKA_REQUIRE(!budgets.mc.max_time_ms.has_value());
    KADOKA_REQUIRE(!budgets.exact.max_time_ms.has_value());
}

// 配分を SearchBudget に変換すると、探索・MC・exact の時間上限になることを確かめる
void test_budgets_follow_allocation() {
    const TimeProfile profile = five_sec_profile();
    const MoveAllocation allocation = allocate_move_budget(profile, 10, 0);
    const MoveBudgets budgets = to_move_budgets(allocation);
    KADOKA_REQUIRE(budgets.search.max_time_ms == allocation.search_ms);
    KADOKA_REQUIRE(budgets.mc.max_time_ms == allocation.mc_ms);
    KADOKA_REQUIRE(budgets.exact.max_time_ms == allocation.exact_ms);
    KADOKA_REQUIRE(!budgets.search.max_nodes.has_value());
}

// 時間超過の回帰: 5sec の対局を最悪ケース（毎手ちょうど期限まで使う）で通しても、
// どの手の期限も hard_ms（5 秒契約）を超えず、超過の判定が期限ちょうどを外さないことを確かめる
void test_five_sec_time_overrun_regression() {
    const TimeProfile profile = five_sec_profile();
    std::uint64_t carry = 0;
    std::uint64_t total_deadline = 0;
    std::uint64_t total_used = 0;
    std::size_t moves = 0;

    for (std::size_t empties = 60; empties-- > 0;) {
        const MoveAllocation allocation = allocate_move_budget(profile, empties, carry);
        KADOKA_REQUIRE(allocation.deadline_ms.has_value());
        const std::uint64_t deadline = *allocation.deadline_ms;

        // 期限ちょうどは超過ではなく、1ms 超えたら超過になる
        KADOKA_REQUIRE(deadline <= profile.hard_ms);
        KADOKA_REQUIRE(!is_deadline_overrun(allocation, deadline));
        KADOKA_REQUIRE(is_deadline_overrun(allocation, deadline + 1));

        // 最悪ケース: 期限まで使う
        carry = next_carry_ms(profile, allocation, deadline, carry);
        KADOKA_REQUIRE(carry <= profile.carry_cap_ms);
        total_deadline += deadline;
        total_used += deadline;
        ++moves;
    }
    KADOKA_REQUIRE(moves == 60);
    KADOKA_REQUIRE(total_used == total_deadline);
    KADOKA_REQUIRE(total_deadline <= moves * profile.hard_ms);
}

// 序盤で節約した時間が中盤へ持ち越され、上限 carry_cap_ms で止まることを確かめる
void test_opening_savings_carry_with_cap() {
    const TimeProfile profile = five_sec_profile();
    std::uint64_t carry = 0;

    // 序盤の1手目: 期限 2000、実際は 500 で終わる。節約 3500 は上限 1000 に切り詰められる
    const MoveAllocation first = allocate_move_budget(profile, 60, carry);
    carry = next_carry_ms(profile, first, 500, carry);
    KADOKA_REQUIRE(carry == profile.carry_cap_ms);

    // 中盤の手: 持ち越し 1000 を全部使い、期限は 5000（hard）になる。
    // 期限ちょうどまで使えば節約は無く、持ち越しは使い切りで 0 になる
    const MoveAllocation middle = allocate_move_budget(profile, 30, carry);
    KADOKA_REQUIRE(middle.deadline_ms == 5000);
    KADOKA_REQUIRE(middle.carry_used_ms == 1000);
    carry = next_carry_ms(profile, middle, 5000, carry);
    KADOKA_REQUIRE(carry == 0);

    // 中盤で nominal より早く終わった分（4000 - 1000 = 3000）は、上限 1000 まで次へ持ち越す
    const MoveAllocation quick = allocate_move_budget(profile, 30, 0);
    carry = next_carry_ms(profile, quick, 1000, 0);
    KADOKA_REQUIRE(carry == profile.carry_cap_ms);
}

// 検査の補助: 1手の判定が期限の境界で正しいことを確かめる（期限ちょうどは超えない）
void test_overrun_judgment_edges() {
    const TimeProfile profile = fast_profile();
    const MoveAllocation allocation = allocate_move_budget(profile, 30, 0);
    KADOKA_REQUIRE(allocation.deadline_ms == 300);
    KADOKA_REQUIRE(!is_deadline_overrun(allocation, 0));
    KADOKA_REQUIRE(!is_deadline_overrun(allocation, 300));
    KADOKA_REQUIRE(is_deadline_overrun(allocation, 301));
}

// 文字列の変換が診断用の名前を返すことを確かめる
void test_phase_strings() {
    KADOKA_REQUIRE(to_string(EmptyPhase::Opening) == "opening");
    KADOKA_REQUIRE(to_string(EmptyPhase::Midgame) == "midgame");
    KADOKA_REQUIRE(to_string(EmptyPhase::Endgame) == "endgame");
}

}  // namespace

int main() {
    try {
        test_builtin_profiles();
        test_validation_rejects();
        test_fingerprint_identity();
        test_phase_boundaries();
        test_exact_allocations();
        test_sum_and_hard_limit_sweep();
        test_offline_is_unbounded();
        test_budgets_follow_allocation();
        test_five_sec_time_overrun_regression();
        test_opening_savings_carry_with_cap();
        test_overrun_judgment_edges();
        test_phase_strings();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "time allocation tests: OK\n";
    return 0;
}
