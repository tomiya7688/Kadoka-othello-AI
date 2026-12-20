#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/advanced_candidate.hpp"
#include "kadoka_othello/model_pack_catalog.hpp"
#include "kadoka_othello/sha256.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
namespace fs = std::filesystem;

namespace {

// 検査用の合成 fixture。実モデルではなく、登録の門を試すための固定のバイト列である
const std::string kFixtureBytes = "synthetic fixture: not a real model";

// 合成 fixture を置いた一時フォルダを作る
fs::path make_fixture_dir(const std::string& name, bool write_weight) {
    fs::path dir = kadoka::othello::test::temp_root() / "kadoka_advanced_candidate_tests" / name;
    fs::remove_all(dir);
    fs::create_directories(dir / "weights");
    if (write_weight) {
        std::ofstream out(dir / "weights" / "synthetic.bin", std::ios::binary);
        out << kFixtureBytes;
    }
    return dir;
}

// 合成 fixture の宣言。区分は Advanced、資源は全て宣言する
ModelPackManifest fixture_manifest(const std::string& sha_text, std::uint64_t size) {
    ModelPackManifest manifest;
    manifest.id = "fixture.synthetic";
    manifest.version = "0.0.1";
    manifest.model_class = ModelClass::Advanced;
    manifest.model_type = "synthetic_fixture";
    manifest.capability.supported_board_sizes = {8};
    manifest.capability.player_selectable_board_sizes = {8};
    manifest.capability.supported_variants = {GameVariant::Standard};
    manifest.capability.roles = {AIRole::Player};
    manifest.resources.ram_mb = 16;
    manifest.resources.vram_mb = 0;
    manifest.resources.gpu = GpuPolicy::CpuOnly;
    manifest.resources.threads = 1;
    manifest.resources.expected_move_ms = 1;
    manifest.artifacts = {ModelPackArtifact{"weights/synthetic.bin", size, sha_text}};
    manifest.license = "CC0-1.0";
    manifest.training_version = "fixture";
    return manifest;
}

std::string fixture_sha() {
    return "sha256:" + sha256_hex(kFixtureBytes);
}

// 5 件の定義が揃い、各資源が全て宣言され、完了条件が未完了のまま残っていることを確かめる
void test_definitions_cover_five_issues() {
    const auto& defs = advanced_candidate_definitions();
    KADOKA_REQUIRE(defs.size() == 5);
    std::uint32_t expected_issue = 343;
    for (const auto& def : defs) {
        KADOKA_REQUIRE(def.issue == expected_issue);
        ++expected_issue;
        KADOKA_REQUIRE(undeclared_resource_names(def.resources).empty());
        // 未完了の項目が無い候補は、完了条件を誤ってチェックしたことになる
        KADOKA_REQUIRE(!def.pending_checks.empty());
        KADOKA_REQUIRE(!def.standard_control.empty());
    }
    // id は重複しない
    for (std::size_t i = 0; i < defs.size(); ++i) {
        for (std::size_t j = i + 1; j < defs.size(); ++j) {
            KADOKA_REQUIRE(defs[i].id != defs[j].id);
        }
    }
    KADOKA_REQUIRE(find_advanced_candidate(AdvancedCandidateKind::HighBudgetMc).issue == 347);
}

// MC profile は標準 MC と識別名を分け、core の再利用を必須にする
void test_mc_profile_rules() {
    HighBudgetMcProfile profile{"advanced.mc-high-budget", "standard_mc_core", 3000, 200000, 8};
    validate_high_budget_mc_profile(profile, "standard.mc");

    bool threw = false;
    try {
        validate_high_budget_mc_profile(profile, "advanced.mc-high-budget");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    threw = false;
    HighBudgetMcProfile no_core = profile;
    no_core.standard_core_id.clear();
    try {
        validate_high_budget_mc_profile(no_core, "standard.mc");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 重みが無い時は登録しない（偽の重みを本物として登録させない）
void test_registration_refuses_missing_weight() {
    ModelPackCatalog catalog;
    const fs::path dir = make_fixture_dir("missing", false);
    const auto result = register_advanced_pack(catalog, fixture_manifest(fixture_sha(), kFixtureBytes.size()), dir.string());
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(result.verify_error == PackVerifyError::MissingArtifact);
    KADOKA_REQUIRE(catalog.size() == 0);
}

// ハッシュが違う重みは登録しない
void test_registration_refuses_checksum_mismatch() {
    ModelPackCatalog catalog;
    const fs::path dir = make_fixture_dir("checksum", true);
    const std::string wrong = "sha256:" + std::string(64, '0');
    const auto result = register_advanced_pack(catalog, fixture_manifest(wrong, kFixtureBytes.size()), dir.string());
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(result.verify_error == PackVerifyError::ChecksumMismatch);
    KADOKA_REQUIRE(catalog.size() == 0);
}

// 資源が未宣言の Advanced は登録しない（資源を 0 とみなさない）
void test_registration_refuses_undeclared_resource() {
    ModelPackCatalog catalog;
    const fs::path dir = make_fixture_dir("undeclared", true);
    ModelPackManifest manifest = fixture_manifest(fixture_sha(), kFixtureBytes.size());
    manifest.resources.vram_mb.reset();
    const auto result = register_advanced_pack(catalog, manifest, dir.string());
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(result.reason.find("vram_mb") != std::string::npos);
    KADOKA_REQUIRE(catalog.size() == 0);
}

// Standard は Advanced 登録の門の対象外として拒否する
void test_registration_refuses_standard_class() {
    ModelPackCatalog catalog;
    const fs::path dir = make_fixture_dir("standard", true);
    ModelPackManifest manifest = fixture_manifest(fixture_sha(), kFixtureBytes.size());
    manifest.model_class = ModelClass::Standard;
    manifest.artifacts.clear();
    const auto result = register_advanced_pack(catalog, manifest, dir.string());
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(catalog.size() == 0);
}

// 全ての検査を通った合成 fixture だけが導入済みとして登録される
void test_registration_accepts_valid_fixture() {
    ModelPackCatalog catalog;
    const fs::path dir = make_fixture_dir("valid", true);
    const auto result = register_advanced_pack(catalog, fixture_manifest(fixture_sha(), kFixtureBytes.size()), dir.string());
    KADOKA_REQUIRE(result.ok);
    KADOKA_REQUIRE(catalog.size() == 1);
    const ModelPackRecord* record = catalog.find("fixture.synthetic", "0.0.1");
    KADOKA_REQUIRE(record != nullptr);
    KADOKA_REQUIRE(record->installed);
}

}  // namespace

int main() {
    try {
        test_definitions_cover_five_issues();
        test_mc_profile_rules();
        test_registration_refuses_missing_weight();
        test_registration_refuses_checksum_mismatch();
        test_registration_refuses_undeclared_resource();
        test_registration_refuses_standard_class();
        test_registration_accepts_valid_fixture();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "advanced candidate tests passed\n";
    return 0;
}
