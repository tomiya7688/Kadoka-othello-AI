#include <iostream>
#include <random>
#include <vector>
#include <stdexcept>

#include "kadoka_othello/ai_instance_lifecycle.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

template <typename Callable>
void expect_invalid(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 対局の境界で状態を区切り、前の対局の token を次の対局で使えないようにする（#409）
void test_state_tokens_do_not_leak_across_matches() {
    AIInstanceLifecycle ai("ai-a");
    KADOKA_REQUIRE(ai.phase() == AIInstancePhase::Created);
    ai.start_match(11);
    KADOKA_REQUIRE(ai.phase() == AIInstancePhase::InMatch);
    KADOKA_REQUIRE(ai.match_seed() == std::optional<std::uint64_t>(11));
    const AIStateToken first = ai.issue_token();
    ai.require_current(first);
    ai.end_match();
    KADOKA_REQUIRE(ai.phase() == AIInstancePhase::Ready);
    KADOKA_REQUIRE(!ai.match_seed().has_value());

    ai.start_match(12);
    expect_invalid([&] { ai.require_current(first); });
    ai.require_current(ai.issue_token());
}

// 対局の外での token の発行と使用、別の実体の token、対局中の解放は拒否する（#409）
void test_lifecycle_order_and_isolation_are_enforced() {
    AIInstanceLifecycle ai("ai-b");
    expect_invalid([&] { static_cast<void>(ai.issue_token()); });
    expect_invalid([&] { ai.end_match(); });
    ai.start_match(1);
    expect_invalid([&] { ai.start_match(2); });
    expect_invalid([&] { ai.release(); });
    AIInstanceLifecycle other("ai-c");
    other.start_match(1);
    expect_invalid([&] { ai.require_current(other.issue_token()); });
    ai.end_match();
    ai.release();
    KADOKA_REQUIRE(ai.phase() == AIInstancePhase::Released);
    expect_invalid([&] { ai.start_match(3); });
    expect_invalid([&] { ai.release(); });
    expect_invalid([&] { AIInstanceLifecycle empty(""); });
}

// バッチの中で同じ実体を2つの対局に使うと、状態が漏れるので拒否する（#409）
void test_batch_isolation_rejects_shared_instances() {
    std::vector<AIInstanceLifecycle> batch;
    batch.emplace_back("ai-x");
    batch.emplace_back("ai-y");
    check_batch_isolation(batch);
    batch.emplace_back("ai-x");
    expect_invalid([&] { check_batch_isolation(batch); });
}

// 対局の乱数の流れは、同じ対局で同じ、次の対局では別になる。対局の外では作れない（#409）
void test_match_rng_is_per_match() {
    AIInstanceLifecycle ai("ai-rng");
    expect_invalid([&] { static_cast<void>(match_rng(ai)); });
    ai.start_match(42);
    const std::uint64_t first_draw = match_rng(ai)();
    // 同じ対局の中では、何度作っても同じ流れ
    KADOKA_REQUIRE(match_rng(ai)() == first_draw);
    ai.end_match();
    ai.start_match(42);
    // 同じ seed でも epoch が違うので、次の対局の流れは前の対局と違う
    KADOKA_REQUIRE(match_rng(ai)() != first_draw);
    ai.end_match();
}

}  // namespace

int main() {
    try {
        test_state_tokens_do_not_leak_across_matches();
        test_lifecycle_order_and_isolation_are_enforced();
        test_batch_isolation_rejects_shared_instances();
        test_match_rng_is_per_match();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "ai instance lifecycle tests: OK\n";
    return 0;
}
