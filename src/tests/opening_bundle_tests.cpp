#include "kadoka_othello/opening_bundle.hpp"

#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/sha256.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::opening_bundle;
namespace fs = std::filesystem;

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

// 文字列の sha256 を sha256:<hex> の形で返す（テスト用）
std::string digest(const std::string& bytes) {
    Sha256Hasher h;
    h.update(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    return "sha256:" + h.finish_hex();
}

// テスト用の一時ディレクトリ（既存の内容は消す）
fs::path fresh_root(const std::string& name) {
    const fs::path root = kadoka::othello::test::temp_root() / ("kadoka_bundle_test_" + name);
    fs::remove_all(root);
    fs::create_directories(root);
    return root;
}

// 互換な book と model の組を作る。book の内容で version を変える
BundleManifest manifest_for(const std::string& id, std::uint64_t version, const std::string& book,
                            const std::string& model) {
    BundleManifest m;
    m.bundle_id = id;
    m.version = version;
    m.code_version = "test";
    m.seed_checksum = "sha256:seed";
    m.book = BundleAsset{"book.json", digest(book)};
    m.fallback_model = BundleAsset{"model.bin", digest(model)};
    m.fallback_book_checksum = digest(book);
    return m;
}

// 検査を通る bundle を公開する
std::string publish_ok(const fs::path& root, const std::string& id, std::uint64_t version,
                       const std::string& book, const std::string& model) {
    return publish_bundle(root, manifest_for(id, version, book, model), book, model);
}

// manifest の JSON は読み直すと同じ内容になり、fingerprint も一致する
void test_manifest_round_trip_and_fingerprint() {
    const BundleManifest m = manifest_for("opening", 1, "book-1", "model-1");
    const std::string json = manifest_to_json(m);
    const BundleManifest back = parse_manifest(json);
    KADOKA_REQUIRE(manifest_to_json(back) == json);
    KADOKA_REQUIRE(manifest_fingerprint(back) == manifest_fingerprint(m));
}

// 互換でない組（model が別の book に紐づく）は公開できない
void test_incompatible_pair_is_rejected() {
    const fs::path root = fresh_root("incompatible");
    BundleManifest m = manifest_for("opening", 1, "book-1", "model-1");
    m.fallback_book_checksum = digest("book-other");
    expect_throw<std::invalid_argument>([&] { (void)publish_bundle(root, m, "book-1", "model-1"); });
    KADOKA_REQUIRE(!fs::exists(root / "bundles" / "opening@1"));
}

// 成果物の内容と manifest の checksum が違えば公開できない（partial update の防止）
void test_checksum_mismatch_publishes_nothing() {
    const fs::path root = fresh_root("mismatch");
    const BundleManifest m = manifest_for("opening", 1, "book-1", "model-1");
    expect_throw<std::invalid_argument>([&] { (void)publish_bundle(root, m, "book-1", "model-X"); });
    KADOKA_REQUIRE(!fs::exists(root / "bundles" / "opening@1"));
    KADOKA_REQUIRE(!fs::exists(root / "staging" / "opening@1"));
}

// 公開と昇格の後、champion は検査を通って読める
void test_publish_promote_and_load() {
    const fs::path root = fresh_root("promote");
    const std::string name = publish_ok(root, "opening", 1, "book-1", "model-1");
    KADOKA_REQUIRE(name == "opening@1");
    promote_champion(root, name);
    const LoadedBundle champion = load_champion(root);
    KADOKA_REQUIRE(champion.manifest.bundle_id == "opening");
    KADOKA_REQUIRE(champion.book_bytes == "book-1");
    KADOKA_REQUIRE(champion.model_bytes == "model-1");
}

// 同じ id@version は再公開できない（bundle は不変）
void test_bundle_is_immutable() {
    const fs::path root = fresh_root("immutable");
    publish_ok(root, "opening", 1, "book-1", "model-1");
    expect_throw<std::invalid_argument>([&] { (void)publish_ok(root, "opening", 1, "book-2", "model-2"); });
}

// 公開しただけでは champion は変わらない。昇格までは旧 champion が読める（atomic 切替）
void test_publish_alone_keeps_old_champion() {
    const fs::path root = fresh_root("atomic");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    publish_ok(root, "opening", 2, "book-2", "model-2");
    const LoadedBundle champion = load_champion(root);
    KADOKA_REQUIRE(champion.manifest.version == 1);
    KADOKA_REQUIRE(champion.book_bytes == "book-1");
}

// 改ざんされた book は load で拒否し、別の model へは fallback しない
void test_tampered_asset_is_rejected_without_fallback() {
    const fs::path root = fresh_root("tamper");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    std::ofstream(root / "bundles" / "opening@1" / "book.json", std::ios::binary | std::ios::trunc) << "book-evil";
    expect_throw<std::invalid_argument>([&] { (void)load_champion(root); });
}

// 欠落した model は load で拒否する
void test_missing_asset_is_rejected() {
    const fs::path root = fresh_root("missing");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    fs::remove(root / "bundles" / "opening@1" / "model.bin");
    expect_throw<std::invalid_argument>([&] { (void)load_champion(root); });
}

// 昇格で旧 champion を履歴に残し、rollback で戻せる
void test_rollback_restores_previous_champion() {
    const fs::path root = fresh_root("rollback");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    promote_champion(root, publish_ok(root, "opening", 2, "book-2", "model-2"));
    KADOKA_REQUIRE(load_champion(root).manifest.version == 2);
    rollback_champion(root);
    const LoadedBundle back = load_champion(root);
    KADOKA_REQUIRE(back.manifest.version == 1);
    KADOKA_REQUIRE(back.book_bytes == "book-1");
    // 履歴が空になったら、もう戻せない
    expect_throw<std::invalid_argument>([&] { rollback_champion(root); });
}

// pointer が指す bundle が無ければ、別の bundle を探さずに失敗する
void test_missing_champion_bundle_fails_closed() {
    const fs::path root = fresh_root("dangling");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    fs::remove_all(root / "bundles" / "opening@1");
    expect_throw<std::invalid_argument>([&] { (void)load_champion(root); });
}

// 昇格先が存在しない・検査に通らない時は pointer を変えない
void test_failed_promotion_keeps_pointer() {
    const fs::path root = fresh_root("failed_promote");
    promote_champion(root, publish_ok(root, "opening", 1, "book-1", "model-1"));
    expect_throw<std::invalid_argument>([&] { promote_champion(root, "opening@9"); });
    KADOKA_REQUIRE(load_champion(root).manifest.version == 1);
}

// 不正なファイル名（パス区切り・..）と、互換性方針の未知の値は拒否する
void test_unsafe_manifest_fields_are_rejected() {
    BundleManifest m = manifest_for("opening", 1, "book-1", "model-1");
    m.fallback_model.file = "../model.bin";
    expect_throw<std::invalid_argument>([&] { (void)parse_manifest(manifest_to_json(m)); });
    std::string json = manifest_to_json(manifest_for("opening", 1, "book-1", "model-1"));
    const std::string from = "exact_book_checksum";
    json.replace(json.find(from), from.size(), "approximate");
    expect_throw<std::invalid_argument>([&] { (void)parse_manifest(json); });
}

}  // namespace

int main() {
    try {
        test_manifest_round_trip_and_fingerprint();
        test_incompatible_pair_is_rejected();
        test_checksum_mismatch_publishes_nothing();
        test_publish_promote_and_load();
        test_bundle_is_immutable();
        test_publish_alone_keeps_old_champion();
        test_tampered_asset_is_rejected_without_fallback();
        test_missing_asset_is_rejected();
        test_rollback_restores_previous_champion();
        test_missing_champion_bundle_fails_closed();
        test_failed_promotion_keeps_pointer();
        test_unsafe_manifest_fields_are_rejected();
    } catch (const std::exception& ex) {
        std::cerr << "opening_bundle_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "opening_bundle_tests passed\n";
    return 0;
}
