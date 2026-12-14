#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/promotion_gate.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ArtifactEnvelope named(const std::string& name, ArtifactType type, std::vector<ArtifactRef> parents = {}) {
    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.test_artifact";
    envelope.schema_version = 1;
    envelope.type = type;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = fingerprint_bytes("code");
    envelope.config_fingerprint = fingerprint_bytes(name);
    envelope.rules_identity = {RulesetIdentity{}};
    envelope.board_size = 8;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

ArtifactRef ref(const ArtifactEnvelope& envelope) {
    return ArtifactRef{envelope.type, envelope.fingerprint, std::nullopt};
}

ExecutionEnvironment environment(const std::string& cpu) {
    ExecutionEnvironment env;
    env.os = "linux-6";
    env.arch = "x86_64";
    env.compiler = "gcc-13";
    env.build_type = "Release";
    env.cpu_model = cpu;
    env.logical_cpus = 4;
    return env;
}

// 全ての確認が通る入力を作り、それぞれの失敗を1つずつ仕込んで確かめる（#383・#398・#430）
PromotionGateInput passing_input(const ArtifactEnvelope& candidate, const ArtifactEnvelope& decision) {
    PromotionGateInput input;
    input.envelopes = {decision, candidate};
    input.decision_fingerprint = decision.fingerprint;
    input.candidate_fingerprint = candidate.fingerprint;
    input.required_types = {ArtifactType::Model};
    input.training_and_tuning_games = {"g1", "g2"};
    input.final_holdout_games = {"g9"};
    input.fast_profile = false;
    input.expected_environment = environment("model-a");
    input.actual_environment = environment("model-a");
    return input;
}

void test_gate_passes_and_reports_each_failure() {
    const ArtifactEnvelope dataset = named("gate-data", ArtifactType::Dataset);
    const ArtifactEnvelope candidate = named("gate-candidate", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope other = named("gate-other", ArtifactType::Model, {ref(dataset)});
    const ArtifactEnvelope decision =
        named("gate-decision", ArtifactType::PromotionDecision, {ref(candidate), ref(other)});
    // 判定の系譜は、候補の親（dataset）を含む。候補の系譜の検査は decision から辿る
    PromotionGateInput input = passing_input(candidate, decision);
    input.envelopes.push_back(dataset);
    input.envelopes.push_back(other);
    const PromotionGateReport ok = evaluate_promotion_gate(input);
    KADOKA_REQUIRE(ok.passed);
    KADOKA_REQUIRE(ok.failed_checks.empty());

    // 隔離が破れれば、その確認だけが失敗する（他の確認は続けて行う）
    PromotionGateInput leaked = input;
    leaked.final_holdout_games = {"g1"};
    const PromotionGateReport leaky = evaluate_promotion_gate(leaked);
    KADOKA_REQUIRE(!leaky.passed);
    KADOKA_REQUIRE(leaky.failed_checks.size() == 1);
    KADOKA_REQUIRE(leaky.failed_checks[0].rfind("holdout:", 0) == 0);

    // 候補でないものを昇格させようとすると、対象の確認が失敗する
    PromotionGateInput wrong = input;
    wrong.candidate_fingerprint = fingerprint_bytes("not-evaluated");
    const PromotionGateReport bad_target = evaluate_promotion_gate(wrong);
    KADOKA_REQUIRE(!bad_target.passed);
    KADOKA_REQUIRE(bad_target.failed_checks[0].rfind("target:", 0) == 0);

    // 必要な種類が無ければ系譜の確認が失敗する
    PromotionGateInput missing = input;
    missing.required_types = {ArtifactType::Benchmark};
    const PromotionGateReport no_lineage = evaluate_promotion_gate(missing);
    KADOKA_REQUIRE(!no_lineage.passed);
    KADOKA_REQUIRE(no_lineage.failed_checks[0].rfind("lineage:", 0) == 0);

    // fast profile で環境が違えば失敗。違う環境でも fast profile でなければ警告だけ
    PromotionGateInput fast = input;
    fast.fast_profile = true;
    fast.actual_environment = environment("model-b");
    const PromotionGateReport fast_fail = evaluate_promotion_gate(fast);
    KADOKA_REQUIRE(!fast_fail.passed);
    KADOKA_REQUIRE(fast_fail.failed_checks[0].rfind("environment:", 0) == 0);
    PromotionGateInput slow = fast;
    slow.fast_profile = false;
    const PromotionGateReport slow_ok = evaluate_promotion_gate(slow);
    KADOKA_REQUIRE(slow_ok.passed);
    KADOKA_REQUIRE(slow_ok.warnings.size() == 1);
}

}  // namespace

int main() {
    try {
        test_gate_passes_and_reports_each_failure();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "promotion gate tests: OK\n";
    return 0;
}
