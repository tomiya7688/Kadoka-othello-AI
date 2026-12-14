#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

#include "kadoka_othello/ai_match_factory.hpp"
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

// 同じパッケージからの対局は、毎回別の実体になり、状態を共有しない（#444）
void test_each_match_gets_a_fresh_instance() {
    AIMatchFactory factory(PackageDescriptor{"pkg-a", "fnv1a64:0000000000000001"});
    std::set<std::string> ids;
    AIInstanceLifecycle first = factory.begin_match(1);
    KADOKA_REQUIRE(ids.insert(first.instance_id()).second);
    first.end_match();
    AIInstanceLifecycle second = factory.begin_match(2);
    KADOKA_REQUIRE(ids.insert(second.instance_id()).second);
    KADOKA_REQUIRE(second.instance_id() != first.instance_id());
    KADOKA_REQUIRE(factory.matches_started() == 2);
    // 前の対局の token は、次の対局の実体では使えない
    expect_invalid([&] { second.require_current(first.issue_token()); });
    KADOKA_REQUIRE(factory.descriptor().package_id == "pkg-a");
}

// 識別名や fingerprint が空のパッケージは拒否する（#444）
void test_package_descriptor_is_checked() {
    expect_invalid([] { AIMatchFactory bad(PackageDescriptor{"", "fnv1a64:0000000000000001"}); });
    expect_invalid([] { AIMatchFactory bad(PackageDescriptor{"pkg", ""}); });
}

}  // namespace

int main() {
    try {
        test_each_match_gets_a_fresh_instance();
        test_package_descriptor_is_checked();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "ai match factory tests: OK\n";
    return 0;
}
