#include "kadoka_othello/candidate_score_bundle.hpp"

#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::candidate_score;

namespace {

// 関数が指定の例外を投げることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 評価の対象になる合法手（3 手）
std::vector<Position> legal3() {
    return {Position{2, 3}, Position{3, 2}, Position{4, 5}};
}

// provenance を埋めた engine の結果
EngineResult result_of(const std::string& id, std::vector<EngineMoveValue> values, bool complete = true) {
    EngineResult r;
    r.provenance.engine_id = id;
    r.provenance.engine_version = "1.0";
    r.provenance.search_config = "depth=4";
    r.provenance.seed = 7;
    r.values = std::move(values);
    r.complete = complete;
    return r;
}

// 手と値の組
EngineMoveValue mv(Position p, double v) {
    return EngineMoveValue{p, v};
}

// 3 手すべてに値を付ける標準の結果（(2,3) が最善）
EngineResult full_a() {
    return result_of("engine_a", {mv({2, 3}, 1.0), mv({3, 2}, 0.5), mv({4, 5}, -0.25)});
}

// 別 engine。値の尺度は違うが、最善手は同じ (2,3)
EngineResult full_b() {
    return result_of("engine_b", {mv({2, 3}, 10.0), mv({3, 2}, 4.0), mv({4, 5}, 9.0)});
}

// 指定した手の regret を探す
const MoveScore& move_score(const CandidateScoreBundle& b, Position p) {
    for (const auto& m : b.moves) {
        if (m.move.row == p.row && m.move.col == p.col) return m;
    }
    throw std::runtime_error("move not found");
}

// 両 engine が全手を評価した bundle は complete になり、最善手と regret が分かる
void test_complete_bundle_has_consensus_and_regret() {
    const auto b = build_candidate_score_bundle("key1", "book-v1", {"lineage_x"}, legal3(),
                                                {full_a(), full_b()}, std::nullopt);
    KADOKA_REQUIRE(b.status == BundleStatus::Complete);
    KADOKA_REQUIRE(b.unresolved_reasons.empty());
    KADOKA_REQUIRE(b.consensus_move.has_value());
    KADOKA_REQUIRE(b.consensus_move->row == 2 && b.consensus_move->col == 3);
    KADOKA_REQUIRE(std::abs(b.agreement - 1.0) < 1e-12);
    KADOKA_REQUIRE(std::abs(b.disagreement) < 1e-12);
    // 最善手の regret は両 engine で 0
    KADOKA_REQUIRE(move_score(b, {2, 3}).regret_max == 0.0);
    // (3,2) の regret は engine_a で 0.5、engine_b で 6.0。最大は 6.0
    KADOKA_REQUIRE(std::abs(move_score(b, {3, 2}).regret_max - 6.0) < 1e-12);
    KADOKA_REQUIRE(move_score(b, {3, 2}).evaluated_engines == 2);
    // 順位は engine_a で 2 位、engine_b で 2 位（9.0 が 2 位になる手は (4,5)）
    KADOKA_REQUIRE(move_score(b, {4, 5}).ranks.size() == 2);
    KADOKA_REQUIRE(move_score(b, {4, 5}).ranks[0] == 3);
    KADOKA_REQUIRE(move_score(b, {4, 5}).ranks[1] == 2);
}

// 尺度が違う engine の raw 値を平均しない（尺度を 100 倍しても regret の順位は変わらない）
void test_raw_scale_does_not_change_rank_summary() {
    const auto base = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), full_b()}, std::nullopt);
    EngineResult scaled = full_a();
    for (auto& v : scaled.values) v.value *= 100.0;
    const auto other = build_candidate_score_bundle("k", "v", {}, legal3(), {scaled, full_b()}, std::nullopt);
    KADOKA_REQUIRE(move_score(base, {4, 5}).ranks == move_score(other, {4, 5}).ranks);
    KADOKA_REQUIRE(base.consensus_move->row == other.consensus_move->row);
}

// 1 つの engine が失敗した bundle は partial になり、理由が残る
void test_failed_engine_makes_partial() {
    EngineResult failed = result_of("engine_c", {});
    failed.failure = "timeout";
    const auto b = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), failed}, std::nullopt);
    KADOKA_REQUIRE(b.status == BundleStatus::Partial);
    bool has_reason = false;
    for (const auto& r : b.unresolved_reasons) {
        if (r == "engine_failed:engine_c") has_reason = true;
    }
    KADOKA_REQUIRE(has_reason);
    // 使える engine が 1 つなので agreement は 1 になる
    KADOKA_REQUIRE(std::abs(b.agreement - 1.0) < 1e-12);
}

// 全 engine が失敗すると unresolved になり、consensus は作らない
void test_all_failed_is_unresolved() {
    EngineResult f1 = result_of("engine_a", {});
    f1.failure = "crash";
    EngineResult f2 = result_of("engine_b", {});
    f2.failure = "crash";
    const auto b = build_candidate_score_bundle("k", "v", {}, legal3(), {f1, f2}, std::nullopt);
    KADOKA_REQUIRE(b.status == BundleStatus::Unresolved);
    KADOKA_REQUIRE(!b.consensus_move.has_value());
    KADOKA_REQUIRE(std::abs(b.disagreement - 1.0) < 1e-12);
    bool no_complete = false;
    for (const auto& r : b.unresolved_reasons) {
        if (r == "no_complete_engine") no_complete = true;
    }
    KADOKA_REQUIRE(no_complete);
}

// 一部の手しか評価していない engine は partial になり、missing_moves を残す
void test_missing_moves_is_partial() {
    EngineResult part = result_of("engine_p", {mv({2, 3}, 1.0)}, false);
    const auto b = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), part}, std::nullopt);
    KADOKA_REQUIRE(b.status == BundleStatus::Partial);
    bool missing = false;
    for (const auto& r : b.unresolved_reasons) {
        if (r == "missing_moves:engine_p") missing = true;
    }
    KADOKA_REQUIRE(missing);
}

// exact の結果は推定の regret に混ざらず、exact_result に別に残る
void test_exact_is_stored_separately() {
    EngineResult exact = result_of("exact", {mv({2, 3}, -100.0), mv({3, 2}, 100.0), mv({4, 5}, 0.0)});
    exact.exact = true;
    const auto with = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), full_b()}, exact);
    const auto without = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), full_b()}, std::nullopt);
    KADOKA_REQUIRE(with.exact_result.has_value());
    KADOKA_REQUIRE(!without.exact_result.has_value());
    for (std::size_t i = 0; i < with.moves.size(); ++i) {
        KADOKA_REQUIRE(with.moves[i].regret_max == without.moves[i].regret_max);
    }
}

// provenance が欠けた engine は拒否する
void test_missing_provenance_is_rejected() {
    EngineResult r = full_a();
    r.provenance.search_config.clear();
    expect_throw<std::invalid_argument>([&] {
        (void)build_candidate_score_bundle("k", "v", {}, legal3(), {r}, std::nullopt);
    });
}

// 同じ engine_id を 2 回入れると拒否する
void test_duplicate_engine_is_rejected() {
    expect_throw<std::invalid_argument>([&] {
        (void)build_candidate_score_bundle("k", "v", {}, legal3(), {full_a(), full_a()}, std::nullopt);
    });
}

// 合法手でない手の値、非有限の値、手の重複は拒否する
void test_invalid_values_are_rejected() {
    EngineResult illegal = result_of("e", {mv({0, 0}, 1.0)});
    expect_throw<std::invalid_argument>([&] {
        (void)build_candidate_score_bundle("k", "v", {}, legal3(), {illegal}, std::nullopt);
    });
    EngineResult nonfinite = result_of("e", {mv({2, 3}, std::nan(""))});
    expect_throw<std::invalid_argument>([&] {
        (void)build_candidate_score_bundle("k", "v", {}, legal3(), {nonfinite}, std::nullopt);
    });
    EngineResult dup = result_of("e", {mv({2, 3}, 1.0), mv({2, 3}, 2.0)});
    expect_throw<std::invalid_argument>([&] {
        (void)build_candidate_score_bundle("k", "v", {}, legal3(), {dup}, std::nullopt);
    });
}

// バッチは局面キーの昇順に並び、入力の順序に依らず同じ結果になる。例外は失敗として記録される
void test_batch_is_deterministic_and_records_failures() {
    NamedEngine good{full_a().provenance, [](const FrontierPosition&) { return full_a(); }};
    NamedEngine bad{full_b().provenance, [](const FrontierPosition&) -> EngineResult {
                        throw std::runtime_error("engine died");
                    }};
    FrontierPosition p1{"b_key", "v", {}, legal3(), ""};
    FrontierPosition p2{"a_key", "v", {"lineage"}, legal3(), ""};

    RelabelBatchReport report;
    const auto forward = run_relabel_batch({p1, p2}, {good, bad}, nullptr, &report);
    const auto backward = run_relabel_batch({p2, p1}, {good, bad}, nullptr, nullptr);
    KADOKA_REQUIRE(forward.size() == 2);
    KADOKA_REQUIRE(forward[0].position_key == "a_key");
    KADOKA_REQUIRE(backward[0].position_key == "a_key");
    KADOKA_REQUIRE(report.total == 2);
    KADOKA_REQUIRE(report.partial == 2);
    KADOKA_REQUIRE(report.complete == 0);
    // 例外の engine は failure に理由が残り、bundle は壊れない
    bool recorded = false;
    for (const auto& r : forward[0].engine_results) {
        if (r.provenance.engine_id == "engine_b" && r.failure.find("engine died") != std::string::npos) {
            recorded = true;
        }
    }
    KADOKA_REQUIRE(recorded);
}

// バッチは不正な出力（非合法手の値）を失敗として扱う
void test_batch_sanitizes_invalid_engine_output() {
    NamedEngine liar{full_b().provenance, [](const FrontierPosition&) {
                         return result_of("engine_b", {mv({0, 0}, 1.0)});
                     }};
    NamedEngine good{full_a().provenance, [](const FrontierPosition&) { return full_a(); }};
    RelabelBatchReport report;
    const auto out = run_relabel_batch({FrontierPosition{"k", "v", {}, legal3(), ""}}, {good, liar},
                                       nullptr, &report);
    KADOKA_REQUIRE(out.size() == 1);
    KADOKA_REQUIRE(out[0].status == BundleStatus::Partial);
    KADOKA_REQUIRE(report.partial == 1);
}

// exact の評価器はバッチで exact_result に入る
void test_batch_stores_exact_separately() {
    NamedEngine good{full_a().provenance, [](const FrontierPosition&) { return full_a(); }};
    NamedEngine exact{EngineProvenance{"exact", "1", "full", 0, std::nullopt},
                      [](const FrontierPosition&) {
                          EngineResult r = result_of("exact", {mv({2, 3}, 1.0), mv({3, 2}, 1.0), mv({4, 5}, 1.0)});
                          r.exact = true;
                          return r;
                      }};
    const auto out = run_relabel_batch({FrontierPosition{"k", "v", {}, legal3(), ""}}, {good}, &exact, nullptr);
    KADOKA_REQUIRE(out[0].exact_result.has_value());
    KADOKA_REQUIRE(out[0].exact_result->exact);
}

// JSON は形式と完成度を含む
void test_json_contains_status_and_format() {
    const auto b = build_candidate_score_bundle("k", "v", {}, legal3(), {full_a()}, std::nullopt);
    const std::string json = candidate_score_bundle_to_json(b);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.candidate_score_bundle.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"status\": \"complete\"") != std::string::npos);
}

}  // namespace

int main() {
    try {
        test_complete_bundle_has_consensus_and_regret();
        test_raw_scale_does_not_change_rank_summary();
        test_failed_engine_makes_partial();
        test_all_failed_is_unresolved();
        test_missing_moves_is_partial();
        test_exact_is_stored_separately();
        test_missing_provenance_is_rejected();
        test_duplicate_engine_is_rejected();
        test_invalid_values_are_rejected();
        test_batch_is_deterministic_and_records_failures();
        test_batch_sanitizes_invalid_engine_output();
        test_batch_stores_exact_separately();
        test_json_contains_status_and_format();
    } catch (const std::exception& ex) {
        std::cerr << "candidate_score_bundle_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "candidate_score_bundle_tests passed\n";
    return 0;
}
