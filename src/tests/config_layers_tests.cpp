#include <iostream>
#include <stdexcept>

#include "kadoka_othello/config_layers.hpp"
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

// 後ろの段ほど優先し、値を決めた段を残す（#432）
void test_later_layers_win_and_keep_their_source() {
    const std::vector<ConfigLayer> layers{
        {"defaults", {{"search.budget_ms", "100"}, {"search.depth", "8"}}},
        {"family", {{"search.budget_ms", "200"}}},
        {"override", {{"search.depth", "10"}}},
    };
    const auto resolved = resolve_config(layers);
    KADOKA_REQUIRE(resolved.size() == 2);
    KADOKA_REQUIRE(resolved.at("search.budget_ms").value == "200");
    KADOKA_REQUIRE(resolved.at("search.budget_ms").source == "family");
    KADOKA_REQUIRE(resolved.at("search.depth").value == "10");
    KADOKA_REQUIRE(resolved.at("search.depth").source == "override");
}

// 同じ段で鍵が重複する、鍵の形が不正、段の名前が空は拒否する（#432）
void test_conflicts_and_bad_keys_are_rejected() {
    expect_invalid([] {
        static_cast<void>(resolve_config({{"defaults", {{"search.depth", "8"}, {"search.depth", "9"}}}}));
    });
    expect_invalid([] { static_cast<void>(resolve_config({{"defaults", {{"depth", "8"}}}})); });
    expect_invalid([] { static_cast<void>(resolve_config({{"defaults", {{"a.b.c", "8"}}}})); });
    expect_invalid([] { static_cast<void>(resolve_config({{"defaults", {{".depth", "8"}}}})); });
    expect_invalid([] { static_cast<void>(resolve_config({{"", {{"search.depth", "8"}}}})); });
    // 同じ鍵を別の段で書くのは、衝突ではなく上書き
    KADOKA_REQUIRE(resolve_config({{"a", {{"x.y", "1"}}}, {"b", {{"x.y", "2"}}}}).at("x.y").value == "2");
}

}  // namespace

int main() {
    try {
        test_later_layers_win_and_keep_their_source();
        test_conflicts_and_bad_keys_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "config layers tests: OK\n";
    return 0;
}
