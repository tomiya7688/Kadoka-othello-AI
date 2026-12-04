#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/package.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// v1 の標準的な宣言（packages/random と同じ形）
const char* kV1Random = R"({
  "id": "kadoka.random",
  "name": "Kadoka Random AI",
  "version": "0.1.0",
  "protocol_version": 1,
  "board_sizes": [6, 8, 10],
  "interface": "native",
  "entry": "builtin:kadoka.random",
  "capabilities": ["move", "inspection"]
})";

// v2 の宣言。標準とミゼール、選択可能は 8 だけ
const char* kV2Sample = R"({
  "schema_version": 2,
  "id": "kadoka.sample",
  "name": "Sample",
  "version": "1.0.0",
  "protocol_version": 1,
  "interface": "external_process",
  "entry": "run.sh",
  "transport": "persistent",
  "timeout_ms": 2000,
  "capability": {
    "capability_version": 1,
    "supported_board_sizes": [8, 10],
    "player_selectable_board_sizes": [8],
    "supported_variants": ["standard", "misere"],
    "roles": ["player", "benchmark"]
  },
  "capabilities": ["move"],
  "extensions": {"anything": [1, 2, 3]}
})";

// 最初の一致を置き換える（置換する文字列の長さを使い、位置ずれを起こさない）
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const std::size_t pos = text.find(from);
    if (pos == std::string::npos) throw std::logic_error("test fixture text not found: " + from);
    return text.replace(pos, from.size(), to);
}

// 読み込みが拒否されることを確かめる
template <typename Callable>
void expect_rejected(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// v1 は board_sizes から移行され、標準規則・全役割になることを確認する
void test_v1_is_migrated_to_standard_all_roles() {
    const AIPackageManifest manifest = parse_ai_manifest(kV1Random, "dir");
    KADOKA_REQUIRE(manifest.schema_version == 1);
    KADOKA_REQUIRE(manifest.id == "kadoka.random");
    KADOKA_REQUIRE(manifest.source_directory == "dir");
    KADOKA_REQUIRE(manifest.board_sizes == (std::vector<std::size_t>{6, 8, 10}));
    KADOKA_REQUIRE(manifest.capability.supported_board_sizes == manifest.board_sizes);
    KADOKA_REQUIRE(manifest.capability.player_selectable_board_sizes == manifest.board_sizes);
    KADOKA_REQUIRE(manifest.capability.supported_variants == (std::vector<GameVariant>{GameVariant::Standard}));
    KADOKA_REQUIRE(manifest.capability.roles.size() == 5);
    KADOKA_REQUIRE(manifest.capability.capability_version == 1);
}

// v2 は構造化された capability を読み、未知の拡張は型だけ確かめて無視することを確認する
void test_v2_reads_structured_capability() {
    const AIPackageManifest manifest = parse_ai_manifest(kV2Sample, "");
    KADOKA_REQUIRE(manifest.schema_version == 2);
    KADOKA_REQUIRE(manifest.interface_type == AIPackageInterface::ExternalProcess);
    KADOKA_REQUIRE(manifest.timeout_ms == 2000);
    KADOKA_REQUIRE(manifest.board_sizes == (std::vector<std::size_t>{8, 10}));
    KADOKA_REQUIRE(manifest.capability.player_selectable_board_sizes == (std::vector<std::size_t>{8}));
    KADOKA_REQUIRE(manifest.capability.supported_variants.size() == 2);
    KADOKA_REQUIRE(manifest.capability.roles == (std::vector<AIRole>{AIRole::Player, AIRole::Benchmark}));
    KADOKA_REQUIRE(manifest.capabilities == (std::vector<std::string>{"move"}));
}

// v2 の未知のトップレベルキーは拒否する（fail closed）
void test_v2_rejects_unknown_top_level_key() {
    std::string json = kV2Sample;
    json.insert(json.find("\"capabilities\""), "\"surprise\": true,\n  ");
    expect_rejected([&] { (void)parse_ai_manifest(json, ""); });
}

// 同じキーが二度あれば拒否する（厳密な JSON）
void test_duplicate_key_is_rejected() {
    expect_rejected([] {
        (void)parse_ai_manifest(R"({"id":"a","id":"b","name":"n","version":"1"})", "");
    });
}

// 末尾に余分な文字があれば拒否する
void test_trailing_characters_are_rejected() {
    expect_rejected([] { (void)parse_ai_manifest(std::string(kV1Random) + " x", ""); });
}

// 選択可能な盤面が対応盤面に無ければ拒否する
void test_selectable_must_be_supported() {
    std::string json = kV2Sample;
    const std::string from = "\"player_selectable_board_sizes\": [8]";
    json = replace_once(json, from, "\"player_selectable_board_sizes\": [6]");
    expect_rejected([&] { (void)parse_ai_manifest(json, ""); });
}

// 未知の役割・規則・版は拒否する
void test_unknown_role_variant_and_version_are_rejected() {
    std::string role = kV2Sample;
    role = replace_once(role, "\"benchmark\"", "\"gambler\"");
    expect_rejected([&] { (void)parse_ai_manifest(role, ""); });

    std::string variant = kV2Sample;
    variant = replace_once(variant, "\"misere\"", "\"chess\"");
    expect_rejected([&] { (void)parse_ai_manifest(variant, ""); });

    std::string version = kV2Sample;
    version = replace_once(version, "\"capability_version\": 1", "\"capability_version\": 2");
    expect_rejected([&] { (void)parse_ai_manifest(version, ""); });
}

// 盤面の一辺が奇数・4未満・重複の時は拒否する
void test_invalid_board_sizes_are_rejected() {
    std::string odd = kV1Random;
    odd = replace_once(odd, "[6, 8, 10]", "[6, 7, 10]");
    expect_rejected([&] { (void)parse_ai_manifest(odd, ""); });

    std::string small = kV1Random;
    small = replace_once(small, "[6, 8, 10]", "[2, 8]");
    expect_rejected([&] { (void)parse_ai_manifest(small, ""); });

    std::string dup = kV1Random;
    dup = replace_once(dup, "[6, 8, 10]", "[8, 8]");
    expect_rejected([&] { (void)parse_ai_manifest(dup, ""); });
}

// 未対応の schema_version・不正な transport・timeout 0 は拒否する
void test_unsupported_schema_transport_and_timeout_are_rejected() {
    std::string schema = kV2Sample;
    schema = replace_once(schema, "\"schema_version\": 2", "\"schema_version\": 3");
    expect_rejected([&] { (void)parse_ai_manifest(schema, ""); });

    std::string transport = kV1Random;
    transport.insert(transport.rfind('}'), ", \"transport\": \"carrier_pigeon\"");
    expect_rejected([&] { (void)parse_ai_manifest(transport, ""); });

    std::string timeout = kV1Random;
    timeout.insert(timeout.rfind('}'), ", \"timeout_ms\": 0");
    expect_rejected([&] { (void)parse_ai_manifest(timeout, ""); });
}

// v1 を v2 へ移行した JSON は、読み直すと同じ宣言になることを確認する
void test_migration_round_trips_to_equal_declaration() {
    const std::string v2_text = migrate_ai_manifest_v1_to_v2(kV1Random);
    const AIPackageManifest from_v1 = parse_ai_manifest(kV1Random, "");
    const AIPackageManifest from_v2 = parse_ai_manifest(v2_text, "");
    KADOKA_REQUIRE(from_v2.schema_version == 2);
    KADOKA_REQUIRE(from_v2.id == from_v1.id);
    KADOKA_REQUIRE(from_v2.name == from_v1.name);
    KADOKA_REQUIRE(from_v2.version == from_v1.version);
    KADOKA_REQUIRE(from_v2.entry == from_v1.entry);
    KADOKA_REQUIRE(from_v2.board_sizes == from_v1.board_sizes);
    KADOKA_REQUIRE(from_v2.capability.supported_board_sizes == from_v1.capability.supported_board_sizes);
    KADOKA_REQUIRE(from_v2.capability.player_selectable_board_sizes == from_v1.capability.player_selectable_board_sizes);
    KADOKA_REQUIRE(from_v2.capability.supported_variants == from_v1.capability.supported_variants);
    KADOKA_REQUIRE(from_v2.capability.roles == from_v1.capability.roles);
    KADOKA_REQUIRE(from_v2.capabilities == from_v1.capabilities);
}

// v2 の入力は移行の対象にしない
void test_migration_rejects_v2_input() {
    expect_rejected([] { (void)migrate_ai_manifest_v1_to_v2(kV2Sample); });
}

// ファイルから読んでも、同じ宣言と置かれたフォルダが得られることを確認する
void test_load_from_file_sets_source_directory() {
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / "kadoka_manifest_test";
    std::filesystem::create_directories(directory);
    const std::filesystem::path file = directory / "manifest.json";
    {
        std::ofstream output(file);
        output << kV2Sample;
    }
    const AIPackageManifest manifest = load_ai_manifest(file.string());
    KADOKA_REQUIRE(manifest.id == "kadoka.sample");
    KADOKA_REQUIRE(manifest.source_directory == directory.string());
    std::filesystem::remove_all(directory);
}

}  // namespace

int main() {
    try {
        test_v1_is_migrated_to_standard_all_roles();
        test_v2_reads_structured_capability();
        test_v2_rejects_unknown_top_level_key();
        test_duplicate_key_is_rejected();
        test_trailing_characters_are_rejected();
        test_selectable_must_be_supported();
        test_unknown_role_variant_and_version_are_rejected();
        test_invalid_board_sizes_are_rejected();
        test_unsupported_schema_transport_and_timeout_are_rejected();
        test_migration_round_trips_to_equal_declaration();
        test_migration_rejects_v2_input();
        test_load_from_file_sets_source_directory();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "package manifest tests: OK\n";
    return 0;
}
