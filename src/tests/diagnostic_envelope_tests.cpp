#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/diagnostic_envelope.hpp"
#include "kadoka_othello/external_ai_session.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/model_data.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

constexpr const char* kValidFingerprint = "fnv1a64:0123456789abcdef";

// think() の戻り値の型を、コンパイル時に確かめる（#387 の allocation の境界）
// 構造の検査だけで、実行時の allocation は測っていない
static_assert(std::is_same_v<
                  decltype(std::declval<IAIEngine&>().think(std::declval<const AIInput&>())),
                  AIOutput>,
              "IAIEngine::think() は AIOutput を返す（envelope を返さない）");
static_assert(std::is_same_v<decltype(&ExternalAISession::think),
                             AIOutput (ExternalAISession::*)(const AIInput&)>,
              "ExternalAISession::think() は AIOutput を返す（envelope を返さない）");

// think() の結果（AIOutput）と envelope の間に、変換の経路が無いことを確かめる
static_assert(!std::is_convertible_v<AIOutput, DiagnosticEnvelope>,
              "AIOutput から DiagnosticEnvelope へ暗黙に変換できてはならない");
static_assert(!std::is_convertible_v<DiagnosticEnvelope, AIOutput>,
              "DiagnosticEnvelope から AIOutput へ暗黙に変換できてはならない");
static_assert(!std::is_constructible_v<AIOutput, DiagnosticEnvelope>,
              "AIOutput は DiagnosticEnvelope から作れてはならない");

// Dataset・Record の型と envelope の間に、変換の経路が無いことを確かめる
static_assert(!std::is_convertible_v<ModelRecord, DiagnosticEnvelope>,
              "ModelRecord は DiagnosticEnvelope へ変換できてはならない");
static_assert(!std::is_convertible_v<DiagnosticEnvelope, ModelRecord>,
              "DiagnosticEnvelope は ModelRecord へ変換できてはならない");
static_assert(!std::is_convertible_v<DatasetEntry, DiagnosticEnvelope>,
              "DatasetEntry は DiagnosticEnvelope へ変換できてはならない");
static_assert(!std::is_convertible_v<DiagnosticEnvelope, DatasetEntry>,
              "DiagnosticEnvelope は DatasetEntry へ変換できてはならない");
static_assert(!std::is_convertible_v<ArtifactRecord, DiagnosticEnvelope>,
              "ArtifactRecord は DiagnosticEnvelope へ変換できてはならない");
static_assert(!std::is_convertible_v<GameRecord, DiagnosticEnvelope>,
              "GameRecord は DiagnosticEnvelope へ変換できてはならない");
static_assert(!std::is_constructible_v<ModelRecord, DiagnosticEnvelope>,
              "ModelRecord は DiagnosticEnvelope から作れてはならない");
static_assert(!std::is_constructible_v<DatasetEntry, DiagnosticEnvelope>,
              "DatasetEntry は DiagnosticEnvelope から作れてはならない");

// 盤面が空の 8x8 の局面の同一性を作る
PositionIdentity empty_position() {
    PositionIdentity identity;
    identity.board_size = 8;
    identity.board = std::string(64, '.');
    return identity;
}

// 検査が通る基本の envelope を作る
DiagnosticEnvelope valid_envelope() {
    DiagnosticEnvelope envelope;
    envelope.config_fingerprint = kValidFingerprint;
    envelope.position = empty_position();
    envelope.selected_move = Position{2, 3};
    envelope.elapsed_ms = 12;
    DiagnosticSection phase;
    phase.component = "phase";
    phase.schema_version = 1;
    phase.entries = {AIDiagnostic{"phase.primary", "midgame"}, AIDiagnostic{"phase.ply", "20"}};
    envelope.sections.push_back(phase);
    return envelope;
}

// 名前の長さだけを変えた文字列を作る（英小文字 a のみ）
std::string name_of_length(std::size_t length) {
    return std::string(length, 'a');
}

// 形式が正しい envelope を保つ前提で、1つの変更を加えて検査結果を返す
template <typename Change>
bool valid_after(Change change) {
    DiagnosticEnvelope envelope = valid_envelope();
    change(envelope);
    return validate_diagnostic_envelope(envelope);
}

void test_normal_envelope_is_accepted() {
    KADOKA_REQUIRE(validate_diagnostic_envelope(valid_envelope()));

    // 省略できる項目（局面・手・時間）が無くても、設定の fingerprint があれば受理する
    DiagnosticEnvelope minimal;
    minimal.config_fingerprint = kValidFingerprint;
    KADOKA_REQUIRE(validate_diagnostic_envelope(minimal));

    // section が空でも受理する
    DiagnosticEnvelope empty_section = valid_envelope();
    empty_section.sections = {DiagnosticSection{"search", 1, {}}};
    KADOKA_REQUIRE(validate_diagnostic_envelope(empty_section));

    // 空の value は1行の値として受理する
    KADOKA_REQUIRE(valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"phase.reason", ""});
    }));
}

void test_common_fields_are_kept_as_given() {
    const DiagnosticEnvelope envelope = valid_envelope();
    KADOKA_REQUIRE(envelope.schema_version == kDiagnosticEnvelopeSchemaVersion);
    KADOKA_REQUIRE(envelope.position.has_value());
    KADOKA_REQUIRE(envelope.selected_move.has_value());
    KADOKA_REQUIRE(envelope.selected_move->row == 2 && envelope.selected_move->col == 3);
    KADOKA_REQUIRE(envelope.elapsed_ms.value() == 12);
    KADOKA_REQUIRE(std::string(kDiagnosticEnvelopeSchemaId) == "kadoka.diagnostics.v1");
}

void test_find_section_by_component() {
    const DiagnosticEnvelope envelope = valid_envelope();
    const DiagnosticSection* found = find_diagnostic_section(envelope, "phase");
    KADOKA_REQUIRE(found != nullptr);
    KADOKA_REQUIRE(found->entries.size() == 2);
    KADOKA_REQUIRE(find_diagnostic_section(envelope, "search") == nullptr);
}

void test_invalid_schema_version_is_rejected() {
    // 0 は版として無効
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.schema_version = 0; }));
    // 読める版より新しい版は、項目の意味が変わりうるため拒否する
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.schema_version = kDiagnosticEnvelopeSchemaVersion + 1;
    }));
    // section の版が 0 は無効
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.sections[0].schema_version = 0; }));
}

void test_invalid_fingerprint_is_rejected() {
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.config_fingerprint.clear(); }));
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.config_fingerprint = "sha1:0123456789abcdef"; }));
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.config_fingerprint = "fnv1a64:0123"; }));
}

void test_invalid_position_is_rejected() {
    // 盤面の文字数が大きさと合わない
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.position->board = std::string(63, '.'); }));
    // 石として使えない文字
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.position->board[5] = 'x'; }));
    // 盤面の大きさが 0
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.position->board_size = 0;
        e.position->board.clear();
    }));
}

void test_selected_move_bounds_follow_the_position() {
    // 盤面の内側の最後の目は受理する
    KADOKA_REQUIRE(valid_after([](DiagnosticEnvelope& e) { e.selected_move = Position{7, 7}; }));
    // 盤面の外の目は拒否する（行と列のどちらでも）
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.selected_move = Position{8, 0}; }));
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.selected_move = Position{0, 8}; }));
    // 局面が無い時は盤面の範囲を見ないため受理する
    KADOKA_REQUIRE(valid_after([](DiagnosticEnvelope& e) {
        e.position.reset();
        e.selected_move = Position{100, 100};
    }));
}

void test_component_names_follow_the_format() {
    // 1文字と、長さの上限ちょうどは受理する（境界）
    KADOKA_REQUIRE(validate_diagnostic_name("a"));
    KADOKA_REQUIRE(validate_diagnostic_name(name_of_length(kDiagnosticNameMaxLength)));
    KADOKA_REQUIRE(validate_diagnostic_name("dan.trace_2"));
    KADOKA_REQUIRE(validate_diagnostic_name("phase.blend.opening"));

    // 上限を1つ超える長さは拒否する（境界）
    KADOKA_REQUIRE(!validate_diagnostic_name(name_of_length(kDiagnosticNameMaxLength + 1)));
    KADOKA_REQUIRE(!validate_diagnostic_name(""));
    // 大文字・空白・記号は拒否する
    KADOKA_REQUIRE(!validate_diagnostic_name("Phase"));
    KADOKA_REQUIRE(!validate_diagnostic_name("phase x"));
    KADOKA_REQUIRE(!validate_diagnostic_name("phase-x"));
    // 区切りの . の位置が不正な名前は拒否する
    KADOKA_REQUIRE(!validate_diagnostic_name(".phase"));
    KADOKA_REQUIRE(!validate_diagnostic_name("phase."));
    KADOKA_REQUIRE(!validate_diagnostic_name("phase..blend"));
}

void test_invalid_sections_are_rejected() {
    // 形式の悪い component 名
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.sections[0].component = "Phase"; }));
    // 同じ component が2つある
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) { e.sections.push_back(e.sections[0]); }));
}

void test_invalid_entries_are_rejected() {
    // 形式の悪い key
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"Bad Key", "1"});
    }));
    // key が空
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"", "1"});
    }));
    // 同じ key が section の中で2回ある
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"phase.ply", "21"});
    }));
    // value に改行がある（1行1項目の出力を壊すため）
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"phase.note", "a\nb"});
    }));
    KADOKA_REQUIRE(!valid_after([](DiagnosticEnvelope& e) {
        e.sections[0].entries.push_back(AIDiagnostic{"phase.note", "a\rb"});
    }));
}

void test_same_key_in_different_sections_is_allowed() {
    // 一意性は section の中だけで見る。別の component に同じ key があっても拒否しない
    KADOKA_REQUIRE(valid_after([](DiagnosticEnvelope& e) {
        DiagnosticSection search;
        search.component = "search";
        search.entries = {AIDiagnostic{"phase.ply", "5"}};
        e.sections.push_back(search);
    }));
}

void test_unknown_component_is_kept_and_accepted() {
    // reader が知らない component は、中身を解釈せずに受理して保持する（前方互換）
    DiagnosticEnvelope envelope = valid_envelope();
    DiagnosticSection future;
    future.component = "future.engine";
    future.schema_version = 7;
    future.entries = {AIDiagnostic{"future.unknown_key", "kept"}};
    envelope.sections.push_back(future);

    KADOKA_REQUIRE(validate_diagnostic_envelope(envelope));
    const DiagnosticSection* found = find_diagnostic_section(envelope, "future.engine");
    KADOKA_REQUIRE(found != nullptr);
    KADOKA_REQUIRE(found->schema_version == 7);
    KADOKA_REQUIRE(found->entries.size() == 1);
    KADOKA_REQUIRE(found->entries[0].key == "future.unknown_key");
    KADOKA_REQUIRE(found->entries[0].value == "kept");
}

void test_unknown_key_in_known_component_is_kept() {
    // 既知の component に、未知の key があっても拒否せず保持する
    DiagnosticEnvelope envelope = valid_envelope();
    envelope.sections[0].entries.push_back(AIDiagnostic{"phase.future_key", "1"});
    KADOKA_REQUIRE(validate_diagnostic_envelope(envelope));
    KADOKA_REQUIRE(envelope.sections[0].entries.size() == 3);
}

/*
{
  "責務": { "make_inspection_with": "テスト用に Move の判断結果と、与えた診断を持つ解析結果を作る" },
  "引数": { "diagnostics": "解析結果へ入れる診断" },
  "戻り値": { "AIInspection": "envelope は付いていない解析結果" }
}
*/
AIInspection make_inspection_with(std::vector<AIDiagnostic> diagnostics) {
    AIInspection inspection;
    inspection.output = AIOutput(Position{2, 3});
    inspection.diagnostics = std::move(diagnostics);
    return inspection;
}

/*
{
  "責務": { "test_attach_envelope_maps_diagnostics_without_loss": "正常: 診断が欠落も並べ替えもなく1つの section へ写り、元の診断は変わらないことを確かめる（#387）" }
}
*/
void test_attach_envelope_maps_diagnostics_without_loss() {
    AIInspection inspection = make_inspection_with(
        {AIDiagnostic{"nodes", "250000"}, AIDiagnostic{"unknown_key", "kept"}});
    KADOKA_REQUIRE(inspection.envelope == nullptr);

    KADOKA_REQUIRE(attach_diagnostic_envelope(inspection, kValidFingerprint, empty_position(), 7));
    KADOKA_REQUIRE(inspection.envelope != nullptr);
    KADOKA_REQUIRE(validate_diagnostic_envelope(*inspection.envelope));
    KADOKA_REQUIRE(inspection.envelope->config_fingerprint == kValidFingerprint);
    KADOKA_REQUIRE(inspection.envelope->selected_move.has_value());
    KADOKA_REQUIRE(inspection.envelope->selected_move->row == 2 && inspection.envelope->selected_move->col == 3);
    KADOKA_REQUIRE(inspection.envelope->elapsed_ms == 7);

    const DiagnosticSection* section = find_diagnostic_section(*inspection.envelope, "inspect");
    KADOKA_REQUIRE(section != nullptr);
    KADOKA_REQUIRE(section->entries.size() == 2);
    KADOKA_REQUIRE(section->entries[0].key == "nodes" && section->entries[0].value == "250000");
    KADOKA_REQUIRE(section->entries[1].key == "unknown_key" && section->entries[1].value == "kept");

    // 既存の diagnostics は変わらない
    KADOKA_REQUIRE(inspection.diagnostics.size() == 2);
    KADOKA_REQUIRE(inspection.diagnostics[0].key == "nodes");
}

/*
{
  "責務": { "test_attach_envelope_boundaries": "境界: 診断が空・Pass の判断・key が64字と65字の場合の扱いを確かめる" }
}
*/
void test_attach_envelope_boundaries() {
    // 診断が空でも付く（section は空）
    AIInspection empty = make_inspection_with({});
    KADOKA_REQUIRE(attach_diagnostic_envelope(empty, kValidFingerprint));
    KADOKA_REQUIRE(find_diagnostic_section(*empty.envelope, "inspect")->entries.empty());
    KADOKA_REQUIRE(!empty.envelope->position.has_value());
    KADOKA_REQUIRE(!empty.envelope->elapsed_ms.has_value());

    // Pass の判断では手を捏造しない
    AIInspection pass = make_inspection_with({});
    pass.output.decision = decision_pass();
    KADOKA_REQUIRE(attach_diagnostic_envelope(pass, kValidFingerprint));
    KADOKA_REQUIRE(!pass.envelope->selected_move.has_value());

    // key の長さの境界（64字は付き、65字は付かない）
    AIInspection at_limit = make_inspection_with({AIDiagnostic{name_of_length(kDiagnosticNameMaxLength), "v"}});
    KADOKA_REQUIRE(attach_diagnostic_envelope(at_limit, kValidFingerprint));
    AIInspection over_limit =
        make_inspection_with({AIDiagnostic{name_of_length(kDiagnosticNameMaxLength + 1), "v"}});
    KADOKA_REQUIRE(!attach_diagnostic_envelope(over_limit, kValidFingerprint));
}

/*
{
  "責務": { "test_attach_envelope_rejects_lossy_mapping": "拒否: 無損失で写せない診断・不正な fingerprint では envelope を付けず、既存の診断は残ることを確かめる" }
}
*/
void test_attach_envelope_rejects_lossy_mapping() {
    const std::vector<std::vector<AIDiagnostic>> bad_cases = {
        {AIDiagnostic{"Upper", "v"}},                          // key の形式違反
        {AIDiagnostic{"a", "1"}, AIDiagnostic{"a", "2"}},      // key の重複
        {AIDiagnostic{"a", "line1\nline2"}},                   // value に改行
        {AIDiagnostic{"", "v"}},                               // 空の key
    };
    for (const auto& diagnostics : bad_cases) {
        AIInspection inspection = make_inspection_with(diagnostics);
        KADOKA_REQUIRE(!attach_diagnostic_envelope(inspection, kValidFingerprint));
        KADOKA_REQUIRE(inspection.envelope == nullptr);
        KADOKA_REQUIRE(inspection.diagnostics.size() == diagnostics.size());
    }

    AIInspection bad_fingerprint = make_inspection_with({AIDiagnostic{"nodes", "1"}});
    KADOKA_REQUIRE(!attach_diagnostic_envelope(bad_fingerprint, "not-a-fingerprint"));
    KADOKA_REQUIRE(bad_fingerprint.envelope == nullptr);

    // 失敗しても、すでに付いている envelope は変えない
    AIInspection kept = make_inspection_with({AIDiagnostic{"nodes", "1"}});
    KADOKA_REQUIRE(attach_diagnostic_envelope(kept, kValidFingerprint));
    const auto before = kept.envelope;
    kept.diagnostics.push_back(AIDiagnostic{"Bad", "v"});
    KADOKA_REQUIRE(!attach_diagnostic_envelope(kept, kValidFingerprint));
    KADOKA_REQUIRE(kept.envelope == before);
}

}  // namespace

// 型付きの例の section（feature・search・MC）を1つずつ入れた envelope を作る
DiagnosticEnvelope typed_examples_envelope() {
    DiagnosticEnvelope envelope;
    envelope.config_fingerprint = kValidFingerprint;
    SearchOutcome outcome;
    outcome.status = CompletionStatus::NodeLimit;
    outcome.completed_depth = 6;
    outcome.work.nodes = 1000;
    outcome.work.simulations = 0;
    envelope.sections.push_back(make_feature_diagnostic_section("pattern_v1", 12));
    envelope.sections.push_back(make_search_diagnostic_section(outcome));
    envelope.sections.push_back(make_mc_diagnostic_section(256, CompletionStatus::SimulationLimit));
    return envelope;
}

// 正常: 3つの型付きの例が検査を通り、search_budget.hpp と同じ key 名・値を持つ
void test_typed_example_sections_are_accepted() {
    const DiagnosticEnvelope envelope = typed_examples_envelope();
    KADOKA_REQUIRE(validate_diagnostic_envelope(envelope));

    const DiagnosticSection* search = find_diagnostic_section(envelope, "search");
    KADOKA_REQUIRE(search != nullptr);
    KADOKA_REQUIRE(search->entries.size() == 4);
    KADOKA_REQUIRE(search->entries[0].key == "status" && search->entries[0].value == "NodeLimit");
    KADOKA_REQUIRE(search->entries[1].key == "completed_depth" && search->entries[1].value == "6");
    KADOKA_REQUIRE(search->entries[2].key == "nodes" && search->entries[2].value == "1000");
    KADOKA_REQUIRE(search->entries[3].key == "simulations");

    const DiagnosticSection* mc = find_diagnostic_section(envelope, "mc");
    KADOKA_REQUIRE(mc != nullptr);
    KADOKA_REQUIRE(mc->entries[0].key == "simulations" && mc->entries[0].value == "256");
    KADOKA_REQUIRE(mc->entries[1].value == "SimulationLimit");

    const DiagnosticSection* feature = find_diagnostic_section(envelope, "feature");
    KADOKA_REQUIRE(feature != nullptr);
    KADOKA_REQUIRE(feature->entries[0].value == "pattern_v1");
    KADOKA_REQUIRE(feature->entries[1].value == "12");
}

// 拒否: builder の出力に不正な key・重複した section・改行を足すと拒否される
void test_typed_example_sections_reject_bad_names() {
    DiagnosticEnvelope bad_key = typed_examples_envelope();
    bad_key.sections[1].entries[0].key = "Status";
    KADOKA_REQUIRE(!validate_diagnostic_envelope(bad_key));

    DiagnosticEnvelope bad_component = typed_examples_envelope();
    bad_component.sections[2].component = "MC";
    KADOKA_REQUIRE(!validate_diagnostic_envelope(bad_component));

    DiagnosticEnvelope duplicate_section = typed_examples_envelope();
    duplicate_section.sections.push_back(make_mc_diagnostic_section(1, CompletionStatus::Complete));
    KADOKA_REQUIRE(!validate_diagnostic_envelope(duplicate_section));

    DiagnosticEnvelope duplicate_key = typed_examples_envelope();
    duplicate_key.sections[2].entries.push_back(AIDiagnostic{"simulations", "1"});
    KADOKA_REQUIRE(!validate_diagnostic_envelope(duplicate_key));

    DiagnosticEnvelope multiline = typed_examples_envelope();
    multiline.sections[0] = make_feature_diagnostic_section("a\nb", 1);
    KADOKA_REQUIRE(!validate_diagnostic_envelope(multiline));
}

// 境界: 作業量が 0 でも、全ての停止理由でも受理される
void test_typed_example_sections_accept_zero_counts() {
    DiagnosticEnvelope envelope;
    envelope.config_fingerprint = kValidFingerprint;
    envelope.sections.push_back(make_feature_diagnostic_section("", 0));
    envelope.sections.push_back(make_search_diagnostic_section(SearchOutcome{}));
    envelope.sections.push_back(make_mc_diagnostic_section(0, CompletionStatus::Cancelled));
    KADOKA_REQUIRE(validate_diagnostic_envelope(envelope));
    KADOKA_REQUIRE(find_diagnostic_section(envelope, "mc")->entries[0].value == "0");

    for (CompletionStatus status : {CompletionStatus::Complete, CompletionStatus::Deadline,
                                    CompletionStatus::NodeLimit, CompletionStatus::SimulationLimit,
                                    CompletionStatus::Cancelled, CompletionStatus::Error}) {
        DiagnosticEnvelope each;
        each.config_fingerprint = kValidFingerprint;
        each.sections.push_back(make_mc_diagnostic_section(0, status));
        KADOKA_REQUIRE(validate_diagnostic_envelope(each));
    }
}

int main() {
    try {
        test_normal_envelope_is_accepted();
        test_common_fields_are_kept_as_given();
        test_find_section_by_component();
        test_invalid_schema_version_is_rejected();
        test_invalid_fingerprint_is_rejected();
        test_invalid_position_is_rejected();
        test_selected_move_bounds_follow_the_position();
        test_component_names_follow_the_format();
        test_invalid_sections_are_rejected();
        test_invalid_entries_are_rejected();
        test_same_key_in_different_sections_is_allowed();
        test_unknown_component_is_kept_and_accepted();
        test_unknown_key_in_known_component_is_kept();
        test_attach_envelope_maps_diagnostics_without_loss();
        test_attach_envelope_boundaries();
        test_attach_envelope_rejects_lossy_mapping();
        test_typed_example_sections_are_accepted();
        test_typed_example_sections_reject_bad_names();
        test_typed_example_sections_accept_zero_counts();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "diagnostic envelope tests: OK\n";
    return 0;
}
