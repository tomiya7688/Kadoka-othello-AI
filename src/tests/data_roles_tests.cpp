#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/data_roles.hpp"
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

// 役割の対局は互いに重ならない。重なれば拒否する（#383）
void test_roles_are_disjoint() {
    check_role_disjoint({{DataRole::Training, {"g1", "g2"}}, {DataRole::FinalHoldout, {"g3"}}});
    expect_invalid([] {
        check_role_disjoint({{DataRole::Training, {"g1"}}, {DataRole::Benchmark, {"g1"}}});
    });
}

// 派生の成果物は親の中で最も厳しい役割を引き継ぐ（#383）
void test_derived_role_inherits_the_strictest() {
    KADOKA_REQUIRE(inherited_role({}) == DataRole::Training);
    KADOKA_REQUIRE(inherited_role({DataRole::Training, DataRole::Benchmark}) == DataRole::Benchmark);
    KADOKA_REQUIRE(inherited_role({DataRole::Tuning, DataRole::FinalHoldout, DataRole::Training}) == DataRole::FinalHoldout);
}

// 最終検証の対局は、候補の学習・調整に使われていてはならない（#383）
void test_final_holdout_is_isolated() {
    check_final_holdout_isolated({"g1", "g2"}, {"g3"});
    expect_invalid([] { check_final_holdout_isolated({"g1", "g2"}, {"g2"}); });
}

// 監査の記録は、役割ごとの件数と検査の結果（違反の内容を含む）を残す。例外にはしない（#383）
void test_leakage_audit_records_the_verdict() {
    const std::string clean = leakage_audit_json({{DataRole::Training, {"g1", "g2"}}, {DataRole::FinalHoldout, {"g3"}}},
                                                 "2026-12-09T00:00:00Z");
    KADOKA_REQUIRE(clean.find("\"verdict\":\"passed\"") != std::string::npos);
    KADOKA_REQUIRE(clean.find("{\"role\":\"training\",\"games\":2}") != std::string::npos);
    const std::string leaky = leakage_audit_json({{DataRole::Training, {"g1"}}, {DataRole::Benchmark, {"g1"}}},
                                                 "2026-12-09T00:00:00Z");
    KADOKA_REQUIRE(leaky.find("\"verdict\":\"failed\"") != std::string::npos);
    KADOKA_REQUIRE(leaky.find("game g1 appears in both") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_roles_are_disjoint();
        test_derived_role_inherits_the_strictest();
        test_final_holdout_is_isolated();
        test_leakage_audit_records_the_verdict();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "data roles tests: OK\n";
    return 0;
}
