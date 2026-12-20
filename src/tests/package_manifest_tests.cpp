#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/artifact_fingerprint.hpp"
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
    // kadoka.random は 10x10 の許可一覧に無いので、プレイヤーには 10x10 を選ばせない（#153）
    KADOKA_REQUIRE(manifest.capability.player_selectable_board_sizes == (std::vector<std::size_t>{6, 8}));
    KADOKA_REQUIRE(manifest.capability.supported_variants == (std::vector<GameVariant>{GameVariant::Standard}));
    KADOKA_REQUIRE(manifest.capability.roles.size() == 5);
    KADOKA_REQUIRE(manifest.capability.capability_version == 1);
}

// 許可一覧の AI（Obake Kadoka）は v1 でも 10x10 をプレイヤーに選べる。内部用途の 10x10 対応は残る
void test_v1_allowlisted_ai_keeps_ten_by_ten_player() {
    const std::string json = replace_once(kV1Random, "\"kadoka.random\"", "\"kadoka.obake_kadoka\"");
    const AIPackageManifest manifest = parse_ai_manifest(json, "");
    KADOKA_REQUIRE(manifest.capability.player_selectable_board_sizes == (std::vector<std::size_t>{6, 8, 10}));
    KADOKA_REQUIRE(manifest.capability.supported_board_sizes == (std::vector<std::size_t>{6, 8, 10}));
}

// v2 で許可一覧に無い AI が 10x10 を選択可能にすると、読み込みで拒否する（fail closed）
void test_v2_ten_by_ten_player_requires_allowlist() {
    const std::string json = replace_once(
        kV2Sample, "\"player_selectable_board_sizes\": [8]", "\"player_selectable_board_sizes\": [8, 10]");
    expect_rejected([&] { (void)parse_ai_manifest(json, ""); });

    const std::string listed = replace_once(json, "\"kadoka.sample\"", "\"kadoka.obake_maru\"");
    const AIPackageManifest manifest = parse_ai_manifest(listed, "");
    KADOKA_REQUIRE(manifest.capability.player_selectable_board_sizes == (std::vector<std::size_t>{8, 10}));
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

// マニフェストの任意項目 time_control を、v2 の宣言へ差し込んで読む補助
AIPackageManifest parse_with_time_control(const std::string& body) {
    std::string text = kV2Sample;
    text.insert(text.rfind('}'), ", \"time_control\": " + body);
    return parse_ai_manifest(text, "");
}

// time_control の正常系: 項目なしは無制限、move_ms・bank_ms・on_timeout の既定と指定を読む
void test_time_control_is_read() {
    KADOKA_REQUIRE(!parse_ai_manifest(kV2Sample, "").time_control.has_value());
    KADOKA_REQUIRE(!parse_ai_manifest(kV1Random, "").time_control.has_value());

    const auto move = parse_with_time_control("{\"move_ms\": 500}").time_control;
    KADOKA_REQUIRE(move && move->mode == TimeControlMode::PerMove && move->move_limit_ms == 500);
    KADOKA_REQUIRE(move->on_timeout == TimeoutPolicy::Loss);

    const auto bank = parse_with_time_control("{\"bank_ms\": 60000, \"on_timeout\": \"auto_move\"}").time_control;
    KADOKA_REQUIRE(bank && bank->mode == TimeControlMode::Bank && bank->bank_ms == 60000);
    KADOKA_REQUIRE(bank->on_timeout == TimeoutPolicy::AutoMove);

    // 0 は指定なし（無制限）。v1 でも読める
    const auto zero = parse_with_time_control("{\"move_ms\": 0}").time_control;
    KADOKA_REQUIRE(zero && zero->mode == TimeControlMode::Unlimited);
    std::string v1 = kV1Random;
    v1.insert(v1.rfind('}'), ", \"time_control\": {\"move_ms\": 10}");
    KADOKA_REQUIRE(parse_ai_manifest(v1, "").time_control->move_limit_ms == 10);
}

// time_control の拒否系: 同時指定・負・小数・未知のキー・不明な on_timeout・型の違い
void test_time_control_is_validated() {
    for (const char* body : {
             "{\"move_ms\": 1, \"bank_ms\": 1}", "{\"move_ms\": 0, \"bank_ms\": 0}",
             "{\"move_ms\": -1}", "{\"bank_ms\": -5}", "{\"move_ms\": 1.5}", "{\"move_ms\": \"5\"}",
             "{\"speed\": 1}", "{\"move_ms\": 5, \"on_timeout\": \"win\"}",
             "{\"move_ms\": 5, \"on_timeout\": 1}", "5", "[]"}) {
        expect_rejected([&] { (void)parse_with_time_control(body); });
    }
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
    const std::filesystem::path directory = kadoka::othello::test::temp_root() / "kadoka_manifest_test";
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

// 通常の対局の開始前に、10x10 のプレイヤーを許可一覧で判定する。拒否は読み込みの前に理由付きで起こる（#311）
void test_admission_gates_ten_by_ten_player_before_play() {
    const AIPackageManifest random = parse_ai_manifest(kV1Random, ".");
    const char* kV1Maru = R"({
  "id": "kadoka.obake_maru",
  "name": "Obake Maru",
  "version": "1.0.0",
  "protocol_version": 1,
  "board_sizes": [6, 8, 10],
  "interface": "native",
  "entry": "builtin:kadoka.obake_maru",
  "capabilities": ["move"]
})";
    const AIPackageManifest maru = parse_ai_manifest(kV1Maru, ".");

    // 許可一覧に無い random は、10x10 のプレイヤーで拒否される。理由は固定の文字列になる
    bool threw = false;
    try {
        require_ai_admission(random, MatchRequest{10, GameVariant::Standard, AIRole::Player});
    } catch (const std::invalid_argument& error) {
        threw = true;
        KADOKA_REQUIRE(std::string(error.what()) ==
                       "reject=not_player_selectable ai=kadoka.random board_size=10 role=player");
    }
    KADOKA_REQUIRE(threw);

    // 同じ random でも、内部用途の役割と 6・8 のプレイヤーは通る
    require_ai_admission(random, MatchRequest{10, GameVariant::Standard, AIRole::Benchmark});
    require_ai_admission(random, MatchRequest{8, GameVariant::Standard, AIRole::Player});
    require_ai_admission(random, MatchRequest{6, GameVariant::Standard, AIRole::Player});
    // 許可一覧の AI は 10x10 のプレイヤーになれる
    require_ai_admission(maru, MatchRequest{10, GameVariant::Standard, AIRole::Player});
    // v1 の宣言は標準規則だけなので、ミゼールは規則の段階で拒否する
    KADOKA_REQUIRE(check_ai_admission(maru, MatchRequest{10, GameVariant::Misere, AIRole::Player}).error ==
                   CapabilityError::UnsupportedVariant);
}

// 成果物参照を持つ v2 の宣言を作る。artifacts の中身は呼び出し側が与える
std::string v2_with_artifacts(const std::string& artifacts_json) {
    return std::string(R"({
  "schema_version": 2,
  "id": "kadoka.artifact",
  "name": "Artifact",
  "version": "1.0.0",
  "protocol_version": 1,
  "interface": "native",
  "entry": "builtin:artifact",
  "transport": "persistent",
  "timeout_ms": 2000,
  "capability": {
    "capability_version": 1,
    "supported_board_sizes": [8],
    "player_selectable_board_sizes": [8],
    "supported_variants": ["standard"],
    "roles": ["player"]
  },
  "artifacts": )") + artifacts_json + "\n}";
}

// 成果物を一時フォルダに書き、その場所を返す
std::filesystem::path write_artifact_fixture(const std::string& name, const std::string& content) {
    const std::filesystem::path directory =
        kadoka::othello::test::temp_root() / "kadoka_artifact_fingerprint_test";
    std::filesystem::create_directories(directory);
    std::ofstream output(directory / name, std::ios::binary);
    output << content;
    return directory;
}

// 内容の fingerprint が一致する成果物は読め、一致しなければ拒否される（#445）
void test_artifact_fingerprint_is_verified_at_load() {
    const std::string content(10000, 'k');
    const std::filesystem::path directory = write_artifact_fixture("model.bin", content);
    const std::string good = fingerprint_bytes(content);

    const std::string accepted = v2_with_artifacts(
        "[{\"type\": \"model\", \"path\": \"model.bin\", \"fingerprint\": \"" + good + "\"}]");
    const AIPackageManifest manifest = parse_ai_manifest(accepted, directory.string());
    KADOKA_REQUIRE(manifest.artifacts.size() == 1);
    KADOKA_REQUIRE(manifest.artifacts[0].type == ArtifactType::Model);
    KADOKA_REQUIRE(manifest.artifacts[0].locator == std::optional<std::string>("model.bin"));
    KADOKA_REQUIRE(manifest.artifacts[0].fingerprint == good);

    const std::string wrong = fingerprint_bytes("other content");
    expect_rejected([&] {
        (void)parse_ai_manifest(
            v2_with_artifacts("[{\"type\": \"model\", \"path\": \"model.bin\", \"fingerprint\": \"" + wrong + "\"}]"),
            directory.string());
    });
    expect_rejected([&] {
        (void)parse_ai_manifest(
            v2_with_artifacts("[{\"type\": \"model\", \"path\": \"missing.bin\", \"fingerprint\": \"" + good + "\"}]"),
            directory.string());
    });
    std::filesystem::remove_all(directory);
}

// 成果物の参照は、相対パス・既知の型・形式の正しい fingerprint・未知の項目なしを求める
void test_artifact_refs_are_validated() {
    const std::string fp = fingerprint_bytes("x");
    const std::string dir = ".";
    auto ref = [&](const std::string& type, const std::string& path, const std::string& fingerprint,
                   const std::string& extra = {}) {
        return "[{\"type\": \"" + type + "\", \"path\": \"" + path + "\", \"fingerprint\": \"" + fingerprint +
               "\"" + extra + "}]";
    };
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("model", "../escape.bin", fp)), dir); });
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("model", "/abs/model.bin", fp)), dir); });
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("model", "", fp)), dir); });
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("weights", "a.bin", fp)), dir); });
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("model", "a.bin", "fnv1a64:XYZ")), dir); });
    expect_rejected([&] { (void)parse_ai_manifest(v2_with_artifacts(ref("model", "a.bin", "sha256:0000000000000000")), dir); });
    expect_rejected([&] {
        (void)parse_ai_manifest(v2_with_artifacts(ref("model", "a.bin", fp, ", \"size\": 1")), dir);
    });
    expect_rejected([&] {
        (void)parse_ai_manifest(
            v2_with_artifacts("[{\"type\": \"model\", \"path\": \"a.bin\", \"fingerprint\": \"" + fp +
                              "\"}, {\"type\": \"book\", \"path\": \"a.bin\", \"fingerprint\": \"" + fp + "\"}]"),
            dir);
    });
    KADOKA_REQUIRE(is_valid_fingerprint(fp));
    KADOKA_REQUIRE(!is_valid_fingerprint("fnv1a64:ABCDEF0123456789"));
    KADOKA_REQUIRE(!is_valid_fingerprint("fnv1a64:0123"));
}

// 同じ宣言は同じ設定の同一性になり、動作を変える項目を変えると別の同一性になる（#445）
void test_effective_identity_follows_declared_behavior() {
    const AIPackageManifest base = parse_ai_manifest(kV2Sample, ".");
    const std::string identity = effective_manifest_identity(base);
    KADOKA_REQUIRE(identity.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(identity == effective_manifest_identity(parse_ai_manifest(kV2Sample, "/elsewhere")));

    // 表示名と自由形式の項目は同一性に含まれない
    AIPackageManifest renamed = base;
    renamed.name = "Renamed";
    renamed.capabilities = {"other"};
    renamed.metadata = "changed";
    KADOKA_REQUIRE(identity == effective_manifest_identity(renamed));

    // 並べ替えだけなら同じ、値が変われば別の同一性になる
    AIPackageManifest reordered = base;
    std::reverse(reordered.capability.roles.begin(), reordered.capability.roles.end());
    KADOKA_REQUIRE(identity == effective_manifest_identity(reordered));

    AIPackageManifest slower = base;
    slower.timeout_ms = base.timeout_ms + 1;
    KADOKA_REQUIRE(identity != effective_manifest_identity(slower));

    AIPackageManifest other_variant = base;
    other_variant.capability.supported_variants = {GameVariant::Standard};
    KADOKA_REQUIRE(identity != effective_manifest_identity(other_variant));
}

}  // namespace

// 子プロセスの寿命は既定が process_per_match、再利用は protocol v2 だけに許す（#452）
void test_session_mode_is_declared_and_checked() {
    const AIPackageManifest plain = parse_ai_manifest(kV2Sample, "");
    KADOKA_REQUIRE(plain.session_mode == "process_per_match");

    std::string reusable = kV2Sample;
    const std::string transport_literal = "\"transport\": \"persistent\",";
    reusable.replace(reusable.find(transport_literal), transport_literal.size(), transport_literal + " \"session_mode\": \"reusable_with_reset\",");
    // protocol_version が 1 のままでは拒否する
    expect_rejected([&] { (void)parse_ai_manifest(reusable, ""); });
    std::string v2 = reusable;
    const std::string version_literal = "\"protocol_version\": 1";
    v2.replace(v2.find(version_literal), version_literal.size(), "\"protocol_version\": 2");
    KADOKA_REQUIRE(parse_ai_manifest(v2, "").session_mode == "reusable_with_reset");
    // 宣言が違う（未知の値・文字列でない）は拒否する
    std::string unknown = kV2Sample;
    unknown.replace(unknown.find(transport_literal), transport_literal.size(), transport_literal + " \"session_mode\": \"forever\",");
    expect_rejected([&] { (void)parse_ai_manifest(unknown, ""); });
    // 寿命が違えば、同一性（identity）も変わる
    KADOKA_REQUIRE(effective_manifest_identity(parse_ai_manifest(v2, "")) != effective_manifest_identity(plain));
}

/*
{
  "責務": { "test_required_fields_are_enforced": "必須項目（protocol_version・interface・entry・v1 の board_sizes）の欠落を拒否することを確かめる" },
  "処理": ["各必須項目を1つずつ取り除いた宣言を読み、拒否されることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "KADOKA_REQUIRE": "拒否されなかった時" }
}
*/
void test_required_fields_are_enforced() {
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"protocol_version\": 1,", ""), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"interface\": \"native\",", ""), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"entry\": \"builtin:kadoka.random\",", ""), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"board_sizes\": [6, 8, 10],", ""), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV2Sample, "\"protocol_version\": 1,", ""), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV2Sample, "\"entry\": \"run.sh\",", ""), ""); });
}

/*
{
  "責務": { "test_protocol_version_and_board_sizes_are_validated": "protocol_version の未知の版と型不正、board_sizes の空と型不正、interface・entry の不正を拒否し、版 2 は受け入れることを確かめる" },
  "処理": ["不正な値を1つずつ入れた宣言が拒否されること、版 2 の宣言が読めることを確かめる"],
  "引数": {},
  "戻り値": [],
  "エラー": { "KADOKA_REQUIRE": "期待どおりに拒否・受理されなかった時" }
}
*/
void test_protocol_version_and_board_sizes_are_validated() {
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"protocol_version\": 1,", "\"protocol_version\": 0,"), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"protocol_version\": 1,", "\"protocol_version\": 3,"), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"protocol_version\": 1,", "\"protocol_version\": \"1\","), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"protocol_version\": 1,", "\"protocol_version\": 1.5,"), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"board_sizes\": [6, 8, 10],", "\"board_sizes\": [],"), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"board_sizes\": [6, 8, 10],", "\"board_sizes\": [6, \"8\", 10],"), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"interface\": \"native\",", "\"interface\": \"carrier_pigeon\","), ""); });
    expect_rejected([] { (void)parse_ai_manifest(replace_once(kV1Random, "\"entry\": \"builtin:kadoka.random\",", "\"entry\": \"\","), ""); });

    // 対応する版 2 は受け入れ、宣言どおりに読む
    const AIPackageManifest v2_protocol = parse_ai_manifest(
        replace_once(kV1Random, "\"protocol_version\": 1,", "\"protocol_version\": 2,"), "");
    KADOKA_REQUIRE(v2_protocol.protocol_version == 2);
    KADOKA_REQUIRE(v2_protocol.board_sizes == (std::vector<std::size_t>{6, 8, 10}));
}

int main() {
    try {
        test_v1_is_migrated_to_standard_all_roles();
        test_v1_allowlisted_ai_keeps_ten_by_ten_player();
        test_admission_gates_ten_by_ten_player_before_play();
        test_v2_ten_by_ten_player_requires_allowlist();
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
        test_artifact_fingerprint_is_verified_at_load();
        test_artifact_refs_are_validated();
        test_effective_identity_follows_declared_behavior();
        test_session_mode_is_declared_and_checked();
        test_required_fields_are_enforced();
        test_protocol_version_and_board_sizes_are_validated();
        test_time_control_is_read();
        test_time_control_is_validated();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "package manifest tests: OK\n";
    return 0;
}
