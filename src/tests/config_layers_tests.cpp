#include <iostream>
#include <set>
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

// 解決後の設定は鍵の順に出力され、fingerprint は値で決まり、段の名前では変わらない（#432）
void test_effective_config_dump_and_fingerprint() {
    const auto resolved = resolve_config({
        {"defaults", {{"search.depth", "8"}, {"search.budget_ms", "100"}}},
        {"override", {{"search.depth", "10"}}},
    });
    const std::vector<std::string> lines = dump_effective_config(resolved);
    KADOKA_REQUIRE(lines.size() == 2);
    KADOKA_REQUIRE(lines[0] == "search.budget_ms = 100 (defaults)");
    KADOKA_REQUIRE(lines[1] == "search.depth = 10 (override)");

    const std::string expected = effective_config_fingerprint(resolved);
    KADOKA_REQUIRE(expected.rfind("fnv1a64:", 0) == 0);
    // 段の名前だけが違い、値が同じなら fingerprint は同じ
    const auto renamed = resolve_config({{"profile", {{"search.depth", "10"}, {"search.budget_ms", "100"}}}});
    KADOKA_REQUIRE(effective_config_fingerprint(renamed) == expected);
    // 値が違えば fingerprint も違う
    const auto changed = resolve_config({{"profile", {{"search.depth", "11"}, {"search.budget_ms", "100"}}}});
    KADOKA_REQUIRE(effective_config_fingerprint(changed) != expected);
}

// 宣言されていない鍵は、どの段にあっても拒否する（#432）
void test_strict_resolution_rejects_undeclared_keys() {
    const std::set<std::string> declared{"search.depth", "search.budget_ms"};
    const auto ok = resolve_config_strict({{"defaults", {{"search.depth", "8"}}}}, declared);
    KADOKA_REQUIRE(ok.at("search.depth").value == "8");
    expect_invalid([&] {
        static_cast<void>(resolve_config_strict({{"override", {{"search.typo", "8"}}}}, declared));
    });
}

}  // namespace

int main() {
    try {
        test_later_layers_win_and_keep_their_source();
        test_conflicts_and_bad_keys_are_rejected();
        test_effective_config_dump_and_fingerprint();
        test_strict_resolution_rejects_undeclared_keys();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "config layers tests: OK\n";
    return 0;
}
