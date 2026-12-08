#include <exception>
#include <iostream>
#include <string>

#include "kadoka_othello/model_pack_catalog.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/model_pack_view.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

const std::string kSha = "sha256:" + std::string(64, 'c');

// 資源を宣言した Advanced の宣言
ModelPackManifest advanced_with_resources() {
    ModelPackManifest manifest;
    manifest.id = "adv.view";
    manifest.version = "3.0.0";
    manifest.model_class = ModelClass::Advanced;
    manifest.model_type = "policy_value";
    manifest.capability.supported_board_sizes = {8};
    manifest.capability.player_selectable_board_sizes = {8};
    manifest.capability.supported_variants = {GameVariant::Standard};
    manifest.capability.roles = {AIRole::Player};
    manifest.resources.ram_mb = 4096;
    manifest.resources.gpu = GpuPolicy::GpuRequired;
    manifest.resources.threads = 4;
    manifest.resources.expected_move_ms = 250;
    manifest.artifacts.push_back({"w.bin", 2048, kSha});
    manifest.license = "CC0-1.0";
    manifest.training_version = "t";
    manifest.strength_estimate = "有段者 初段目安";
    return manifest;
}

CatalogEntry entry_for(const ModelPackManifest& manifest, bool installed, bool compatible) {
    CatalogEntry entry;
    entry.id = manifest.id;
    entry.version = manifest.version;
    entry.model_class = manifest.model_class;
    entry.installed = installed;
    entry.compatible = compatible;
    if (!installed) {
        entry.unavailable_reason = "not_installed";
    } else if (!compatible) {
        entry.unavailable_reason = "unsupported_variant";
    }
    return entry;
}

// 区分と強さの目安は別の項目になり、Advanced には強さの保証ではない旨が付く（#341）
void test_strength_and_class_are_separated() {
    const auto manifest = advanced_with_resources();
    const auto view = build_model_pack_view(manifest, entry_for(manifest, true, true));
    KADOKA_REQUIRE(view.class_label.find("資源") != std::string::npos);
    KADOKA_REQUIRE(view.strength_label == "有段者 初段目安");
    KADOKA_REQUIRE(view.resource_label.find("4096 MB") != std::string::npos);
    KADOKA_REQUIRE(view.resource_label.find("GPU 必須") != std::string::npos);
    // 資源の文に強さの語は入らない
    KADOKA_REQUIRE(view.resource_label.find("初段") == std::string::npos);
    KADOKA_REQUIRE(view.advanced_notice.find("強さが上がることを保証") != std::string::npos);
}

// 未宣言の資源は 0 と表示せず『未宣言』と書く（#341）
void test_undeclared_resources_are_shown_as_undeclared() {
    auto manifest = advanced_with_resources();
    manifest.resources = ModelResourceRequirements{};
    manifest.strength_estimate.reset();
    const auto view = build_model_pack_view(manifest, entry_for(manifest, true, true));
    KADOKA_REQUIRE(view.resource_label.find("メモリ 未宣言") != std::string::npos);
    KADOKA_REQUIRE(view.resource_label.find("VRAM 未宣言") != std::string::npos);
    KADOKA_REQUIRE(view.strength_label == "未評価");
}

// 未導入の Advanced は取得が必要と示し、選べない理由は hook の文を優先する（#341）
void test_download_required_and_unavailable_hook() {
    const auto manifest = advanced_with_resources();
    const auto missing = build_model_pack_view(manifest, entry_for(manifest, false, true));
    KADOKA_REQUIRE(missing.download_required);
    KADOKA_REQUIRE(!missing.available);
    KADOKA_REQUIRE(missing.unavailable_label.find("未導入") != std::string::npos);

    const auto hooked = build_model_pack_view(
        manifest, entry_for(manifest, false, true),
        [](std::string_view reason) { return "表示用: " + std::string(reason); });
    KADOKA_REQUIRE(hooked.unavailable_label == "表示用: not_installed");

    // 導入済みで互換しない時は、理由を見せる
    const auto incompatible = build_model_pack_view(manifest, entry_for(manifest, true, false));
    KADOKA_REQUIRE(!incompatible.download_required);
    KADOKA_REQUIRE(!incompatible.available);
    KADOKA_REQUIRE(incompatible.unavailable_label.find("unsupported_variant") != std::string::npos);

    const auto usable = build_model_pack_view(manifest, entry_for(manifest, true, true));
    KADOKA_REQUIRE(usable.available);
    KADOKA_REQUIRE(usable.unavailable_label.empty());
}

// 標準の同梱 AI は取得不要で、Advanced の注意文は付かない（#341）
void test_standard_has_no_advanced_notice() {
    ModelPackManifest standard = advanced_with_resources();
    standard.model_class = ModelClass::Standard;
    standard.artifacts.clear();
    standard.strength_estimate.reset();
    const auto view = build_model_pack_view(standard, entry_for(standard, true, true));
    KADOKA_REQUIRE(view.class_label == "標準");
    KADOKA_REQUIRE(view.advanced_notice.empty());
    KADOKA_REQUIRE(view.size_label == "同梱");
    KADOKA_REQUIRE(!view.download_required);
}

}  // namespace

int main() {
    try {
        test_strength_and_class_are_separated();
        test_undeclared_resources_are_shown_as_undeclared();
        test_download_required_and_unavailable_hook();
        test_standard_has_no_advanced_notice();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model pack view tests: OK\n";
    return 0;
}
