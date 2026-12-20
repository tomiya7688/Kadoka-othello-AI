#include <functional>
#include <limits>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/manual_tuning_record.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::tuning;

namespace {

// 合成データだけを使う。実在の評価値・棋譜・個人情報は含めない
WeightConfig synthetic_base() {
    WeightConfig config;
    config.features = {
        {"alpha_weight", 0.5},
        {"beta_weight", -0.25},
        {"gamma_weight", 1.0},
    };
    return config;
}

// base から 1 つの weight だけを変えた候補（手動調整の例）
WeightConfig synthetic_candidate() {
    WeightConfig config = synthetic_base();
    config.features["beta_weight"] = -0.5;
    return config;
}

// 有効な根拠（参照と fingerprint）
TuningEvidence synthetic_evidence() {
    TuningEvidence evidence;
    evidence.benchmark_ref = "synthetic-benchmark-001";
    evidence.benchmark_fingerprint = "fnv1a64:0123456789abcdef";
    evidence.league_ref = "synthetic-league-001";
    evidence.league_fingerprint = "fnv1a64:fedcba9876543210";
    return evidence;
}

// 有効な作成時の入力
TuningMeta synthetic_meta() {
    TuningMeta meta;
    meta.record_id = "synthetic_record_1";
    meta.rationale = "合成データ: beta の影響を弱める";
    meta.recorded_at = "2026-12-20T10:00:00Z";
    meta.evidence = synthetic_evidence();
    meta.decision = "rejected";
    meta.git_commit = "abcdef1234";
    return meta;
}

// 例外が出ることを確かめる。出なければ失敗
void expect_invalid(const std::function<void()>& action, const std::string& label) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    if (!thrown) {
        throw std::runtime_error("期待した拒否が起きなかった: " + label);
    }
}

void test_valid_record_is_built_and_verified() {
    const WeightConfig base = synthetic_base();
    const WeightConfig candidate = synthetic_candidate();
    const TuningChangeRecord record = build_tuning_change_record(base, candidate, synthetic_meta());
    KADOKA_REQUIRE(record.origin == kManualOrigin);
    KADOKA_REQUIRE(record.base_fingerprint == weight_config_fingerprint(base));
    KADOKA_REQUIRE(record.candidate_fingerprint == weight_config_fingerprint(candidate));
    KADOKA_REQUIRE(record.base_fingerprint != record.candidate_fingerprint);
    validate_tuning_change_record(record, base, candidate);
}

void test_diff_lists_only_changed_features_in_order() {
    const std::vector<WeightChange> changes = compute_weight_diff(synthetic_base(), synthetic_candidate());
    KADOKA_REQUIRE(changes.size() == 1);
    KADOKA_REQUIRE(changes[0].feature == "beta_weight");
    KADOKA_REQUIRE(changes[0].before == -0.25);
    KADOKA_REQUIRE(changes[0].after == -0.5);

    // 同じ内容同士の差分は空。ただし記録の作成では変更なしとして拒否される
    KADOKA_REQUIRE(compute_weight_diff(synthetic_base(), synthetic_base()).empty());
    expect_invalid([] { (void)build_tuning_change_record(synthetic_base(), synthetic_base(), synthetic_meta()); },
                   "変更なしの記録");
}

void test_fingerprint_is_stable_and_content_bound() {
    const std::string first = weight_config_fingerprint(synthetic_base());
    KADOKA_REQUIRE(first == weight_config_fingerprint(synthetic_base()));
    KADOKA_REQUIRE(first != weight_config_fingerprint(synthetic_candidate()));
    KADOKA_REQUIRE(first.rfind("fnv1a64:", 0) == 0);
}

void test_schema_violations_are_rejected() {
    WeightConfig wrong_format = synthetic_base();
    wrong_format.format = "kadoka.evaluator.linear.v0";
    expect_invalid([&] { validate_weight_config(wrong_format); }, "format 違い");

    WeightConfig empty = synthetic_base();
    empty.features.clear();
    expect_invalid([&] { validate_weight_config(empty); }, "features が空");

    WeightConfig nan_value = synthetic_base();
    nan_value.features["alpha_weight"] = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { validate_weight_config(nan_value); }, "NaN");

    WeightConfig too_large = synthetic_base();
    too_large.features["alpha_weight"] = kMaxAbsWeight + 1.0;
    expect_invalid([&] { validate_weight_config(too_large); }, "上限超過");

    WeightConfig bad_name = synthetic_base();
    bad_name.features["Bad-Name"] = 0.1;
    expect_invalid([&] { validate_weight_config(bad_name); }, "feature 名の形式違い");

    // 候補の feature 集合が違うのは、手動調整の範囲外として拒否する
    WeightConfig added = synthetic_candidate();
    added.features["delta_weight"] = 0.2;
    expect_invalid([&] { (void)compute_weight_diff(synthetic_base(), added); }, "feature の追加");
}

void test_missing_record_items_are_rejected() {
    const WeightConfig base = synthetic_base();
    const WeightConfig candidate = synthetic_candidate();
    const TuningChangeRecord good = build_tuning_change_record(base, candidate, synthetic_meta());

    TuningChangeRecord no_rationale = good;
    no_rationale.rationale.clear();
    expect_invalid([&] { validate_tuning_change_record(no_rationale, base, candidate); }, "理由の欠落");

    TuningChangeRecord no_benchmark = good;
    no_benchmark.evidence.benchmark_ref.clear();
    expect_invalid([&] { validate_tuning_change_record(no_benchmark, base, candidate); }, "benchmark 参照の欠落");

    TuningChangeRecord no_league = good;
    no_league.evidence.league_fingerprint = "not-a-fingerprint";
    expect_invalid([&] { validate_tuning_change_record(no_league, base, candidate); }, "League 結果の形式違い");

    TuningChangeRecord no_decision = good;
    no_decision.decision = "maybe";
    expect_invalid([&] { validate_tuning_change_record(no_decision, base, candidate); }, "採否の欠落");

    TuningChangeRecord no_commit = good;
    no_commit.git_commit.clear();
    expect_invalid([&] { validate_tuning_change_record(no_commit, base, candidate); }, "commit の欠落");

    TuningChangeRecord no_time = good;
    no_time.recorded_at = "2026/12/20";
    expect_invalid([&] { validate_tuning_change_record(no_time, base, candidate); }, "日時の形式違い");
}

void test_tampered_record_is_rejected() {
    const WeightConfig base = synthetic_base();
    const WeightConfig candidate = synthetic_candidate();
    const TuningChangeRecord good = build_tuning_change_record(base, candidate, synthetic_meta());

    TuningChangeRecord changed_value = good;
    changed_value.changes[0].after = -0.75;
    expect_invalid([&] { validate_tuning_change_record(changed_value, base, candidate); }, "差分の改ざん");

    TuningChangeRecord wrong_candidate = good;
    wrong_candidate.candidate_fingerprint = weight_config_fingerprint(base);
    expect_invalid([&] { validate_tuning_change_record(wrong_candidate, base, candidate); }, "candidate の取り違え");

    // 自動探索の結果は、origin を書き換えても manual として受け付けない
    TuningChangeRecord optimizer_origin = good;
    optimizer_origin.origin = "optimizer";
    expect_invalid([&] { validate_tuning_change_record(optimizer_origin, base, candidate); }, "optimizer 由来");
}

void test_serialization_has_fixed_keys_and_escapes_text() {
    TuningMeta meta = synthetic_meta();
    meta.rationale = "引用符 \" と改行\n を含む合成メモ";
    const TuningChangeRecord record = build_tuning_change_record(synthetic_base(), synthetic_candidate(), meta);
    const std::string text = serialize_tuning_change_record(record);
    KADOKA_REQUIRE(text.find("\"origin\":\"manual\"") != std::string::npos);
    KADOKA_REQUIRE(text.find("\"feature\":\"beta_weight\"") != std::string::npos);
    KADOKA_REQUIRE(text.find("\\\"") != std::string::npos);
    KADOKA_REQUIRE(text.find("\\n") != std::string::npos);
    KADOKA_REQUIRE(text.find('\n') == std::string::npos);
    KADOKA_REQUIRE(serialize_tuning_change_record(record) == text);
}

}  // namespace

int main() {
    try {
        test_valid_record_is_built_and_verified();
        test_diff_lists_only_changed_features_in_order();
        test_fingerprint_is_stable_and_content_bound();
        test_schema_violations_are_rejected();
        test_missing_record_items_are_rejected();
        test_tampered_record_is_rejected();
        test_serialization_has_fixed_keys_and_escapes_text();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "manual tuning record tests: OK\n";
    return 0;
}
