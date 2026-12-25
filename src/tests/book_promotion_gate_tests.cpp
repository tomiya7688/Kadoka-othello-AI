#include "kadoka_othello/book_promotion_gate.hpp"

#include <cmath>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>

#include "test_support.hpp"

using namespace kadoka::othello::book_gate;
using kadoka::othello::dan_gate::MatchStat;

namespace {

// 勝ち・引き分け・負けから対戦成績を作る
MatchStat stat(std::size_t wins, std::size_t draws, std::size_t losses) {
    MatchStat s;
    s.wins = wins;
    s.draws = draws;
    s.losses = losses;
    s.games = wins + draws + losses;
    return s;
}

// 報告に、指定した理由コードが含まれるかを返す
bool has_reason(const BookGateReport& report, const std::string& reason) {
    for (const auto& f : report.failed) {
        if (f == reason) return true;
    }
    return false;
}

// テスト用の既定 profile。p95 の上限は 1000us
BookGateProfile default_profile() {
    BookGateProfile profile;
    profile.max_p95_think_us = 1000.0;
    return profile;
}

// route の基準の成績。得点率 0.50・非命中の後 0.50・大悪手率 0.10
RouteStats base_route() {
    RouteStats r;
    r.games = 100;
    r.score_rate = 0.50;
    r.book_coverage = 0.40;
    r.mean_book_plies = 8.0;
    r.first_offbook_rate = 0.30;
    r.offbook_games = 40;
    r.offbook_score_rate = 0.50;
    r.major_blunder_rate = 0.10;
    r.mean_disc_diff = 0.0;
    return r;
}

// 候補の route の成績。得点率を上げ、大悪手は増やさない
RouteStats improved_route() {
    RouteStats r = base_route();
    r.score_rate = 0.54;
    r.offbook_score_rate = 0.52;
    r.major_blunder_rate = 0.09;
    r.book_coverage = 0.46;
    return r;
}

// 必須 route を全部持つ証拠を作る。候補は全 route で改善し、holdout frontier は 0.56、global は 0.50
BookEvidence full_evidence(const BookGateProfile& profile) {
    BookEvidence e;
    e.pinned_champion_checksum = "sha256:" + std::string(64, 'a');
    e.pinned_candidate_checksum = "sha256:" + std::string(64, 'b');
    e.loaded_champion_checksum = e.pinned_champion_checksum;
    e.loaded_candidate_checksum = e.pinned_candidate_checksum;
    e.champion_fallback_id = "fallback-v1";
    e.candidate_fallback_id = "fallback-v1";
    for (const auto& route : profile.required_routes) {
        e.champion_routes[route] = base_route();
        e.candidate_routes[route] = improved_route();
    }
    e.frontier_holdout = stat(120, 0, 80);  // 0.60（200 局）は 0.5 + 0.02 を超える
    e.training_positions = {"train-1", "train-2"};
    e.holdout_positions = {"hold-1", "hold-2"};
    e.global_benchmark = stat(50, 0, 50);  // 0.50
    e.p95_think_us = 500.0;
    return e;
}

// 証拠を検査する。合格を前提とした既定の証拠が合格することを確かめる
void test_passing_evidence_is_promotable() {
    const auto profile = default_profile();
    const auto report = evaluate_book_promotion_gate(profile, full_evidence(profile));
    KADOKA_REQUIRE(report.promotable);
    KADOKA_REQUIRE(report.failed.empty());
    KADOKA_REQUIRE(report.profile_version == kBookPromotionGateVersion);
    KADOKA_REQUIRE(to_promotion_reasons(report).size() == 1);
    KADOKA_REQUIRE(to_promotion_reasons(report)[0] == "book_gate:passed");
}

// 実行で読んだ Book の版が固定した版と違えば version_unpinned で拒否する
void test_loaded_book_must_match_pinned_version() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.loaded_candidate_checksum = "sha256:" + std::string(64, 'c');
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "version_unpinned"));
}

// 固定の checksum が空なら、一致していても拒否する（版の固定が無い）
void test_empty_pinned_checksum_is_rejected() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.pinned_champion_checksum.clear();
    e.loaded_champion_checksum.clear();
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "version_unpinned"));
}

// fallback model の識別子が無ければ拒否する（Book と model の版を分けて追う）
void test_fallback_must_be_recorded() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_fallback_id.clear();
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "fallback_unrecorded"));
}

// holdout frontier の局面が学習に使われていれば拒否する
void test_holdout_must_not_leak_into_training() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.training_positions.insert("hold-2");
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "holdout_leaked"));
}

// 全体の平均が良くても、1 つの route が下がれば route_regressed で拒否する
void test_route_regression_is_not_hidden_by_average() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["飛び出し牛"].score_rate = 0.40;  // Champion の 0.50 から 0.10 低い
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "route_regressed"));
    bool found = false;
    for (const auto& c : report.checks) {
        if (c.name == "route_score" && c.route == "飛び出し牛" && !c.passed) found = true;
    }
    KADOKA_REQUIRE(found);
}

// 非命中の後（fallback の対局）の得点率が下がれば offbook_regressed で拒否する
void test_offbook_score_regression_is_rejected() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["野うさぎ"].offbook_score_rate = 0.40;
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "offbook_regressed"));
}

// 非命中の後の対局が少なければ、比べられないので insufficient_evidence にする
void test_few_offbook_games_is_insufficient() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["牛定石"].offbook_games = 5;
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// route ごとの大悪手率が増えれば、全体が良くても拒否する
void test_route_blunder_increase_is_rejected() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["先行対牛"].major_blunder_rate = 0.12;
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "route_blunder_increased"));
}

// coverage だけが増え、holdout frontier の得点率が 0.5 を超えなければ拒否する
void test_coverage_gain_without_score_gain_is_rejected() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    // route の得点率は下がらないが、coverage だけが増え、holdout frontier の得点率は 0.48 に下がる
    for (auto& entry : e.candidate_routes) {
        entry.second.score_rate = 0.50;
        entry.second.offbook_score_rate = 0.50;
        entry.second.major_blunder_rate = 0.10;
        entry.second.book_coverage = 0.60;
    }
    e.frontier_holdout = stat(96, 0, 104);  // 0.48（200 局）
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "coverage_without_score_gain"));
    KADOKA_REQUIRE(has_reason(report, "frontier_not_improved"));
}

// holdout frontier で改善が見えなければ frontier_not_improved で拒否する
void test_frontier_must_improve() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.frontier_holdout = stat(102, 0, 98);  // 0.51 < 0.52（200 局）
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "frontier_not_improved"));
}

// holdout frontier の対局数が足りなければ insufficient_evidence にする
void test_small_holdout_is_insufficient() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.frontier_holdout = stat(6, 0, 4);
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// 必須 route が無ければ insufficient_evidence で拒否する
void test_missing_required_route_is_insufficient() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes.erase("牛定石");
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "insufficient_evidence"));
}

// global fallback benchmark の退行は global_regressed で拒否する
void test_global_regression_is_rejected() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.global_benchmark = stat(45, 0, 55);  // 0.45 < 0.5 - 0.02
    const auto report = evaluate_book_promotion_gate(profile, e);
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "global_regressed"));
}

// p95 思考時間が上限を超えれば、未計測は計測が無いことを理由にする
void test_latency_reasons() {
    const auto profile = default_profile();
    auto over = full_evidence(profile);
    over.p95_think_us = 2000.0;
    const auto report_over = evaluate_book_promotion_gate(profile, over);
    KADOKA_REQUIRE(!report_over.promotable);
    KADOKA_REQUIRE(has_reason(report_over, "latency_over_budget"));

    auto missing = full_evidence(profile);
    missing.p95_think_us.reset();
    const auto report_missing = evaluate_book_promotion_gate(profile, missing);
    KADOKA_REQUIRE(!report_missing.promotable);
    KADOKA_REQUIRE(has_reason(report_missing, "latency_unmeasured"));
}

// 上限が未設定なら、計測があっても latency は通さない（計測前は通さない）
void test_latency_without_budget_fails_closed() {
    BookGateProfile profile;  // max_p95_think_us は未設定
    const auto report = evaluate_book_promotion_gate(profile, full_evidence(profile));
    KADOKA_REQUIRE(!report.promotable);
    KADOKA_REQUIRE(has_reason(report, "latency_unmeasured"));
}

// 閾値が不正な profile は例外にする
void test_invalid_profile_throws() {
    bool threw = false;
    try {
        BookGateProfile profile = default_profile();
        profile.min_frontier_gain = std::numeric_limits<double>::quiet_NaN();
        validate_book_gate_profile(profile);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    threw = false;
    try {
        BookGateProfile profile = default_profile();
        profile.required_routes = {"牛定石", "牛定石"};
        validate_book_gate_profile(profile);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    threw = false;
    try {
        BookGateProfile profile = default_profile();
        profile.max_p95_think_us = 0.0;
        validate_book_gate_profile(profile);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 対戦成績の内訳が games と一致しなければ例外にする
void test_inconsistent_match_stat_throws() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.global_benchmark.games = 99;
    bool threw = false;
    try {
        static_cast<void>(evaluate_book_promotion_gate(profile, e));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 割合が範囲外の route は例外にする
void test_invalid_route_rate_throws() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["牛定石"].major_blunder_rate = 1.5;
    bool threw = false;
    try {
        static_cast<void>(evaluate_book_promotion_gate(profile, e));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// JSON に版・format・理由コードが残り、棄却時は reasons に book_gate: の理由が並ぶ
void test_json_and_reasons_are_machine_readable() {
    const auto profile = default_profile();
    auto e = full_evidence(profile);
    e.candidate_routes["牛定石"].score_rate = 0.40;
    const auto report = evaluate_book_promotion_gate(profile, e);
    const auto json = book_gate_report_to_json(report);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.book_promotion_gate.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"promotable\": false") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"route_regressed\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"route\": \"牛定石\"") != std::string::npos);
    const auto reasons = to_promotion_reasons(report);
    KADOKA_REQUIRE(!reasons.empty());
    KADOKA_REQUIRE(reasons[0] == "book_gate:route_regressed");
}

}  // namespace

int main() {
    try {
        test_passing_evidence_is_promotable();
        test_loaded_book_must_match_pinned_version();
        test_empty_pinned_checksum_is_rejected();
        test_fallback_must_be_recorded();
        test_holdout_must_not_leak_into_training();
        test_route_regression_is_not_hidden_by_average();
        test_offbook_score_regression_is_rejected();
        test_few_offbook_games_is_insufficient();
        test_route_blunder_increase_is_rejected();
        test_coverage_gain_without_score_gain_is_rejected();
        test_frontier_must_improve();
        test_small_holdout_is_insufficient();
        test_missing_required_route_is_insufficient();
        test_global_regression_is_rejected();
        test_latency_reasons();
        test_latency_without_budget_fails_closed();
        test_invalid_profile_throws();
        test_inconsistent_match_stat_throws();
        test_invalid_route_rate_throws();
        test_json_and_reasons_are_machine_readable();
    } catch (const std::exception& ex) {
        std::cerr << "book_promotion_gate_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "book_promotion_gate_tests passed\n";
    return 0;
}
