// 10x10 の 4 family の regression suite（#317）の検査。
// 開始局面 artifact・信頼限界・gate の判定（合格・不合格・未判定・未対応）・結果 artifact の schema と決定性・
// Obake の振る舞い fixture・admission を確かめる。

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/package.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/regression_10x10.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// リポジトリの根（CMake が渡す）
const std::string kSource = KADOKA_SOURCE_DIR;
// official の package の置き場
const std::string kPackages = kSource + "/official/packages";
// 開始局面 artifact の fingerprint（10x10_opening_set_v1。変えたら v2 として別の成果物にする）
const char* kOpeningV1Fingerprint = "sha256:afad32f6eac0630bb0b4b21d3b0885e074fa3ab93f53d5d5b831358454ccd5b2";

/*
{
  "責務": { "read_text": "ファイルの全体を読む（#317）" },
  "引数": { "path": "パス" },
  "戻り値": { "string": "内容。開けなければ test requirement の例外" }
}
*/
std::string read_text(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    KADOKA_REQUIRE(static_cast<bool>(input));
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "good_simple_input": "全ての検査を満たす Simple Learning の gate 入力を作る（#317）" },
  "戻り値": { "SimpleGateInput": "合格する入力" }
}
*/
SimpleGateInput good_simple_input() {
    SimpleGateInput input;
    input.matchup.pairs = 256;
    input.matchup.score = ScoreInterval{256, 0.65, 0.02, 0.617, 0.683};
    input.matchup.glicko_delta = 100.0;
    input.holdout = ScoreInterval{128, 0.63, 0.03, 0.58, 0.68};
    input.candidate.rating.deviation = 60.0;
    input.candidate.model_bytes = 214168;
    input.candidate.latency_p95_us = 40.0;
    input.resources.allocations_per_think = 0;
    input.environment_fingerprint = "env";
    return input;
}

// 名前で検査の結果を引く
GateVerdict verdict_of(const GateResult& result, const std::string& name) {
    for (const GateCheck& check : result.checks) {
        if (check.name == name) return check.verdict;
    }
    throw std::runtime_error("gate check not found: " + name);
}

/*
{
  "責務": { "good_obake_input": "全ての検査を満たす Obake の gate 入力を作る（#317）" },
  "戻り値": { "ObakeGateInput": "合格する入力" }
}
*/
ObakeGateInput good_obake_input() {
    ObakeGateInput input;
    input.kadoka_vs_maru.pairs = 256;
    input.kadoka_vs_maru.score = ScoreInterval{256, 0.58, 0.02, 0.547, 0.613};
    input.random_rating = 1500.0;
    input.maru_rating = 1450.0;
    input.kadoka_rating = 1520.0;
    input.learned_reference_rating = 1650.0;
    input.kadoka.invalid_per_call = 0.6;
    input.maru.invalid_per_call = 0.6;
    input.kadoka_trace.diversity = 0.5;
    input.kadoka_trace.reject_memory_ok = true;
    input.maru_trace.diversity = 0.9;
    input.maru_trace.reject_memory_ok = true;
    input.kadoka_fixture_matches = true;
    input.maru_fixture_matches = true;
    input.environment_fingerprint = "env";
    return input;
}

// 開始局面 artifact: 64 局面・決定的・合法・重複なし・ply 4〜12・終局でなく強制手だけでもない
void test_opening_artifact() {
    const OpeningArtifact first = generate_opening_artifact_10x10_v1();
    const OpeningArtifact second = generate_opening_artifact_10x10_v1();
    KADOKA_REQUIRE(first.set.name == "10x10_opening_set_v1");
    KADOKA_REQUIRE(first.set.openings.size() == 64);
    KADOKA_REQUIRE(first.fingerprint == second.fingerprint);
    KADOKA_REQUIRE(first.fingerprint == kOpeningV1Fingerprint);
    KADOKA_REQUIRE(opening_artifact_json(first) == opening_artifact_json(second));
    validate_opening_set(first.set, 10);
    KADOKA_REQUIRE(first.set_fingerprint == opening_set_fingerprint(first.set, 10));
    KADOKA_REQUIRE(first.source_model_fingerprints.empty());
    std::set<std::string> keys;
    for (const auto& moves : first.set.openings) {
        KADOKA_REQUIRE(moves.size() >= 4 && moves.size() <= 12);
        Game game(10);
        for (const Position& move : moves) KADOKA_REQUIRE(game.play(move));
        KADOKA_REQUIRE(game.status() == GameStatus::Playing);
        KADOKA_REQUIRE(!game.can_pass());
        KADOKA_REQUIRE(game.legal_moves().size() >= 2);
        const PositionIdentity identity = make_position_identity(game.board(), game.current_player(), game.ruleset());
        KADOKA_REQUIRE(keys.insert(serialize_position_identity(canonicalize_position_identity(identity).canonical)).second);
    }
}

// seed 集合: 先頭の値は個数を増やしても変わらない
void test_seed_set() {
    const auto small = regression_seed_set(4);
    const auto large = regression_seed_set(8);
    KADOKA_REQUIRE(small.size() == 4 && large.size() == 8);
    for (std::size_t i = 0; i < small.size(); ++i) KADOKA_REQUIRE(small[i] == large[i]);
    KADOKA_REQUIRE(std::set<std::uint64_t>(large.begin(), large.end()).size() == 8);
}

// 信頼限界の計算
void test_score_interval() {
    const ScoreInterval empty = score_interval({}, 1.645);
    KADOKA_REQUIRE(empty.pairs == 0 && empty.lower == 0.0 && empty.upper == 1.0);

    const ScoreInterval all_wins = score_interval(std::vector<double>(10, 1.0), 1.645);
    KADOKA_REQUIRE(all_wins.mean == 1.0 && all_wins.lower == 1.0 && all_wins.upper == 1.0);

    // [1,1,0,0]: 平均 0.5・不偏分散 1/3・標準誤差 sqrt(1/12)
    const ScoreInterval mixed = score_interval({1.0, 1.0, 0.0, 0.0}, 1.645);
    KADOKA_REQUIRE(std::fabs(mixed.mean - 0.5) < 1e-12);
    KADOKA_REQUIRE(std::fabs(mixed.standard_error - std::sqrt(1.0 / 12.0)) < 1e-12);
    KADOKA_REQUIRE(std::fabs(mixed.lower - (0.5 - 1.645 * std::sqrt(1.0 / 12.0))) < 1e-9);
    KADOKA_REQUIRE(mixed.upper > 0.5 && mixed.lower < 0.5);

    // 256 対の 0.75 付近: 下限は平均より下、片側 95% の z で計算される
    std::vector<double> scores;
    for (int i = 0; i < 256; ++i) scores.push_back(i % 4 == 0 ? 0.0 : 1.0);
    const ScoreInterval wide = score_interval(scores, 1.645);
    KADOKA_REQUIRE(std::fabs(wide.mean - 0.75) < 1e-12);
    KADOKA_REQUIRE(wide.lower < wide.mean && wide.lower > 0.5);
    // z が大きいほど下限が下がる
    KADOKA_REQUIRE(score_interval(scores, 3.0).lower < wide.lower);

    bool rejected = false;
    try { static_cast<void>(score_interval({1.5}, 1.645)); } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);
    rejected = false;
    try { static_cast<void>(score_interval({0.5}, -1.0)); } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);
}

// 全体の判定の合成: Unsupported > Fail > Undetermined > Pass。NotApplicable は無視する
void test_combine_checks() {
    KADOKA_REQUIRE(combine_gate_checks({}).verdict == GateVerdict::Undetermined);
    KADOKA_REQUIRE(combine_gate_checks({{"a", GateVerdict::NotApplicable, ""}}).verdict == GateVerdict::Undetermined);
    KADOKA_REQUIRE(combine_gate_checks({{"a", GateVerdict::Pass, ""}, {"b", GateVerdict::NotApplicable, ""}}).verdict == GateVerdict::Pass);
    KADOKA_REQUIRE(combine_gate_checks({{"a", GateVerdict::Pass, ""}, {"b", GateVerdict::Undetermined, ""}}).verdict == GateVerdict::Undetermined);
    KADOKA_REQUIRE(combine_gate_checks({{"a", GateVerdict::Undetermined, ""}, {"b", GateVerdict::Fail, ""}}).verdict == GateVerdict::Fail);
    const GateResult mixed = combine_gate_checks({{"a", GateVerdict::Fail, "x"}, {"b", GateVerdict::Unsupported, "y"}});
    KADOKA_REQUIRE(mixed.verdict == GateVerdict::Unsupported);
    KADOKA_REQUIRE(mixed.reasons.size() == 2);
}

// Simple Learning の gate: 合格・不合格・未判定
void test_simple_gate() {
    const RegressionProfile profile = regression_profile(kProfileSimpleLightweight);
    KADOKA_REQUIRE(profile.min_pairs == 256 && profile.max_pairs == 2048 && profile.max_model_bytes == 1024 * 1024);

    const GateResult pass = evaluate_simple_gate(good_simple_input(), profile);
    KADOKA_REQUIRE(pass.verdict == GateVerdict::Pass);
    KADOKA_REQUIRE(pass.reasons.empty());
    KADOKA_REQUIRE(verdict_of(pass, "latency_regression_vs_champion") == GateVerdict::NotApplicable);

    // 証拠が足りない: 区間が合格でも Undetermined
    SimpleGateInput few = good_simple_input();
    few.matchup.score.pairs = 128;
    KADOKA_REQUIRE(verdict_of(evaluate_simple_gate(few, profile), "score_lower_bound_vs_kadoka") == GateVerdict::Undetermined);
    KADOKA_REQUIRE(evaluate_simple_gate(few, profile).verdict == GateVerdict::Undetermined);

    // 区間が 0.5 をまたぐ: Undetermined（上限到達でも不確実なら未判定）。上限が 0.5 以下なら Fail
    SimpleGateInput straddle = good_simple_input();
    straddle.matchup.score = ScoreInterval{2048, 0.51, 0.01, 0.49, 0.53};
    straddle.reached_limit = true;
    KADOKA_REQUIRE(evaluate_simple_gate(straddle, profile).verdict == GateVerdict::Undetermined);
    SimpleGateInput below = good_simple_input();
    below.matchup.score = ScoreInterval{256, 0.4, 0.02, 0.37, 0.43};
    KADOKA_REQUIRE(evaluate_simple_gate(below, profile).verdict == GateVerdict::Fail);

    // 下限がちょうど 0.5 でも「超える」ではない
    SimpleGateInput edge = good_simple_input();
    edge.matchup.score = ScoreInterval{256, 0.55, 0.03, 0.5, 0.6};
    KADOKA_REQUIRE(verdict_of(evaluate_simple_gate(edge, profile), "score_lower_bound_vs_kadoka") == GateVerdict::Undetermined);

    SimpleGateInput delta = good_simple_input();
    delta.matchup.glicko_delta = 0.0;
    KADOKA_REQUIRE(evaluate_simple_gate(delta, profile).verdict == GateVerdict::Fail);

    SimpleGateInput deviation = good_simple_input();
    deviation.candidate.rating.deviation = 200.0;
    KADOKA_REQUIRE(evaluate_simple_gate(deviation, profile).verdict == GateVerdict::Undetermined);

    SimpleGateInput invalid = good_simple_input();
    invalid.candidate.invalid_attempts = 1;
    KADOKA_REQUIRE(evaluate_simple_gate(invalid, profile).verdict == GateVerdict::Fail);

    SimpleGateInput failure = good_simple_input();
    failure.candidate.failure_rate = 0.004;
    KADOKA_REQUIRE(evaluate_simple_gate(failure, profile).verdict == GateVerdict::Fail);

    SimpleGateInput no_holdout = good_simple_input();
    no_holdout.holdout.reset();
    KADOKA_REQUIRE(evaluate_simple_gate(no_holdout, profile).verdict == GateVerdict::Undetermined);
    SimpleGateInput regressed = good_simple_input();
    regressed.holdout = ScoreInterval{128, 0.5, 0.03, 0.45, 0.55};
    KADOKA_REQUIRE(evaluate_simple_gate(regressed, profile).verdict == GateVerdict::Fail);

    SimpleGateInput big = good_simple_input();
    big.candidate.model_bytes = 1024 * 1024;
    KADOKA_REQUIRE(evaluate_simple_gate(big, profile).verdict == GateVerdict::Fail);
    SimpleGateInput unknown_size = good_simple_input();
    unknown_size.candidate.model_bytes.reset();
    KADOKA_REQUIRE(evaluate_simple_gate(unknown_size, profile).verdict == GateVerdict::Undetermined);

    SimpleGateInput slow = good_simple_input();
    slow.candidate.latency_p95_us = profile.max_latency_p95_us + 1.0;
    KADOKA_REQUIRE(evaluate_simple_gate(slow, profile).verdict == GateVerdict::Fail);

    SimpleGateInput allocating = good_simple_input();
    allocating.resources.allocations_per_think = 3;
    KADOKA_REQUIRE(evaluate_simple_gate(allocating, profile).verdict == GateVerdict::Fail);
    SimpleGateInput unmeasured = good_simple_input();
    unmeasured.resources.allocations_per_think.reset();
    KADOKA_REQUIRE(evaluate_simple_gate(unmeasured, profile).verdict == GateVerdict::Undetermined);

    // #402: 実行環境の fingerprint が無ければ未判定
    SimpleGateInput no_env = good_simple_input();
    no_env.environment_fingerprint.clear();
    KADOKA_REQUIRE(evaluate_simple_gate(no_env, profile).verdict == GateVerdict::Undetermined);

    // Champion との相対 latency: 環境が違えば比べない・同じ環境で閾値内なら合格・超えれば不合格
    SimpleGateInput baseline = good_simple_input();
    baseline.resources.baseline_latency_p95_us = 30.0;
    baseline.resources.baseline_environment_fingerprint = "other-env";
    KADOKA_REQUIRE(verdict_of(evaluate_simple_gate(baseline, profile), "latency_regression_vs_champion") == GateVerdict::Undetermined);
    baseline.resources.baseline_environment_fingerprint = "env";
    KADOKA_REQUIRE(evaluate_simple_gate(baseline, profile).verdict == GateVerdict::Pass);
    baseline.resources.baseline_latency_p95_us = 20.0;
    KADOKA_REQUIRE(evaluate_simple_gate(baseline, profile).verdict == GateVerdict::Fail);
}

// Obake の gate: 合格・順序・帯・強くなりすぎ・fixture・diversity・分布・reject-memory
void test_obake_gate() {
    const RegressionProfile profile = regression_profile(kProfileObakeCharacter);
    KADOKA_REQUIRE(evaluate_obake_gate(good_obake_input(), profile).verdict == GateVerdict::Pass);

    // Maru < Kadoka の順序: 直接対戦で Kadoka が上回らなければ Fail、区間がまたぐなら Undetermined
    ObakeGateInput order = good_obake_input();
    order.kadoka_vs_maru.score = ScoreInterval{256, 0.44, 0.02, 0.41, 0.47};
    KADOKA_REQUIRE(evaluate_obake_gate(order, profile).verdict == GateVerdict::Fail);
    order.kadoka_vs_maru.score = ScoreInterval{256, 0.51, 0.02, 0.48, 0.54};
    KADOKA_REQUIRE(evaluate_obake_gate(order, profile).verdict == GateVerdict::Undetermined);
    ObakeGateInput rating_order = good_obake_input();
    rating_order.maru_rating = 1530.0;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(rating_order, profile), "order_maru_below_kadoka_rating") == GateVerdict::Fail);

    // target band を超えて強くなりすぎたら不合格（単純な優勢では昇格しない）
    ObakeGateInput strong = good_obake_input();
    strong.kadoka_rating = strong.random_rating + profile.kadoka_max_above_random + 1.0;
    strong.learned_reference_rating = strong.kadoka_rating + 100.0;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(strong, profile), "kadoka_not_over_target_band") == GateVerdict::Fail);
    // 通常の学習 AI の帯を超えても不合格
    ObakeGateInput above_learned = good_obake_input();
    above_learned.learned_reference_rating = 1510.0;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(above_learned, profile), "kadoka_band_between_maru_and_learned") == GateVerdict::Fail);
    ObakeGateInput no_reference = good_obake_input();
    no_reference.learned_reference_rating.reset();
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(no_reference, profile), "kadoka_band_between_maru_and_learned") == GateVerdict::Undetermined);
    // Maru が Random 近傍から外れたら不合格
    ObakeGateInput far = good_obake_input();
    far.maru_rating = far.random_rating - profile.maru_random_radius - 1.0;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(far, profile), "maru_band_random_neighborhood") == GateVerdict::Fail);

    // fixed-seed fixture
    ObakeGateInput fixture = good_obake_input();
    fixture.kadoka_fixture_matches = false;
    KADOKA_REQUIRE(evaluate_obake_gate(fixture, profile).verdict == GateVerdict::Fail);
    fixture.kadoka_fixture_matches.reset();
    KADOKA_REQUIRE(evaluate_obake_gate(fixture, profile).verdict == GateVerdict::Undetermined);

    ObakeGateInput diversity = good_obake_input();
    diversity.maru_trace.diversity = profile.diversity_floor - 0.01;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(diversity, profile), "maru_diversity_floor") == GateVerdict::Fail);

    ObakeGateInput invalid = good_obake_input();
    invalid.kadoka.invalid_per_call = profile.kadoka_invalid_per_call_max + 0.1;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(invalid, profile), "kadoka_invalid_attempts_per_call") == GateVerdict::Fail);
    invalid.kadoka.invalid_per_call.reset();
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(invalid, profile), "kadoka_invalid_attempts_per_call") == GateVerdict::Undetermined);

    ObakeGateInput memory = good_obake_input();
    memory.kadoka_trace.reject_memory_ok = false;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(memory, profile), "kadoka_reject_memory") == GateVerdict::Fail);

    ObakeGateInput failing = good_obake_input();
    failing.maru.failure_rate = profile.character_failure_rate_max + 0.01;
    KADOKA_REQUIRE(verdict_of(evaluate_obake_gate(failing, profile), "maru_failure_rate") == GateVerdict::Fail);
}

// Evaluate Learning は 10x10 版が無いので、未対応として拒否・記録する
void test_evaluate_unsupported() {
    KADOKA_REQUIRE(!regression_family_supported(RegressionFamily::EvaluateLearning));
    KADOKA_REQUIRE(regression_family_supported(RegressionFamily::SimpleLearning));
    KADOKA_REQUIRE(regression_family_supported(RegressionFamily::ObakeKadoka));
    KADOKA_REQUIRE(regression_family_supported(RegressionFamily::ObakeMaru));
    bool rejected = false;
    try {
        require_regression_family_supported(RegressionFamily::EvaluateLearning);
    } catch (const std::invalid_argument& error) {
        rejected = std::string(error.what()).find("evaluate_learning") != std::string::npos;
    }
    KADOKA_REQUIRE(rejected);
    require_regression_family_supported(RegressionFamily::SimpleLearning);

    const GateResult gate = evaluate_evaluate_gate();
    KADOKA_REQUIRE(gate.verdict == GateVerdict::Unsupported);
    KADOKA_REQUIRE(!gate.reasons.empty());

    RegressionSuiteOptions options;
    options.packages_dir = kPackages;
    options.execution_environment = "test-env";
    const RegressionReport report = run_evaluate_standard_suite(options);
    KADOKA_REQUIRE(report.gate.verdict == GateVerdict::Unsupported);
    KADOKA_REQUIRE(report.participants.empty() && report.matchups.empty());
    KADOKA_REQUIRE(report.profile_id == kProfileEvaluateStandard);
    const std::string json = regression_report_json(report);
    KADOKA_REQUIRE(json.find("\"result\": \"unsupported\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("evaluate_learning_10x10_package_missing") != std::string::npos);

    bool unknown = false;
    try { static_cast<void>(regression_profile("10x10.unknown.v1")); } catch (const std::invalid_argument&) { unknown = true; }
    KADOKA_REQUIRE(unknown);
}

/*
{
  "責務": { "synthetic_report": "固定の値だけから結果 artifact を作る（実行時間や乱数に依らない）（#317）" },
  "戻り値": { "RegressionReport": "fingerprint 済みの報告" }
}
*/
RegressionReport synthetic_report() {
    RegressionReport report;
    report.profile_id = kProfileSimpleLightweight;
    report.profile_version = 1;
    RegressionParticipantRecord a;
    a.label = "simple_learning";
    a.family = "kadoka.simple_learning";
    a.participant_id = "kadoka.simple_learning@0.1.0:b10:s1:habc";
    a.package_fingerprint = "fnv1a64:0000000000000001";
    a.effective_config_fingerprint = "fnv1a64:0000000000000002";
    a.participant_fingerprint = "fnv1a64:0000000000000003";
    a.model_bytes = 214168;
    a.games = 512;
    a.score = 0.65;
    a.latency_p50_us = 30.0;
    a.latency_p95_us = 40.0;
    a.rating = LeagueRating{1560.0, 62.0, 0.06, 512, 326, 166, 20};
    report.participants.push_back(a);
    RegressionMatchup matchup;
    matchup.first_label = "simple_learning";
    matchup.second_label = "obake_kadoka";
    matchup.pairs = 256;
    matchup.games = 512;
    matchup.first_wins = 326;
    matchup.first_losses = 166;
    matchup.draws = 20;
    matchup.score = ScoreInterval{256, 0.65, 0.02, 0.617, 0.683};
    matchup.glicko_delta = 120.0;
    report.matchups.push_back(matchup);
    report.rating_pool = "pool.v1:b10:standard:benchmark:r1";
    report.opening_set_fingerprint = "fnv1a64:cb9dca1ed2aa7dca";
    report.opening_artifact_fingerprint = kOpeningV1Fingerprint;
    report.seeds = regression_seed_set(4);
    report.execution_environment = "test-env";
    report.time_profile = "unlimited";
    report.min_pairs = 256;
    report.max_pairs = 2048;
    report.gate = combine_gate_checks({{"x", GateVerdict::Pass, ""}});
    finalize_regression_report(report);
    return report;
}

// 結果 artifact: schema・必須項目・決定性・実測の分離・immutable な書き出し
void test_report_schema_and_determinism() {
    const RegressionReport first = synthetic_report();
    const RegressionReport second = synthetic_report();
    KADOKA_REQUIRE(first.result_fingerprint == second.result_fingerprint);
    KADOKA_REQUIRE(first.report_fingerprint == second.report_fingerprint);
    KADOKA_REQUIRE(regression_report_json(first) == regression_report_json(second));
    KADOKA_REQUIRE(first.result_fingerprint.rfind("sha256:", 0) == 0 && first.result_fingerprint.size() == 71);

    const std::string json = regression_report_json(first);
    for (const char* key : {"\"schema\": \"kadoka.10x10_regression.v1\"", "\"suite_version\"", "\"profile\"", "\"rating_pool\"",
                            "\"opening_set_fingerprint\"", "\"opening_artifact_fingerprint\"", "\"seed_set\"",
                            "\"execution_environment\"", "\"time_profile\"", "\"effective_config_fingerprint\"",
                            "\"participant_fingerprint\"", "\"package_fingerprint\"", "\"wdl\"", "\"score\"", "\"standard_error\"",
                            "\"disc_difference\"", "\"glicko\"", "\"rd\"", "\"latency_us\"", "\"median\"", "\"p95\"",
                            "\"failure_rate\"", "\"invalid_attempts\"", "\"model_bytes\"", "\"character\"", "\"gate\"",
                            "\"result_fingerprint\"", "\"report_fingerprint\""}) {
        KADOKA_REQUIRE(json.find(key) != std::string::npos);
    }

    // latency は実測なので result_fingerprint に入らず、report_fingerprint には入る
    RegressionReport slower = first;
    slower.participants[0].latency_p95_us = 99.0;
    finalize_regression_report(slower);
    KADOKA_REQUIRE(slower.result_fingerprint == first.result_fingerprint);
    KADOKA_REQUIRE(slower.report_fingerprint != first.report_fingerprint);

    // 結果が変われば result_fingerprint が変わる。参加者・開始局面・seed・環境の違いも同様
    RegressionReport changed = first;
    changed.matchups[0].first_wins = 327;
    finalize_regression_report(changed);
    KADOKA_REQUIRE(changed.result_fingerprint != first.result_fingerprint);
    RegressionReport other_env = first;
    other_env.execution_environment = "other-env";
    finalize_regression_report(other_env);
    KADOKA_REQUIRE(other_env.result_fingerprint != first.result_fingerprint);
    RegressionReport other_seeds = first;
    other_seeds.seeds = regression_seed_set(8);
    finalize_regression_report(other_seeds);
    KADOKA_REQUIRE(other_seeds.seed_set_fingerprint != first.seed_set_fingerprint);
    RegressionReport other_participant = first;
    other_participant.participants[0].participant_fingerprint = "fnv1a64:0000000000000009";
    finalize_regression_report(other_participant);
    KADOKA_REQUIRE(other_participant.result_fingerprint != first.result_fingerprint);

    // immutable: 既存のファイルを上書きしない
    const std::string path = (kadoka::othello::test::temp_root() / "kadoka_regression_10x10_immutable_test.json").string();
    std::remove(path.c_str());
    write_regression_report_immutable(path, first);
    KADOKA_REQUIRE(read_text(path) == regression_report_json(first));
    bool overwritten = true;
    try { write_regression_report_immutable(path, changed); } catch (const std::runtime_error&) { overwritten = false; }
    KADOKA_REQUIRE(!overwritten);
    KADOKA_REQUIRE(read_text(path) == regression_report_json(first));
    std::filesystem::permissions(path, std::filesystem::perms::owner_write, std::filesystem::perm_options::add);
    std::remove(path.c_str());
}

// Obake の固定 seed の振る舞い: fixture と一字一句一致・reject-memory・diversity・決定性
[[maybe_unused]] void test_behavior_fixture() {
    const OpeningArtifact opening = generate_opening_artifact_10x10_v1();
    struct Case { RegressionFamily family; const char* package; const char* fixture; };
    for (const Case& item : {Case{RegressionFamily::ObakeKadoka, "obake_kadoka", "obake_behavior_kadoka.json"},
                             Case{RegressionFamily::ObakeMaru, "obake_maru", "obake_behavior_maru.json"}}) {
        const std::string manifest = kPackages + "/" + item.package + "/manifest.json";
        const BehaviorTrace trace = trace_obake_behavior(manifest, item.family, opening, 16, 12, 4242);
        const std::string fixture = read_text(kSource + "/src/tests/fixtures/regression_10x10/" + item.fixture);
        const std::string generated = behavior_trace_json(trace);
        if (generated != fixture) std::cerr << generated;
        KADOKA_REQUIRE(generated == fixture);
        KADOKA_REQUIRE(trace.reject_memory_ok);
        KADOKA_REQUIRE(trace.attempts == 16 * 12);
        KADOKA_REQUIRE(trace.diversity >= regression_profile(kProfileObakeCharacter).diversity_floor);
        // 再現と、別 seed との違い
        KADOKA_REQUIRE(behavior_trace_json(trace_obake_behavior(manifest, item.family, opening, 16, 12, 4242)) == generated);
        KADOKA_REQUIRE(behavior_trace_json(trace_obake_behavior(manifest, item.family, opening, 16, 12, 4243)) != generated);
    }
    bool rejected = false;
    try {
        static_cast<void>(trace_obake_behavior(kPackages + "/simple_learning/manifest.json", RegressionFamily::SimpleLearning, opening, 1, 2, 1));
    } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);
}

// 開始手順: 不正な指定の拒否と、League の記録へ集合の fingerprint が残ること
void test_league_opening_moves() {
    const OpeningArtifact opening = generate_opening_artifact_10x10_v1();
    LeagueParticipantConfig a;
    a.manifest_path = kPackages + "/obake_kadoka/manifest.json";
    a.board_size = 10;
    LeagueParticipantConfig b = a;
    b.manifest_path = kPackages + "/simple_learning/manifest.json";
    const std::vector<LeagueParticipant> participants{load_league_participant(a), load_league_participant(b)};
    LeagueRunConfig config;
    config.opening_moves = opening.set.openings[0];
    bool rejected = false;
    try {
        static_cast<void>(run_league_schedule(participants, std::vector<LeagueRating>(2), {LeaguePairing{0, 1}}, config));
    } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);

    config.opening_set = opening.fingerprint;
    const LeagueRunResult result = run_league_schedule(participants, std::vector<LeagueRating>(2), {LeaguePairing{0, 1}}, config);
    KADOKA_REQUIRE(result.games.size() == 2);
    for (const LeagueGameRecord& game : result.games) KADOKA_REQUIRE(!game.opening_set_fingerprint.empty());

    // 不正な手順は対局の前に拒否する
    config.opening_moves = {Position{0, 0}};
    rejected = false;
    try {
        static_cast<void>(run_league_schedule(participants, std::vector<LeagueRating>(2), {LeaguePairing{0, 1}}, config));
    } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);
}

// 小さな実対局: 決定的（同じ入力で同じ result_fingerprint）・証拠不足は Undetermined・参加者の同一性が入る
void test_small_real_run() {
    const OpeningArtifact opening = generate_opening_artifact_10x10_v1();
    RegressionSuiteOptions options;
    options.packages_dir = kPackages;
    options.max_pairs = 64;
    options.holdout_seeds = 1;
    options.execution_environment = "test-env";
    options.resources.allocations_per_think = 0;
    const RegressionReport first = run_simple_lightweight_suite(options, opening);
    const RegressionReport second = run_simple_lightweight_suite(options, opening);
    KADOKA_REQUIRE(first.result_fingerprint == second.result_fingerprint);
    KADOKA_REQUIRE(first.matchups.size() == 1);
    KADOKA_REQUIRE(first.matchups[0].pairs == 64 && first.matchups[0].games == 128);
    KADOKA_REQUIRE(first.matchups[0].first_wins + first.matchups[0].first_losses + first.matchups[0].draws == 128);
    // 64 対は最小の証拠（256 対）に満たないので、合格にはならない。
    // Kadoka を校正（randomizer_temperature 0.65・#124）した後は Glicko の差が負になり、総合は Fail になりうる
    KADOKA_REQUIRE(first.gate.verdict != GateVerdict::Pass);
    KADOKA_REQUIRE(verdict_of(first.gate, "score_lower_bound_vs_kadoka") == GateVerdict::Undetermined);
    KADOKA_REQUIRE(first.participants.size() == 2);
    KADOKA_REQUIRE(first.participants[0].invalid_attempts == 0);
    KADOKA_REQUIRE(first.participants[0].model_bytes && *first.participants[0].model_bytes < 1024 * 1024);
    KADOKA_REQUIRE(first.participants[0].latency_p95_us.has_value());
    KADOKA_REQUIRE(first.opening_artifact_fingerprint == opening.fingerprint);
    KADOKA_REQUIRE(first.rating_pool == "pool.v1:b10:standard:benchmark:r1");
    KADOKA_REQUIRE(first.seeds.size() == 1);

    // 実行環境が無ければ pool を作れない（#402）
    bool rejected = false;
    try {
        static_cast<void>(make_regression_pool({{"a", kPackages + "/simple_learning/manifest.json", 1, ""},
                                                {"b", kPackages + "/obake_kadoka/manifest.json", 1, ""}},
                                               {LeaguePairing{0, 1}}, opening, ""));
    } catch (const std::invalid_argument&) { rejected = true; }
    KADOKA_REQUIRE(rejected);
}

// admission regression: 4 family のうち対応する 3 つは start でき、Random 等は 10x10 の Player で拒否、盤面違いは拒否
void test_admission() {
    for (const char* name : {"simple_learning", "obake_kadoka", "obake_maru"}) {
        const AIPackageManifest manifest = load_ai_manifest(kPackages + "/" + name + "/manifest.json");
        KADOKA_REQUIRE(check_ai_admission(manifest, MatchRequest{10, GameVariant::Standard, AIRole::Player}).ok);
        KADOKA_REQUIRE(check_ai_admission(manifest, MatchRequest{10, GameVariant::Standard, AIRole::Benchmark}).ok);
    }
    const AIPackageManifest random = load_ai_manifest(kPackages + "/random/manifest.json");
    const CapabilityCheck player = check_ai_admission(random, MatchRequest{10, GameVariant::Standard, AIRole::Player});
    KADOKA_REQUIRE(!player.ok && player.error == CapabilityError::NotPlayerSelectable);
    // 内部の Benchmark の役割では、宣言に従って許可される
    KADOKA_REQUIRE(check_ai_admission(random, MatchRequest{10, GameVariant::Standard, AIRole::Benchmark}).ok);
    // 10 だけの Simple Learning を 8x8 に出すのは盤面違いとして拒否
    const AIPackageManifest simple = load_ai_manifest(kPackages + "/simple_learning/manifest.json");
    const CapabilityCheck wrong = check_ai_admission(simple, MatchRequest{8, GameVariant::Standard, AIRole::Player});
    KADOKA_REQUIRE(!wrong.ok && wrong.error == CapabilityError::UnsupportedBoardSize);
}

}  // namespace

int main() {
    try {
        test_opening_artifact();
        test_seed_set();
        test_score_interval();
        test_combine_checks();
        test_simple_gate();
        test_obake_gate();
        test_evaluate_unsupported();
        test_report_schema_and_determinism();
#ifdef _WIN32
        // Windows の標準ライブラリの乱数分布（uniform_int_distribution 等）は POSIX と結果が異なり、固定 seed の fixture と一致しない。
        // Windows では fixture 比較だけ skip する（doc/build.md の「Windows CI のテスト差分」）。
        std::cout << "skip: test_behavior_fixture (Windows の乱数分布が fixture と異なる)\n";
#else
        test_behavior_fixture();
#endif
        test_league_opening_moves();
        test_small_real_run();
        test_admission();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "regression 10x10 tests passed\n";
    return 0;
}
