#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/model_pack_catalog.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

const std::string kSha = "sha256:" + std::string(64, 'a');

// 検証の通る Advanced の宣言（JSON）。差し替えたい項目は呼び出し側で置き換える
std::string advanced_json(const std::string& id = "adv.alpha", const std::string& version = "1.0.0") {
    return R"({
  "schema_id": "kadoka.model_pack",
  "schema_version": 1,
  "id": ")" + id + R"(",
  "version": ")" + version + R"(",
  "model_class": "advanced",
  "model_type": "policy_value",
  "capability": {
    "supported_board_sizes": [8, 10],
    "player_selectable_board_sizes": [8],
    "supported_variants": ["standard"],
    "roles": ["player", "benchmark"],
    "capability_version": 1
  },
  "resources": {"ram_mb": 2048, "gpu": "gpu_optional", "threads": 4, "expected_move_ms": 300},
  "artifacts": [{"path": "weights/model.bin", "size_bytes": 1024, "sha256": ")" + kSha + R"("}],
  "license": "CC0-1.0",
  "training_version": "t-2026-01",
  "strength_estimate": "dan band 3"
})";
}

// 検証の通る Standard の宣言（成果物なし）
std::string standard_json() {
    return R"({
  "schema_id": "kadoka.model_pack",
  "schema_version": 1,
  "id": "std.beta",
  "version": "2.0.0",
  "model_class": "standard",
  "model_type": "rule_table",
  "capability": {
    "supported_board_sizes": [8],
    "player_selectable_board_sizes": [8],
    "supported_variants": ["standard", "misere"],
    "roles": ["player"],
    "capability_version": 1
  },
  "artifacts": [],
  "license": "MIT",
  "training_version": "none"
})";
}

// 不正な宣言が拒否されることを確かめる。拒否の理由の文字列も返す
std::string rejection_of(const std::string& json) {
    try {
        (void)parse_model_pack_manifest(json);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return "";
}

// 文字列の置換で、既定の宣言の一部を書き換えた JSON を作る
std::string replace_once(std::string text, const std::string& from, const std::string& to) {
    const auto pos = text.find(from);
    KADOKA_REQUIRE(pos != std::string::npos);
    text.replace(pos, from.size(), to);
    return text;
}

// 区分と対応が読み込みで分かれ、round-trip で同じ宣言になることを確かめる（#334）
void test_round_trip_and_class_distinction() {
    const auto advanced = parse_model_pack_manifest(advanced_json());
    KADOKA_REQUIRE(advanced.model_class == ModelClass::Advanced);
    KADOKA_REQUIRE(advanced.artifacts.size() == 1);
    KADOKA_REQUIRE(advanced.resources.ram_mb.has_value() && *advanced.resources.ram_mb == 2048);
    KADOKA_REQUIRE(advanced.resources.gpu == GpuPolicy::GpuOptional);

    const auto text = serialize_model_pack_manifest(advanced);
    const auto again = parse_model_pack_manifest(text);
    KADOKA_REQUIRE(serialize_model_pack_manifest(again) == text);
    KADOKA_REQUIRE(again.strength_estimate.has_value() && *again.strength_estimate == "dan band 3");

    const auto standard = parse_model_pack_manifest(standard_json());
    KADOKA_REQUIRE(standard.model_class == ModelClass::Standard);
    KADOKA_REQUIRE(standard.artifacts.empty());
    KADOKA_REQUIRE(!standard.resources.ram_mb.has_value());
    KADOKA_REQUIRE(!standard.strength_estimate.has_value());
    // 未宣言の資源は書き出しにも出ない（省略は未宣言を表す）
    KADOKA_REQUIRE(serialize_model_pack_manifest(standard).find("\"ram_mb\"") == std::string::npos);
}

// 未知の版・未知のキー・区分の取り違えは読み込みで拒否する（#334）
void test_unknown_version_and_keys_are_rejected() {
    KADOKA_REQUIRE(rejection_of(replace_once(advanced_json(), "\"schema_version\": 1", "\"schema_version\": 2")).find("schema_version") != std::string::npos);
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"license\"", "\"surprise\": 1, \"license\"")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"ram_mb\": 2048", "\"ram_mb\": 2048, \"cuda\": 1")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"advanced\"", "\"expert\"")).empty());
    KADOKA_REQUIRE(!rejection_of("{\"schema_id\": \"other\"}").empty());
}

// Standard は成果物を持てず、Advanced は成果物が必要（区分の規則）（#334）
void test_class_artifact_rules() {
    KADOKA_REQUIRE(!rejection_of(replace_once(standard_json(), "\"artifacts\": []",
        "\"artifacts\": [{\"path\": \"w.bin\", \"size_bytes\": 1, \"sha256\": \"" + kSha + "\"}]")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(),
        "\"artifacts\": [{\"path\": \"weights/model.bin\", \"size_bytes\": 1024, \"sha256\": \"" + kSha + "\"}]",
        "\"artifacts\": []")).empty());
}

// 盤面・選択可能・資源の値の制約（#334）
void test_value_constraints() {
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "[8, 10]", "[7]")).empty());
    // 選択可能な盤面は対応の部分集合でなければならない（6 は対応していない）
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"player_selectable_board_sizes\": [8]", "\"player_selectable_board_sizes\": [6]")).empty());
    // 対応の部分集合であれば、10 だけを選択可能にする宣言も通る
    KADOKA_REQUIRE(rejection_of(replace_once(advanced_json(), "\"player_selectable_board_sizes\": [8]", "\"player_selectable_board_sizes\": [10]")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"threads\": 4", "\"threads\": 0")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"ram_mb\": 2048", "\"ram_mb\": 1.5")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"gpu\": \"gpu_optional\"", "\"gpu\": \"maybe\"")).empty());
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "\"capability_version\": 1", "\"capability_version\": 2")).empty());
}

// 成果物のパスと sha256 の形式（#336・#337）
void test_artifact_path_and_checksum_format() {
    KADOKA_REQUIRE(is_valid_model_pack_path("weights/model.bin"));
    KADOKA_REQUIRE(!is_valid_model_pack_path("/etc/passwd"));
    KADOKA_REQUIRE(!is_valid_model_pack_path("../x.bin"));
    KADOKA_REQUIRE(!is_valid_model_pack_path("a/./b"));
    KADOKA_REQUIRE(!is_valid_model_pack_path("a\\b"));
    KADOKA_REQUIRE(!is_valid_model_pack_path("C:x"));
    KADOKA_REQUIRE(!is_valid_model_pack_path(""));
    KADOKA_REQUIRE(is_valid_sha256_text(kSha));
    KADOKA_REQUIRE(!is_valid_sha256_text("sha256:ABC"));
    KADOKA_REQUIRE(!is_valid_sha256_text(std::string("sha256:") + std::string(64, 'A')));
    KADOKA_REQUIRE(!rejection_of(replace_once(advanced_json(), "weights/model.bin", "../model.bin")).empty());
}

// 導入済み・未導入・区分・互換性で絞り込み、理由を構造化して返す（#335）
void test_catalog_list_filter_and_reasons() {
    ModelPackCatalog catalog;
    ModelPackRecord adv;
    adv.manifest = parse_model_pack_manifest(advanced_json());
    adv.installed = true;
    KADOKA_REQUIRE(catalog.add(adv) == CatalogAddResult::Added);

    ModelPackRecord std_pack;
    std_pack.manifest = parse_model_pack_manifest(standard_json());
    std_pack.installed = true;
    KADOKA_REQUIRE(catalog.add(std_pack) == CatalogAddResult::Added);

    ModelPackRecord available;
    available.manifest = parse_model_pack_manifest(advanced_json("adv.gamma", "1.0.0"));
    KADOKA_REQUIRE(catalog.add(available) == CatalogAddResult::Added);

    KADOKA_REQUIRE(catalog.size() == 3);
    KADOKA_REQUIRE(catalog.list().size() == 3);

    CatalogFilter advanced_only;
    advanced_only.model_class = ModelClass::Advanced;
    KADOKA_REQUIRE(catalog.list(advanced_only).size() == 2);

    CatalogFilter installed_only;
    installed_only.installed = true;
    const auto installed = catalog.list(installed_only);
    KADOKA_REQUIRE(installed.size() == 2);
    KADOKA_REQUIRE(installed[0].id == "adv.alpha");
    KADOKA_REQUIRE(installed[1].id == "std.beta");

    // 未導入の理由は not_installed として一覧に出る
    const auto all = catalog.list();
    bool found_unavailable = false;
    for (const auto& entry : all) {
        if (entry.id == "adv.gamma") {
            KADOKA_REQUIRE(entry.unavailable_reason == "not_installed");
            KADOKA_REQUIRE(!entry.installed);
            found_unavailable = true;
        }
    }
    KADOKA_REQUIRE(found_unavailable);

    // 互換性: 10x10 の Player 要求は、adv は選択可能でなく、std は対応盤面でないため理由付きで外れる
    CatalogFilter request_filter;
    request_filter.request = MatchRequest{10, GameVariant::Standard, AIRole::Player};
    const auto checked = catalog.list(request_filter);
    for (const auto& entry : checked) {
        KADOKA_REQUIRE(!entry.compatible);
        if (entry.id == "std.beta") {
            KADOKA_REQUIRE(entry.capability_error == CapabilityError::UnsupportedBoardSize);
            KADOKA_REQUIRE(entry.unavailable_reason == "unsupported_board_size");
        } else {
            KADOKA_REQUIRE(entry.capability_error == CapabilityError::NotPlayerSelectable);
            // 未導入の pack は導入の理由を優先して示す
            const std::string expected = entry.installed ? "not_player_selectable" : "not_installed";
            KADOKA_REQUIRE(entry.unavailable_reason == expected);
        }
    }

    CatalogFilter only_compatible;
    only_compatible.request = MatchRequest{8, GameVariant::Misere, AIRole::Player};
    only_compatible.only_compatible = true;
    const auto compatible = catalog.list(only_compatible);
    // adv は misere 非対応で外れ、std は misere 対応で残る
    KADOKA_REQUIRE(compatible.size() == 1);
    KADOKA_REQUIRE(compatible[0].id == "std.beta");
}

// 同じ id と版の重複は、同じ宣言なら無視し、中身が違えば衝突として拒否する（#335）
void test_duplicate_version_handling() {
    ModelPackCatalog catalog;
    ModelPackRecord first;
    first.manifest = parse_model_pack_manifest(advanced_json());
    KADOKA_REQUIRE(catalog.add(first) == CatalogAddResult::Added);

    // 同じ宣言は重複として無視し、導入済みの印は合わさる
    ModelPackRecord same;
    same.manifest = parse_model_pack_manifest(advanced_json());
    same.installed = true;
    KADOKA_REQUIRE(catalog.add(same) == CatalogAddResult::DuplicateIgnored);
    KADOKA_REQUIRE(catalog.size() == 1);
    KADOKA_REQUIRE(catalog.find("adv.alpha", "1.0.0")->installed);

    // 同じ id と版で中身（重みの sha256）が違えば衝突。先の宣言を残す
    ModelPackRecord changed;
    changed.manifest = parse_model_pack_manifest(replace_once(advanced_json(), std::string(64, 'a'), std::string(64, 'b')));
    KADOKA_REQUIRE(catalog.add(changed) == CatalogAddResult::VersionConflict);
    KADOKA_REQUIRE(catalog.size() == 1);
    KADOKA_REQUIRE(catalog.find("adv.alpha", "1.0.0")->manifest.artifacts[0].sha256 == kSha);

    // 版が違えば別の登録
    ModelPackRecord other_version;
    other_version.manifest = parse_model_pack_manifest(advanced_json("adv.alpha", "1.1.0"));
    KADOKA_REQUIRE(catalog.add(other_version) == CatalogAddResult::Added);
    KADOKA_REQUIRE(catalog.size() == 2);
}

// fingerprint は宣言の内容から決まり、同じ内容なら同じ値になる（#335）
void test_fingerprint_is_content_based() {
    const auto a = parse_model_pack_manifest(advanced_json());
    const auto b = parse_model_pack_manifest(advanced_json());
    KADOKA_REQUIRE(compute_pack_fingerprint(a) == compute_pack_fingerprint(b));
    KADOKA_REQUIRE(compute_pack_fingerprint(a).rfind("fnv1a64:", 0) == 0);

    auto c = a;
    c.license = "MIT";
    KADOKA_REQUIRE(compute_pack_fingerprint(a) != compute_pack_fingerprint(c));
}

}  // namespace

/*
{
  "責務": {"test_large_advanced_artifact_size_is_preserved": "2 GiB を超える成果物サイズ（重量級 Advanced）が宣言として欠けず読み書きできることを確かめる"},
  "処理": [
    "成果物サイズを 3 GiB とした Advanced の宣言を読む",
    "読んだ宣言の成果物サイズを確かめる",
    "書き出した宣言を読み直し、サイズが保たれることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "補足": ["配布方式（doc/advanced-model-distribution.md）の前提: 大きいサイズを 32 bit で切り捨てない"]
}
*/
void test_large_advanced_artifact_size_is_preserved() {
    const std::string text = replace_once(advanced_json(), "\"size_bytes\": 1024", "\"size_bytes\": 3221225472");
    const auto manifest = parse_model_pack_manifest(text);
    KADOKA_REQUIRE(manifest.artifacts.size() == 1);
    KADOKA_REQUIRE(manifest.artifacts[0].size_bytes == 3221225472ULL);
    const auto again = parse_model_pack_manifest(serialize_model_pack_manifest(manifest));
    KADOKA_REQUIRE(again.artifacts[0].size_bytes == 3221225472ULL);
}

int main() {
    try {
        test_round_trip_and_class_distinction();
        test_large_advanced_artifact_size_is_preserved();
        test_unknown_version_and_keys_are_rejected();
        test_class_artifact_rules();
        test_value_constraints();
        test_artifact_path_and_checksum_format();
        test_catalog_list_filter_and_reasons();
        test_duplicate_version_handling();
        test_fingerprint_is_content_based();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model pack catalog tests: OK\n";
    return 0;
}
