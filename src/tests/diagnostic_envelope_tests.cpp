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

}  // namespace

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
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "diagnostic envelope tests: OK\n";
    return 0;
}
