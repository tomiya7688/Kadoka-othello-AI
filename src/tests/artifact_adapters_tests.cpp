#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/model_data.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/board.hpp"
#include "simple_learning/mlp10.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

ArtifactRef model_ref(const char* name) {
    ArtifactRef ref;
    ref.type = ArtifactType::Model;
    ref.fingerprint = fingerprint_bytes(name);
    return ref;
}

DatasetProvenance sample_dataset() {
    DatasetProvenance p;
    p.source_type = "self_play";
    p.board_size = 8;
    p.generator_model = DatasetModelRef{"m1", "v1"};
    p.parent_dataset = std::string("parent");
    p.search_config = "greedy";
    p.relabel_history = {"r1", "r2"};
    p.created_at = "2026-01-01";
    p.license = "private";
    p.game_ids = {"g2", "g1", "g3"};
    return p;
}

PromotionDecision sample_decision() {
    PromotionDecision d;
    d.decision_id = "d1";
    d.promoted = true;
    d.reasons = {"score", "ci"};
    d.evaluation.profile_id = "p";
    d.evaluation.candidate_generation_id = "gen2";
    d.evaluation.champion_generation_id = "gen1";
    d.evaluation.game_ids = {"b", "a"};
    PromotionBoardMetrics board;
    board.board_size = 8;
    board.games = 10;
    board.score_rate = 0.6;
    d.evaluation.board_metrics = {board};
    return d;
}

// 規則の文字列は「規則名.v版」の形
void test_ruleset_text() {
    KADOKA_REQUIRE(ruleset_identity_text(RulesetIdentity{GameVariant::Standard, 1}) == "standard.v1");
    KADOKA_REQUIRE(ruleset_identity_text(RulesetIdentity{GameVariant::Misere, 2}) == "misere.v2");
}

// created_at と license は metadata なので fingerprint に影響しない
void test_dataset_metadata_is_excluded() {
    DatasetProvenance a = sample_dataset();
    DatasetProvenance b = sample_dataset();
    b.created_at = "2030-12-31";
    b.license = "public";
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) == dataset_provenance_fingerprint(b));
}

// 対局 ID の並びは影響しないが、再ラベル履歴の順序は影響する
void test_dataset_order_rules() {
    DatasetProvenance a = sample_dataset();
    DatasetProvenance games = sample_dataset();
    games.game_ids = {"g3", "g1", "g2"};
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) == dataset_provenance_fingerprint(games));

    DatasetProvenance relabel = sample_dataset();
    relabel.relabel_history = {"r2", "r1"};
    KADOKA_REQUIRE(dataset_provenance_fingerprint(a) != dataset_provenance_fingerprint(relabel));
}

// 検索設定が変わると別の Dataset になり、envelope も検証できる
void test_dataset_envelope_validates_and_changes_with_search_config() {
    const ArtifactEnvelope envelope = make_dataset_envelope(
        sample_dataset(),
        fingerprint_bytes("code"),
        RulesetIdentity{GameVariant::Standard, 1},
        {model_ref("m1")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::Dataset);
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "standard.v1");
    KADOKA_REQUIRE(envelope.board_size == std::optional<std::size_t>{8});

    DatasetProvenance changed = sample_dataset();
    changed.search_config = "exact";
    const ArtifactEnvelope other = make_dataset_envelope(
        changed, fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1}, {model_ref("m1")});
    KADOKA_REQUIRE(other.fingerprint != envelope.fingerprint);
}

// 不正な code_fingerprint は拒否する
void test_dataset_rejects_invalid_code_fingerprint() {
    bool rejected = false;
    try {
        static_cast<void>(make_dataset_envelope(sample_dataset(), "not-a-fingerprint", {}, {}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 昇格の結果・理由の順・指標のどれかが変わると、別の判定になる
void test_decision_fingerprint_follows_evidence() {
    const std::string base = promotion_decision_fingerprint(sample_decision());

    PromotionDecision promoted_flipped = sample_decision();
    promoted_flipped.promoted = false;
    KADOKA_REQUIRE(promotion_decision_fingerprint(promoted_flipped) != base);

    PromotionDecision reasons_reordered = sample_decision();
    reasons_reordered.reasons = {"ci", "score"};
    KADOKA_REQUIRE(promotion_decision_fingerprint(reasons_reordered) != base);

    PromotionDecision metric_changed = sample_decision();
    metric_changed.evaluation.board_metrics[0].score_rate = 0.61;
    KADOKA_REQUIRE(promotion_decision_fingerprint(metric_changed) != base);

    PromotionDecision missing_nodes = sample_decision();
    missing_nodes.evaluation.board_metrics[0].nodes_per_second = 0.0;
    KADOKA_REQUIRE(promotion_decision_fingerprint(missing_nodes) != base);
}

// 対局 ID の並びは判定の同一性に影響しない
void test_decision_game_order_does_not_matter() {
    PromotionDecision reordered = sample_decision();
    reordered.evaluation.game_ids = {"a", "b"};
    KADOKA_REQUIRE(promotion_decision_fingerprint(reordered) == promotion_decision_fingerprint(sample_decision()));
}

// 判定の envelope は Model の親だけを受け付け、盤面の一辺は空にする
void test_decision_envelope_requires_model_parents() {
    const ArtifactEnvelope envelope = make_promotion_decision_envelope(
        sample_decision(),
        fingerprint_bytes("code"),
        RulesetIdentity{GameVariant::Misere, 1},
        {model_ref("candidate"), model_ref("champion")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::PromotionDecision);
    KADOKA_REQUIRE(!envelope.board_size.has_value());
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "misere.v1");

    ArtifactRef dataset_parent;
    dataset_parent.type = ArtifactType::Dataset;
    dataset_parent.fingerprint = fingerprint_bytes("dataset");
    bool rejected = false;
    try {
        static_cast<void>(make_promotion_decision_envelope(sample_decision(), fingerprint_bytes("code"), {}, {dataset_parent}));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 関数が invalid_argument で拒否することを確かめる
template <typename Callable>
void expect_invalid_argument(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 4x4 の盤面と、2 つの候補を持つ v2 の ModelRecord を作る（#446）
ModelRecord sample_model_record() {
    ModelRecord record;
    record.model_id = "kadoka-test-model";
    record.game_id = "game-1";
    record.ply = 12;
    record.board_size = 4;
    record.player = Player::Black;
    record.board.assign(16, Cell::Empty);
    record.board[0] = Cell::Black;
    record.board[5] = Cell::White;
    record.ruleset = RulesetIdentity{GameVariant::Standard, 1};
    record.legal_moves = {Position{0, 1}, Position{1, 0}};
    record.decision = decision_from_move(Position{0, 1});

    CandidateEvaluation first;
    first.move = Position{0, 1};
    first.value = ScoreValue{0.25, ScoreSemantic::Value, ScorePerspective::SideToMove,
                             ScoreCertainty::Estimated, "normalized[-1,1]"};
    first.policy = 0.6;
    first.q = ScoreValue{3.0, ScoreSemantic::DiscDifference, ScorePerspective::Black,
                         ScoreCertainty::Exact, "disc_difference.v1"};

    CandidateEvaluation second;
    second.move = Position{1, 0};
    second.value = ScoreValue{-0.1, ScoreSemantic::Value, ScorePerspective::SideToMove,
                              ScoreCertainty::Estimated, "normalized[-1,1]"};
    second.policy = 0.4;

    record.candidates = {first, second};
    record.identity.model_fingerprint = fingerprint_bytes("model");
    record.identity.code_fingerprint = fingerprint_bytes("code");
    record.identity.feature_fingerprint = fingerprint_bytes("feature");
    return record;
}

void test_model_record_fingerprint_ignores_candidate_order_and_diagnostics() {
    const ModelRecord base = sample_model_record();
    const std::string expected = model_record_fingerprint(base);

    ModelRecord reordered = base;
    std::reverse(reordered.candidates.begin(), reordered.candidates.end());
    KADOKA_REQUIRE(model_record_fingerprint(reordered) == expected);

    // 診断は表示用なので、同一性に影響しない
    ModelRecord with_diagnostics = base;
    with_diagnostics.diagnostics_schema_version = kAIInspectionSchemaVersion + 1;
    KADOKA_REQUIRE(model_record_fingerprint(with_diagnostics) == expected);

    // 同じ盤面・手でも、対局 ID が違えば別の記録
    ModelRecord other_game = base;
    other_game.game_id = "game-2";
    KADOKA_REQUIRE(model_record_fingerprint(other_game) != expected);
}

void test_model_record_fingerprint_follows_decision_and_score_semantics() {
    const ModelRecord base = sample_model_record();
    const std::string expected = model_record_fingerprint(base);

    // Pass は手を持たない。Move と取り違えたら別の記録になる
    ModelRecord pass = base;
    pass.decision = decision_pass();
    KADOKA_REQUIRE(!pass.decision.move.has_value());
    KADOKA_REQUIRE(model_record_fingerprint(pass) != expected);

    // スコアの尺度が違えば、同じ数値でも別の意味として扱う
    ModelRecord other_scale = base;
    other_scale.candidates[0].value.scale_id = "eval.manual.v1";
    KADOKA_REQUIRE(model_record_fingerprint(other_scale) != expected);

    // 視点（符号の基準）が違えば別の記録
    ModelRecord other_perspective = base;
    other_perspective.candidates[1].value.perspective = ScorePerspective::White;
    KADOKA_REQUIRE(model_record_fingerprint(other_perspective) != expected);

    // Q が無い候補と、Q がある候補は別の記録
    ModelRecord without_q = base;
    without_q.candidates[0].q.reset();
    KADOKA_REQUIRE(model_record_fingerprint(without_q) != expected);
}

void test_model_record_rejects_contract_violations() {
    expect_invalid_argument([] {
        ModelRecord record = sample_model_record();
        record.format_version = std::string(kModelRecordV1);
        static_cast<void>(model_record_fingerprint(record));
    });
    expect_invalid_argument([] {
        ModelRecord record = sample_model_record();
        record.board.pop_back();
        static_cast<void>(model_record_fingerprint(record));
    });
    expect_invalid_argument([] {
        ModelRecord record = sample_model_record();
        record.candidates[0].value.scale_id.clear();
        static_cast<void>(model_record_fingerprint(record));
    });
    expect_invalid_argument([] {
        ModelRecord record = sample_model_record();
        record.candidates[0].value.value = std::nan("");
        static_cast<void>(model_record_fingerprint(record));
    });
    expect_invalid_argument([] {
        ModelRecord record = sample_model_record();
        record.identity.model_fingerprint = "sha256:abc";
        static_cast<void>(model_record_fingerprint(record));
    });
}

void test_model_record_envelope_puts_model_parent_first() {
    const ModelRecord record = sample_model_record();
    ArtifactRef dataset_parent;
    dataset_parent.type = ArtifactType::Dataset;
    dataset_parent.fingerprint = fingerprint_bytes("dataset");

    const ArtifactEnvelope envelope = make_model_record_envelope(record, {dataset_parent});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::Dataset);
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "standard.v1");
    KADOKA_REQUIRE(envelope.board_size.value_or(0) == 4);
    KADOKA_REQUIRE(envelope.config_fingerprint == model_record_fingerprint(record));
    KADOKA_REQUIRE(envelope.parents.size() == 2);
    KADOKA_REQUIRE(envelope.parents[0].type == ArtifactType::Model);
    KADOKA_REQUIRE(envelope.parents[0].fingerprint == record.identity.model_fingerprint);
    KADOKA_REQUIRE(envelope.parents[1].type == ArtifactType::Dataset);

    // 内容が変われば envelope の fingerprint も変わる
    ModelRecord changed = record;
    changed.decision = decision_pass();
    KADOKA_REQUIRE(make_model_record_envelope(changed, {dataset_parent}).fingerprint != envelope.fingerprint);
}

void test_model_record_envelope_does_not_invent_unknown_model() {
    ModelRecord record = sample_model_record();
    record.identity.model_fingerprint.clear();
    const ArtifactEnvelope envelope = make_model_record_envelope(record, {});
    validate_envelope(envelope);
    // 未知のモデルは親の参照にしない
    KADOKA_REQUIRE(envelope.parents.empty());
}

void test_model_record_envelope_rejects_duplicate_model_parent() {
    const ModelRecord record = sample_model_record();
    ArtifactRef same_model;
    same_model.type = ArtifactType::Model;
    same_model.fingerprint = record.identity.model_fingerprint;
    // 呼び出し側が同じモデルを重ねて渡すと、作った envelope は検査で拒否される
    const ArtifactEnvelope envelope = make_model_record_envelope(record, {same_model});
    expect_invalid_argument([&] { validate_envelope(envelope); });
}

// 同じ規則の記録は通し、規則の違う記録が混ざると拒否する（#389）
void test_records_in_a_dataset_share_one_ruleset() {
    const ModelRecord standard = sample_model_record();
    ModelRecord misere = sample_model_record();
    misere.ruleset = RulesetIdentity{GameVariant::Misere, 1};
    check_records_share_ruleset({});
    check_records_share_ruleset({standard, standard});
    expect_invalid_argument([&] { check_records_share_ruleset({standard, misere}); });
    // 版だけが違う規則も拒否する
    ModelRecord newer = sample_model_record();
    newer.ruleset.rules_version = 2;
    expect_invalid_argument([&] { check_records_share_ruleset({standard, newer}); });
}

// 定石の表の envelope は、表の fingerprint と規則を持つ（#399）
void test_opening_book_envelope_follows_table_and_rules() {
    const opening::OpeningBook standard =
        opening::OpeningBook::from_entries(8, RulesetIdentity{GameVariant::Standard, 1}, {});
    const opening::OpeningBook misere =
        opening::OpeningBook::from_entries(8, RulesetIdentity{GameVariant::Misere, 1}, {});
    const ArtifactEnvelope envelope =
        make_opening_book_envelope(standard, fingerprint_bytes("book-code"), {model_ref("source")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::Book);
    KADOKA_REQUIRE(envelope.config_fingerprint == standard.fingerprint());
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "standard.v1");
    KADOKA_REQUIRE(envelope.board_size.value_or(0) == 8);
    // 規則が違う表は別の envelope になる
    const ArtifactEnvelope other =
        make_opening_book_envelope(misere, fingerprint_bytes("book-code"), {model_ref("source")});
    KADOKA_REQUIRE(other.fingerprint != envelope.fingerprint);
    KADOKA_REQUIRE(rules_identity_text(other.rules_identity) == "misere.v1");
    // 不正な code_fingerprint は拒否する
    expect_invalid_argument([&] { static_cast<void>(make_opening_book_envelope(standard, "bad", {})); });
}

// 学習 run の envelope は、学習の結果に影響する項目で fingerprint が決まる（#399）
void test_training_run_envelope_follows_run_content() {
    simple_learning::ArtifactMetadata metadata;
    metadata.model_id = "run-model";
    metadata.init_seed = 7;
    metadata.training_seed = 8;
    metadata.training_examples = 100;
    metadata.training_updates = 20;
    metadata.trainer_version = "trainer.v1";
    const ArtifactEnvelope envelope =
        make_training_run_envelope(metadata, fingerprint_bytes("train-code"), {model_ref("dataset")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::TrainingRun);
    KADOKA_REQUIRE(envelope.board_size.value_or(0) == 10);
    KADOKA_REQUIRE(envelope.config_fingerprint == training_run_fingerprint(metadata));

    simple_learning::ArtifactMetadata more = metadata;
    more.training_updates = 21;
    KADOKA_REQUIRE(training_run_fingerprint(more) != training_run_fingerprint(metadata));
    KADOKA_REQUIRE(make_training_run_envelope(more, fingerprint_bytes("train-code"), {model_ref("dataset")}).fingerprint !=
                   envelope.fingerprint);

    simple_learning::ArtifactMetadata unnamed = metadata;
    unnamed.model_id.clear();
    expect_invalid_argument([&] { static_cast<void>(training_run_fingerprint(unnamed)); });
    expect_invalid_argument([&] { static_cast<void>(make_training_run_envelope(metadata, "bad", {})); });
}

// 記録の入力契約・手の表現・盤面が実行時と一致する時だけ通す（#406）
void test_record_input_contract_must_match_runtime() {
    const ModelRecord record = sample_model_record();  // 4x4・core_state・row_col
    InputContract runtime;
    runtime.name = "kadoka.core_state.v1";
    runtime.board_size = 4;
    runtime.input_size = 16;
    runtime.move_encoding = "kadoka.move.row_col.v1";
    runtime.perspective = "side_to_move";
    check_record_input_contract(record, runtime);

    InputContract bigger = runtime;
    bigger.board_size = 8;
    expect_invalid_argument([&] { check_record_input_contract(record, bigger); });
    InputContract other_move = runtime;
    other_move.move_encoding = "kadoka.move.index.v1";
    expect_invalid_argument([&] { check_record_input_contract(record, other_move); });
    InputContract other_name = runtime;
    other_name.name = "kadoka.other.v1";
    expect_invalid_argument([&] { check_record_input_contract(record, other_name); });
    InputContract broken = runtime;
    broken.input_size = 0;
    expect_invalid_argument([&] { check_record_input_contract(record, broken); });
}

// 規則が一致する記録だけを学習の1例にし、規則の違う記録は混ぜない（#389）
void test_record_to_training_example_keeps_ruleset() {
    Board initial(simple_learning::kBoardSize10);
    initial.reset();
    ModelRecord record;
    record.model_id = "training-model";
    record.game_id = "game-train";
    record.ply = 0;
    record.board_size = simple_learning::kBoardSize10;
    record.player = Player::Black;
    record.ruleset = RulesetIdentity{GameVariant::Standard, 1};
    record.board.clear();
    for (std::size_t row = 0; row < record.board_size; ++row) {
        for (std::size_t col = 0; col < record.board_size; ++col) {
            record.board.push_back(initial.at(Position{row, col}));
        }
    }
    const std::vector<Position> moves = rules::legal_moves(initial, Player::Black);
    KADOKA_REQUIRE(!moves.empty());
    record.decision = decision_from_move(moves.front());

    const RecordTrainingExample example = record_to_training_example(record, record.ruleset);
    KADOKA_REQUIRE(example.ruleset.variant == GameVariant::Standard);
    KADOKA_REQUIRE(!example.is_pass);
    KADOKA_REQUIRE(example.selected_index == moves.front().row * 10 + moves.front().col);
    KADOKA_REQUIRE(example.encoded.legal[example.selected_index]);

    // 期待と違う規則（Misère）の記録は拒否する
    expect_invalid_argument([&] {
        static_cast<void>(record_to_training_example(record, RulesetIdentity{GameVariant::Misere, 1}));
    });
    // 盤面が 10x10 でない記録は拒否する
    ModelRecord small = sample_model_record();
    expect_invalid_argument([&] {
        static_cast<void>(record_to_training_example(small, small.ruleset));
    });
    // 学習の正解にならない判断は拒否する
    ModelRecord timed_out = record;
    timed_out.decision = decision_timeout();
    expect_invalid_argument([&] {
        static_cast<void>(record_to_training_example(timed_out, timed_out.ruleset));
    });
}

// 昇格は、判定で評価した候補の fingerprint と一致する成果物だけに許す（#430）
void test_promotion_publishes_only_the_evaluated_candidate() {
    const std::string candidate = model_ref("candidate").fingerprint;
    const std::string champion = model_ref("champion").fingerprint;
    const ArtifactEnvelope decision = make_promotion_decision_envelope(
        sample_decision(), fingerprint_bytes("code"), RulesetIdentity{GameVariant::Standard, 1},
        {model_ref("candidate"), model_ref("champion")});
    check_promotion_target(decision, candidate, candidate);

    // チャンピオンや、評価していない版は拒否する
    expect_invalid_argument([&] { check_promotion_target(decision, candidate, champion); });
    expect_invalid_argument([&] { check_promotion_target(decision, candidate, fingerprint_bytes("other")); });
    // 評価していない候補は、判定の対象にならない
    expect_invalid_argument([&] { check_promotion_target(decision, fingerprint_bytes("unseen"), fingerprint_bytes("unseen")); });
    // 判定ではない envelope は拒否する
    expect_invalid_argument([&] {
        check_promotion_target(ArtifactEnvelope{}, candidate, candidate);
    });
}

// 実行環境の fingerprint は内容で決まり、違う項目を名前で返し、一致を要求できる（#402）
void test_execution_environment_identity() {
    ExecutionEnvironment base;
    base.os = "linux-6";
    base.arch = "x86_64";
    base.compiler = "gcc-13";
    base.build_type = "Release";
    base.cpu_model = "model-a";
    base.logical_cpus = 4;
    const std::string expected = execution_environment_fingerprint(base);
    KADOKA_REQUIRE(expected.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(execution_environment_fingerprint(base) == expected);

    ExecutionEnvironment faster = base;
    faster.cpu_model = "model-b";
    faster.logical_cpus = 8;
    KADOKA_REQUIRE(execution_environment_fingerprint(faster) != expected);
    const std::vector<std::string> names = environment_mismatches(base, faster);
    KADOKA_REQUIRE(names.size() == 2);
    KADOKA_REQUIRE(names[0] == "cpu_model");
    KADOKA_REQUIRE(names[1] == "logical_cpus");
    expect_invalid_argument([&] { require_environment_match(base, faster); });
    require_environment_match(base, base);

    // 必須の項目が空、または論理 CPU が 0 の環境は拒否する
    ExecutionEnvironment unnamed = base;
    unnamed.compiler.clear();
    expect_invalid_argument([&] { static_cast<void>(execution_environment_fingerprint(unnamed)); });
    ExecutionEnvironment no_cpu = base;
    no_cpu.logical_cpus = 0;
    expect_invalid_argument([&] { static_cast<void>(execution_environment_fingerprint(no_cpu)); });
}

// ハードウェアの違いは警告に出し、ソフトウェアの違いは警告に含めない（#402）
void test_hardware_differences_are_warnings() {
    ExecutionEnvironment base;
    base.os = "linux-6";
    base.arch = "x86_64";
    base.compiler = "gcc-13";
    base.build_type = "Release";
    base.cpu_model = "model-a";
    base.logical_cpus = 4;
    KADOKA_REQUIRE(environment_warnings(base, base).empty());

    ExecutionEnvironment faster = base;
    faster.cpu_model = "model-b";
    KADOKA_REQUIRE(environment_warnings(base, faster).size() == 1);
    ExecutionEnvironment other_compiler = base;
    other_compiler.compiler = "clang-18";
    KADOKA_REQUIRE(environment_warnings(base, other_compiler).empty());
    expect_invalid_argument([&] { require_environment_match(base, other_compiler); });
}

// fast profile の昇格は環境の一致を要求し、それ以外は違いを警告にする（#402）
void test_fast_profile_requires_matching_environment() {
    ExecutionEnvironment base;
    base.os = "linux-6";
    base.arch = "x86_64";
    base.compiler = "gcc-13";
    base.build_type = "Release";
    base.cpu_model = "model-a";
    base.logical_cpus = 4;
    ExecutionEnvironment faster = base;
    faster.cpu_model = "model-b";
    // 一致する fast profile は通る
    KADOKA_REQUIRE(check_fast_profile_promotion(base, base, true).empty());
    // 違う fast profile は拒否する
    expect_invalid_argument([&] { static_cast<void>(check_fast_profile_promotion(base, faster, true)); });
    // fast profile でない昇格は、違いを警告として返す
    KADOKA_REQUIRE(check_fast_profile_promotion(base, faster, false).size() == 1);
}

// 実行環境の記録は読み直すと同じになり、書き換えると fingerprint の照合で拒否する（#402）
void test_execution_environment_record_round_trips() {
    ExecutionEnvironment env;
    env.os = "linux-6";
    env.arch = "x86_64";
    env.compiler = "gcc-13";
    env.build_type = "Release";
    env.cpu_model = "model \"a\"";
    env.logical_cpus = 8;
    const std::string text = execution_environment_json(env);
    const ExecutionEnvironment back = parse_execution_environment_json(text);
    KADOKA_REQUIRE(execution_environment_fingerprint(back) == execution_environment_fingerprint(env));
    KADOKA_REQUIRE(back.cpu_model == env.cpu_model);
    KADOKA_REQUIRE(back.logical_cpus == 8);

    // 数だけを書き換える（JSON は正しいまま）。fingerprint の照合で拒否されることを確かめる
    std::string forged = text;
    const std::string literal = "\"logical_cpus\":\"8\"";
    forged.replace(forged.find(literal), literal.size(), "\"logical_cpus\":\"16\"");
    bool mismatch = false;
    try {
        static_cast<void>(parse_execution_environment_json(forged));
    } catch (const std::invalid_argument& error) {
        mismatch = std::string(error.what()).find("does not match") != std::string::npos;
    }
    KADOKA_REQUIRE(mismatch);
    std::string extra = text;
    extra.insert(1, "\"extra\":1,");
    expect_invalid_argument([&] { static_cast<void>(parse_execution_environment_json(extra)); });
    expect_invalid_argument([&] { static_cast<void>(parse_execution_environment_json("[]")); });
}

// ベンチマークの同一性は報告する指標（単位・版を含む）で決まる（#413）
void test_benchmark_identity_follows_metric_registry() {
    const std::vector<MetricDescriptor> metrics{
        MetricDescriptor{"ai.time", "total_ai_think_us", "us", 1, true},
        MetricDescriptor{"ai.search", "total_nodes", "nodes", 1, false},
    };
    const RulesetIdentity rules{GameVariant::Standard, 1};
    const ArtifactEnvelope bench = make_benchmark_envelope(metrics, fingerprint_bytes("bench"), rules, {model_ref("subject")});
    validate_envelope(bench);
    KADOKA_REQUIRE(bench.type == ArtifactType::Benchmark);
    // 指標の並びが違っても同じ
    const std::vector<MetricDescriptor> reversed{metrics[1], metrics[0]};
    KADOKA_REQUIRE(make_benchmark_envelope(reversed, fingerprint_bytes("bench"), rules, {model_ref("subject")}).fingerprint ==
                   bench.fingerprint);
    // 単位が違えば、別のベンチマーク
    std::vector<MetricDescriptor> changed = metrics;
    changed[0].unit = "ms";
    KADOKA_REQUIRE(make_benchmark_envelope(changed, fingerprint_bytes("bench"), rules, {model_ref("subject")}).fingerprint !=
                   bench.fingerprint);
    expect_invalid_argument([&] { static_cast<void>(make_benchmark_envelope({}, "bad", rules, {})); });
}

// 再ラベルの手順は、結果に影響する予算とエンジンの設定で決まり、チェックポイントと計測では変わらない（#399）
void test_relabel_recipe_identity() {
    RelabelBudget budget;
    RelabelEngineSpec engine;
    engine.manifest_path = "packages/a/manifest.json";
    engine.seed = 3;
    engine.search_config = "depth=8";
    const RulesetIdentity rules{GameVariant::Standard, 1};
    const ArtifactEnvelope recipe =
        make_relabel_recipe_envelope(budget, {engine}, fingerprint_bytes("relabel"), rules, 8, {model_ref("engine")});
    validate_envelope(recipe);
    KADOKA_REQUIRE(recipe.type == ArtifactType::DatasetRecipe);

    // チェックポイントと計測の設定は、同一性を変えない
    RelabelBudget timed = budget;
    timed.benchmark_engines = true;
    timed.checkpoint.checkpoint_path = "resume.ckpt";
    KADOKA_REQUIRE(make_relabel_recipe_envelope(timed, {engine}, fingerprint_bytes("relabel"), rules, 8, {model_ref("engine")})
                       .fingerprint == recipe.fingerprint);
    // 予算や探索の設定が違えば、別の手順になる
    RelabelBudget bigger = budget;
    bigger.max_positions = 200;
    KADOKA_REQUIRE(make_relabel_recipe_envelope(bigger, {engine}, fingerprint_bytes("relabel"), rules, 8, {model_ref("engine")})
                       .fingerprint != recipe.fingerprint);
    RelabelEngineSpec other = engine;
    other.search_config = "depth=9";
    KADOKA_REQUIRE(make_relabel_recipe_envelope(budget, {other}, fingerprint_bytes("relabel"), rules, 8, {model_ref("engine")})
                       .fingerprint != recipe.fingerprint);
    expect_invalid_argument([&] {
        static_cast<void>(make_relabel_recipe_envelope(budget, {engine}, "bad", rules, 8, {}));
    });
}

// 対称変換で同じ局面の記録は、最初の1つだけ残る。規則や手番が違えば残す（#458）
void test_dataset_dedup_keeps_first_symmetric_position() {
    ModelRecord first = sample_model_record();
    first.board_size = 4;
    ModelRecord same = first;  // 同じ局面の記録（記録の内容は同じ）
    ModelRecord other_side = first;
    other_side.player = Player::White;
    const std::vector<ModelRecord> kept = dedupe_model_records({first, same, other_side});
    KADOKA_REQUIRE(kept.size() == 2);
    KADOKA_REQUIRE(kept[0].player == Player::Black);
    KADOKA_REQUIRE(kept[1].player == Player::White);
    KADOKA_REQUIRE(dedupe_model_records({}).empty());
}

// モデルパックの envelope は、正規の宣言の内容で fingerprint が決まり、版が違えば別になる（#397）
void test_model_pack_envelope_follows_declaration() {
    const std::string sha = "sha256:" + std::string(64, 'a');
    const auto pack_json = [&](const std::string& version) {
        return std::string(R"({"schema_id":"kadoka.model_pack","schema_version":1,"id":"adv.alpha","version":")") + version +
               R"(","model_class":"advanced","model_type":"policy_value","capability":{"supported_board_sizes":[8,10],)"
               R"("player_selectable_board_sizes":[8],"supported_variants":["standard"],"roles":["player","benchmark"],)"
               R"("capability_version":1},"resources":{"ram_mb":2048,"gpu":"gpu_optional","threads":4,"expected_move_ms":300},)"
               R"("artifacts":[{"path":"weights/model.bin","size_bytes":1024,"sha256":")" + sha +
               R"("}],"license":"CC0-1.0","training_version":"t-2026-01","strength_estimate":"dan band 3"})";
    };
    const ModelPackManifest pack = parse_model_pack_manifest(pack_json("1.0.0"));
    const ArtifactEnvelope envelope = make_model_pack_envelope(pack, fingerprint_bytes("pack-code"), {model_ref("member")});
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::ModelPack);
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "standard.v1");
    KADOKA_REQUIRE(!envelope.board_size.has_value());  // 2 つの大きさを対応するので盤面に依らない扱い
    // 同じ宣言は同じ envelope。版が違えば別の envelope
    KADOKA_REQUIRE(make_model_pack_envelope(parse_model_pack_manifest(pack_json("1.0.0")), fingerprint_bytes("pack-code"),
                                            {model_ref("member")}).fingerprint == envelope.fingerprint);
    KADOKA_REQUIRE(make_model_pack_envelope(parse_model_pack_manifest(pack_json("1.0.1")), fingerprint_bytes("pack-code"),
                                            {model_ref("member")}).fingerprint != envelope.fingerprint);
    expect_invalid_argument([&] { static_cast<void>(make_model_pack_envelope(pack, "bad", {})); });
}

}  // namespace

int main() {
    try {
        test_ruleset_text();
        test_dataset_metadata_is_excluded();
        test_dataset_order_rules();
        test_dataset_envelope_validates_and_changes_with_search_config();
        test_dataset_rejects_invalid_code_fingerprint();
        test_decision_fingerprint_follows_evidence();
        test_decision_game_order_does_not_matter();
        test_decision_envelope_requires_model_parents();
        test_model_record_fingerprint_ignores_candidate_order_and_diagnostics();
        test_model_record_fingerprint_follows_decision_and_score_semantics();
        test_model_record_rejects_contract_violations();
        test_model_record_envelope_puts_model_parent_first();
        test_model_record_envelope_does_not_invent_unknown_model();
        test_model_record_envelope_rejects_duplicate_model_parent();
        test_records_in_a_dataset_share_one_ruleset();
        test_opening_book_envelope_follows_table_and_rules();
        test_promotion_publishes_only_the_evaluated_candidate();
        test_execution_environment_identity();
        test_hardware_differences_are_warnings();
        test_execution_environment_record_round_trips();
        test_benchmark_identity_follows_metric_registry();
        test_relabel_recipe_identity();
        test_dataset_dedup_keeps_first_symmetric_position();
        test_model_pack_envelope_follows_declaration();
        test_fast_profile_requires_matching_environment();
        test_training_run_envelope_follows_run_content();
        test_record_input_contract_must_match_runtime();
        test_record_to_training_example_keeps_ruleset();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "artifact adapter tests: OK\n";
    return 0;
}
