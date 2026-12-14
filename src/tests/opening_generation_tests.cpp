#include "kadoka_othello/opening_generation.hpp"

#include <exception>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello::opening_generation;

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

// テスト用の世代の設定。executor の挙動と呼び出し回数を記録する
struct Harness {
    std::map<StageKind, int> calls;
    bool fail_relabel{false};
    bool promotable{true};
    std::size_t frontier{5};
    std::string seed{"sha256:seed"};
    std::string config{"sha256:config"};
    std::string code{"code-1"};
};

// 段階の executor。出力の checksum は種類と入力から決まる（決定的）
StagePlan stage(StageKind kind, bool optional, Harness& h) {
    StagePlan p;
    p.kind = kind;
    p.optional = optional;
    p.run = [kind, &h](const StageInput& input) {
        ++h.calls[kind];
        if (kind == StageKind::Relabel && h.fail_relabel) {
            throw std::runtime_error("engine crashed");
        }
        StageOutput out;
        out.artifact_checksum = "out:" + stage_kind_name(kind) + ":" +
                                (input.input_checksums.empty() ? "root" : input.input_checksums.front());
        out.summary = stage_kind_name(kind);
        if (kind == StageKind::Mine) out.frontier_count = h.frontier;
        if (kind == StageKind::Gate) out.promotable = h.promotable;
        if (kind == StageKind::BuildBundle) out.seed_checksum = h.seed;
        return out;
    };
    return p;
}

// 全段階の計画（train は任意段として含める）
std::vector<StagePlan> full_plan(Harness& h) {
    return {
        stage(StageKind::Collect, false, h),
        stage(StageKind::Aggregate, false, h),
        stage(StageKind::Mine, false, h),
        stage(StageKind::Relabel, false, h),
        stage(StageKind::WorstReplyAudit, false, h),
        stage(StageKind::Propose, false, h),
        stage(StageKind::Train, true, h),
        stage(StageKind::BuildBundle, false, h),
        stage(StageKind::Benchmark, false, h),
        stage(StageKind::Gate, false, h),
        stage(StageKind::Promote, true, h),
    };
}

// 指定の段階の記録を探す
const StageRecord& record_of(const GenerationRun& run, StageKind kind) {
    for (const auto& r : run.records) {
        if (r.kind == kind) return r;
    }
    throw std::runtime_error("record not found");
}

// 1 回の世代が最後まで通り、champion が更新される（E2E）
void test_one_end_to_end_generation() {
    Harness h;
    ArtifactStore store;
    const GenerationRun run = run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(run.decision == "accepted");
    KADOKA_REQUIRE(run.champion_changed);
    KADOKA_REQUIRE(run.records.size() == 11);
    for (const auto& r : run.records) KADOKA_REQUIRE(r.state == StageState::Succeeded);
    KADOKA_REQUIRE(run.frontier_count == 5);
    KADOKA_REQUIRE(run.coverage == "covered");
    const std::string json = generation_run_to_json(run);
    KADOKA_REQUIRE(json.find("\"format\": \"kadoka.generation_manifest.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"champion_changed\": true") != std::string::npos);
}

// 途中で落ちた世代は champion を変えず、再実行で成功済みの段階を再利用して完了する
void test_interrupted_run_resumes_without_rerunning_succeeded() {
    Harness h;
    ArtifactStore store;
    h.fail_relabel = true;
    const GenerationRun first = run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(!first.champion_changed);
    KADOKA_REQUIRE(first.decision == "failed");
    KADOKA_REQUIRE(record_of(first, StageKind::Relabel).state == StageState::Failed);
    KADOKA_REQUIRE(record_of(first, StageKind::Promote).state == StageState::Blocked);
    KADOKA_REQUIRE(h.calls[StageKind::Collect] == 1);

    h.fail_relabel = false;
    const GenerationRun second = run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(second.decision == "accepted");
    KADOKA_REQUIRE(second.champion_changed);
    KADOKA_REQUIRE(record_of(second, StageKind::Collect).reused);
    KADOKA_REQUIRE(record_of(second, StageKind::Mine).reused);
    KADOKA_REQUIRE(!record_of(second, StageKind::Relabel).reused);
    // 成功済みの collect は再実行されていない
    KADOKA_REQUIRE(h.calls[StageKind::Collect] == 1);
    KADOKA_REQUIRE(h.calls[StageKind::Relabel] == 2);
}

// ゲートが不合格なら promote は実行されず、champion は変わらない（rejected candidate path）
void test_rejected_candidate_never_promotes() {
    Harness h;
    h.promotable = false;
    ArtifactStore store;
    const GenerationRun run = run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(run.decision == "rejected");
    KADOKA_REQUIRE(!run.champion_changed);
    KADOKA_REQUIRE(record_of(run, StageKind::Promote).failure == "gate_rejected");
    KADOKA_REQUIRE(h.calls[StageKind::Promote] == 0);
}

// gate の段階が無い計画では promote はされない（no automatic promotion without gate）
void test_promote_requires_gate_stage() {
    Harness h;
    std::vector<StagePlan> plan = {stage(StageKind::Collect, false, h), stage(StageKind::Promote, true, h)};
    ArtifactStore store;
    const GenerationRun run = run_generation(plan, store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(!run.champion_changed);
    KADOKA_REQUIRE(record_of(run, StageKind::Promote).failure == "gate_missing");
    KADOKA_REQUIRE(h.calls[StageKind::Promote] == 0);
}

// dry-run は最後まで計画し、promote だけを省く
void test_dry_run_skips_promote() {
    Harness h;
    ArtifactStore store;
    const GenerationRun run = run_generation(full_plan(h), store, h.config, h.code, h.seed, true);
    KADOKA_REQUIRE(run.decision == "dry_run");
    KADOKA_REQUIRE(!run.champion_changed);
    KADOKA_REQUIRE(record_of(run, StageKind::Promote).state == StageState::Skipped);
    KADOKA_REQUIRE(record_of(run, StageKind::Gate).state == StageState::Succeeded);
    KADOKA_REQUIRE(h.calls[StageKind::Promote] == 0);
}

// frontier が 0 件でも audit は実行され、coverage は unverified になる（完全とは判定しない）
void test_no_frontier_still_audits_and_is_not_complete() {
    Harness h;
    h.frontier = 0;
    ArtifactStore store;
    const GenerationRun run = run_generation(full_plan(h), store, h.config, h.code, h.seed, true);
    KADOKA_REQUIRE(h.calls[StageKind::WorstReplyAudit] == 1);
    KADOKA_REQUIRE(run.frontier_count == 0);
    KADOKA_REQUIRE(run.coverage == "unverified");
}

// seed が config と違う bundle は失敗し、昇格されない（seed route remains fixed）
void test_seed_route_change_fails_closed() {
    Harness h;
    h.seed = "sha256:seed-a";
    ArtifactStore store;
    Harness other = h;
    other.seed = "sha256:seed-b";
    auto plan = full_plan(other);
    const GenerationRun run = run_generation(plan, store, h.config, h.code, "sha256:seed-a", false);
    KADOKA_REQUIRE(record_of(run, StageKind::BuildBundle).failure == "seed_route_changed");
    KADOKA_REQUIRE(!run.champion_changed);
}

// 同じ入力の stage_id は同じ値になり、設定が変われば変わる
void test_stage_ids_are_content_addressed() {
    const std::string a = stage_id_of(StageKind::Mine, {"x"}, "cfg", "code-1");
    const std::string b = stage_id_of(StageKind::Mine, {"x"}, "cfg", "code-1");
    const std::string c = stage_id_of(StageKind::Mine, {"x"}, "cfg-2", "code-1");
    KADOKA_REQUIRE(a == b);
    KADOKA_REQUIRE(a != c);
    KADOKA_REQUIRE(a.rfind("sha256:", 0) == 0);
}

// 成功した世代を同じ store で再度回すと、すべて再利用され champion は変わらない
void test_rerun_of_completed_generation_is_idempotent() {
    Harness h;
    ArtifactStore store;
    (void)run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    const GenerationRun again = run_generation(full_plan(h), store, h.config, h.code, h.seed, false);
    KADOKA_REQUIRE(!again.champion_changed);
    KADOKA_REQUIRE(again.decision == "accepted_previously");
    for (const auto& r : again.records) {
        if (r.kind != StageKind::Promote) KADOKA_REQUIRE(r.reused);
    }
    KADOKA_REQUIRE(h.calls[StageKind::Relabel] == 1);
}

// promote が最後でない計画と、空の計画は拒否する
void test_invalid_plans_are_rejected() {
    Harness h;
    ArtifactStore store;
    expect_throw<std::invalid_argument>([&] {
        (void)run_generation({}, store, h.config, h.code, h.seed, false);
    });
    expect_throw<std::invalid_argument>([&] {
        (void)run_generation({stage(StageKind::Promote, true, h), stage(StageKind::Collect, false, h)},
                             store, h.config, h.code, h.seed, false);
    });
}

}  // namespace

int main() {
    try {
        test_one_end_to_end_generation();
        test_interrupted_run_resumes_without_rerunning_succeeded();
        test_rejected_candidate_never_promotes();
        test_promote_requires_gate_stage();
        test_dry_run_skips_promote();
        test_no_frontier_still_audits_and_is_not_complete();
        test_seed_route_change_fails_closed();
        test_stage_ids_are_content_addressed();
        test_rerun_of_completed_generation_is_idempotent();
        test_invalid_plans_are_rejected();
    } catch (const std::exception& ex) {
        std::cerr << "opening_generation_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "opening_generation_tests passed\n";
    return 0;
}
