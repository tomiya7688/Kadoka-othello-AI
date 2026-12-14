#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>

#include "kadoka_othello/metric_registry.hpp"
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

// 登録簿は、名前空間・名前・版の組が重複せず、全て検査を通る（#413）
void test_builtin_registry_is_unique_and_valid() {
    std::set<std::string> keys;
    for (const MetricDescriptor& descriptor : builtin_metric_registry()) {
        validate_metric_descriptor(descriptor);
        KADOKA_REQUIRE(keys.insert(metric_key(descriptor)).second);
    }
    KADOKA_REQUIRE(keys.count("ai.time.total_ai_think_us@v1") == 1);
}

// 単位・版・名前が違う指標は比べられない。理由を返す（#413）
void test_units_and_versions_block_comparison() {
    const MetricDescriptor think{"ai.time", "total_ai_think_us", "us", 1, true};
    MetricDescriptor other_unit = think;
    other_unit.unit = "ms";
    KADOKA_REQUIRE(comparability_problem(think, think, true).empty());
    KADOKA_REQUIRE(comparability_problem(think, other_unit, true).find("unit differs") != std::string::npos);
    MetricDescriptor newer = think;
    newer.version = 2;
    KADOKA_REQUIRE(comparability_problem(think, newer, true).find("version") != std::string::npos);
    const MetricDescriptor nodes{"ai.search", "total_nodes", "nodes", 1, false};
    KADOKA_REQUIRE(comparability_problem(think, nodes, true).find("different metrics") != std::string::npos);
}

// 家族をまたぐ比較は、両方が許す指標だけ通す（時間は許し、ノード数は許さない）（#413）
void test_cross_family_comparison_is_limited() {
    const MetricDescriptor think{"ai.time", "total_ai_think_us", "us", 1, true};
    const MetricDescriptor nodes{"ai.search", "total_nodes", "nodes", 1, false};
    KADOKA_REQUIRE(comparability_problem(think, think, false).empty());
    KADOKA_REQUIRE(comparability_problem(nodes, nodes, false).find("across search families") != std::string::npos);
    KADOKA_REQUIRE(comparability_problem(nodes, nodes, true).empty());
}

// 名前空間・名前・単位・版の宣言の規則（#413）
void test_descriptor_rules_are_enforced() {
    MetricDescriptor bad_name{"ai.time", "Total-Time", "us", 1, true};
    expect_invalid([&] { validate_metric_descriptor(bad_name); });
    MetricDescriptor no_unit{"ai.time", "total", "", 1, true};
    expect_invalid([&] { validate_metric_descriptor(no_unit); });
    MetricDescriptor no_version{"ai.time", "total", "us", 0, true};
    expect_invalid([&] { validate_metric_descriptor(no_version); });
    MetricDescriptor no_namespace{"", "total", "us", 1, true};
    expect_invalid([&] { validate_metric_descriptor(no_namespace); });
}

// 家族をまたぐ比較で使えない指標は、report に警告として出る（#413）
void test_cross_family_warnings_name_each_metric() {
    const std::vector<MetricDescriptor> registry = builtin_metric_registry();
    KADOKA_REQUIRE(comparison_warnings(registry, true).empty());
    const std::vector<std::string> warnings = comparison_warnings(registry, false);
    // 時間の2つは許し、ノード数などの4つは警告にする
    KADOKA_REQUIRE(warnings.size() == 4);
    KADOKA_REQUIRE(warnings[0].find("ai.search.total_nodes@v1") != std::string::npos);
}

// リーグの記録の項目名は、登録簿の指標に対応する（既存の診断との対応・#413）
void test_league_fields_map_to_registry() {
    const auto think = league_metric_for_field("total_ai_think_us");
    KADOKA_REQUIRE(think.has_value());
    KADOKA_REQUIRE(think->unit == "us");
    KADOKA_REQUIRE(!league_metric_for_field("not_a_metric").has_value());
    for (const MetricDescriptor& metric : builtin_metric_registry()) {
        KADOKA_REQUIRE(league_metric_for_field(metric.name).has_value());
    }
}

// 報告の行は単位を含み、家族をまたぐ比較の警告を続け、負・NaN・Inf の値は拒否する（#413）
void test_metric_report_lines_carry_units_and_warnings() {
    const MetricReading think{MetricDescriptor{"ai.time", "total_ai_think_us", "us", 1, true}, 1500.0};
    const MetricReading nodes{MetricDescriptor{"ai.search", "total_nodes", "nodes", 1, false}, 42.0};
    const std::vector<std::string> same = metric_report_lines({think, nodes}, true);
    KADOKA_REQUIRE(same.size() == 2);
    KADOKA_REQUIRE(same[0].find("us") != std::string::npos);
    const std::vector<std::string> across = metric_report_lines({think, nodes}, false);
    KADOKA_REQUIRE(across.size() == 3);
    KADOKA_REQUIRE(across[2].find("warning") != std::string::npos);
    MetricReading broken = think;
    broken.value = std::nan("");
    expect_invalid([&] { static_cast<void>(metric_report_lines({broken}, true)); });
    broken.value = -1.0;
    expect_invalid([&] { static_cast<void>(metric_report_lines({broken}, true)); });
}

}  // namespace

int main() {
    try {
        test_builtin_registry_is_unique_and_valid();
        test_units_and_versions_block_comparison();
        test_cross_family_comparison_is_limited();
        test_descriptor_rules_are_enforced();
        test_cross_family_warnings_name_each_metric();
        test_league_fields_map_to_registry();
        test_metric_report_lines_carry_units_and_warnings();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "metric registry tests: OK\n";
    return 0;
}
