#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/model_pack_store.hpp"
#include "kadoka_othello/model_pack_verify.hpp"
#include "kadoka_othello/sha256.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
namespace fs = std::filesystem;

namespace {

// テスト用の作業フォルダ（ctest の作業フォルダ＝ビルドフォルダの下）を空にして作る
fs::path work_dir(const std::string& name) {
    const fs::path dir = fs::current_path() / "model_pack_store_work" / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
}

void write_text(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream out(path, std::ios::binary);
    out << text;
}

std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

const std::string kWeights = "hello model";

// 成果物 1 件（weights/model.bin）を持つ Advanced の宣言。sha256 は内容から計算する
ModelPackManifest advanced_manifest(const std::string& version = "1.0.0") {
    ModelPackManifest manifest;
    manifest.id = "adv.alpha";
    manifest.version = version;
    manifest.model_class = ModelClass::Advanced;
    manifest.model_type = "policy_value";
    manifest.capability.supported_board_sizes = {8};
    manifest.capability.player_selectable_board_sizes = {8};
    manifest.capability.supported_variants = {GameVariant::Standard};
    manifest.capability.roles = {AIRole::Player};
    manifest.license = "CC0-1.0";
    manifest.training_version = "t1";
    manifest.artifacts.push_back({"weights/model.bin", kWeights.size(), sha256_hex(kWeights)});
    manifest.artifacts.back().sha256 = "sha256:" + manifest.artifacts.back().sha256;
    return manifest;
}

// 宣言と成果物を一時フォルダに置く（導入前の状態を作る）
fs::path make_source(const fs::path& base, const ModelPackManifest& manifest) {
    const fs::path source = base / "source";
    write_text(source / "weights" / "model.bin", kWeights);
    (void)manifest;
    return source;
}

// SHA-256 の既知の値（FIPS 180-4 のテストベクタ）で計算が正しいことを確かめる（#337）
void test_sha256_known_vectors() {
    KADOKA_REQUIRE(sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    KADOKA_REQUIRE(sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    // 56 バイトを超える入力（パディングが 2 ブロックになる場合）
    KADOKA_REQUIRE(sha256_hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
                   "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    // 分割して入力しても同じ値になる（ブロック境界をまたぐ）
    std::string big(1000, '\0');
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 31 + 7);
    Sha256Hasher chunked;
    for (std::size_t offset = 0; offset < big.size(); offset += 37) {
        const std::size_t take = std::min<std::size_t>(37, big.size() - offset);
        chunked.update(reinterpret_cast<const unsigned char*>(big.data() + offset), take);
    }
    KADOKA_REQUIRE(chunked.finish_hex() == sha256_hex(big));

    const fs::path file = work_dir("sha") / "data.bin";
    write_text(file, "abc");
    KADOKA_REQUIRE(sha256_of_file(file.string()) == "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

// 正しい pack は通り、改変・サイズ違い・欠落・版違い・署名拒否は理由付きで拒否する（#337）
void test_verify_reasons() {
    const fs::path base = work_dir("verify");
    const auto manifest = advanced_manifest();
    const fs::path source = make_source(base, manifest);

    KADOKA_REQUIRE(verify_model_pack(manifest, source.string(), manifest.version).ok);

    // 改変: 同じサイズで中身だけ変える
    write_text(source / "weights" / "model.bin", "hello modem");
    auto result = verify_model_pack(manifest, source.string());
    KADOKA_REQUIRE(!result.ok);
    KADOKA_REQUIRE(result.error == PackVerifyError::ChecksumMismatch);
    KADOKA_REQUIRE(result.path == "weights/model.bin");
    KADOKA_REQUIRE(!result.message.empty());

    // サイズ違い
    write_text(source / "weights" / "model.bin", "short");
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string()).error == PackVerifyError::SizeMismatch);

    // 欠落
    fs::remove(source / "weights" / "model.bin");
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string()).error == PackVerifyError::MissingArtifact);

    // 版の不一致は版の理由で拒否する
    write_text(source / "weights" / "model.bin", kWeights);
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string(), std::string("2.0.0")).error == PackVerifyError::VersionMismatch);

    // 署名 hook が拒否すれば拒否する。受理すれば通る
    const auto reject_all = [](const ModelPackManifest&, std::string_view) { return false; };
    const auto accept_all = [](const ModelPackManifest&, std::string_view) { return true; };
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string(), std::nullopt, reject_all).error == PackVerifyError::SignatureRejected);
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string(), std::nullopt, accept_all).ok);
    KADOKA_REQUIRE(pack_verify_error_name(PackVerifyError::ChecksumMismatch) == "checksum_mismatch");

    // シンボリックリンクの成果物は、pack の外を読ませないため拒否する
    const fs::path outside = base / "outside.bin";
    write_text(outside, kWeights);
    fs::remove(source / "weights" / "model.bin");
    fs::create_symlink(outside, source / "weights" / "model.bin");
    KADOKA_REQUIRE(verify_model_pack(manifest, source.string()).error == PackVerifyError::MissingArtifact);
}

// 取得は .part を経て検証してから置く。検証に失敗すれば保存先は現れない（#336・#337）
void test_download_verifies_before_placing() {
    const fs::path base = work_dir("download");
    const std::string sha = "sha256:" + sha256_hex(kWeights);
    const PackAssetDescriptor asset{"https://example.invalid/model.bin", kWeights.size(), sha};

    const PackDownloader good = [](const std::string&, const std::string& destination, std::string*) {
        write_text(destination, kWeights);
        return true;
    };
    const fs::path ok_path = base / "ok.bin";
    KADOKA_REQUIRE(download_pack_asset(asset, ok_path.string(), good).ok);
    KADOKA_REQUIRE(fs::exists(ok_path));
    KADOKA_REQUIRE(!fs::exists(base / "ok.bin.part"));

    // 中身が違えば .part を消し、保存先は作らない
    const PackDownloader corrupt = [](const std::string&, const std::string& destination, std::string*) {
        write_text(destination, "hello modem");
        return true;
    };
    const fs::path bad_path = base / "bad.bin";
    const auto corrupt_result = download_pack_asset(asset, bad_path.string(), corrupt);
    KADOKA_REQUIRE(corrupt_result.error == PackVerifyError::ChecksumMismatch);
    KADOKA_REQUIRE(!fs::exists(bad_path));
    KADOKA_REQUIRE(!fs::exists(base / "bad.bin.part"));

    // 取得自体が失敗しても保存先は現れない
    const PackDownloader failing = [](const std::string&, const std::string&, std::string* error) {
        *error = "network down";
        return false;
    };
    KADOKA_REQUIRE(download_pack_asset(asset, (base / "none.bin").string(), failing).error == PackVerifyError::ReadFailed);
    KADOKA_REQUIRE(!fs::exists(base / "none.bin"));
}

// 導入・再導入・成果物の欠落・改変で、導入先に何も残さないことを確かめる（#336）
void test_install_and_failure_cleanup() {
    const fs::path base = work_dir("install");
    const auto manifest = advanced_manifest();
    const fs::path source = make_source(base, manifest);
    ModelPackStore store((base / "store").string());

    const auto installed = store.install(manifest, source.string());
    KADOKA_REQUIRE(installed.ok);
    KADOKA_REQUIRE(fs::exists(fs::path(installed.pack_dir) / "weights" / "model.bin"));
    KADOKA_REQUIRE(fs::exists(fs::path(installed.pack_dir) / "model_pack.json"));
    KADOKA_REQUIRE(store.installed().size() == 1);
    KADOKA_REQUIRE(store.installed()[0].id == "adv.alpha");

    // 同じ版の再導入は拒否する
    KADOKA_REQUIRE(store.install(manifest, source.string()).error == InstallError::AlreadyInstalled);

    // 成果物が無い、または改変されている場合は、導入先を作らず一時フォルダも残さない
    const auto other = advanced_manifest("2.0.0");
    const fs::path missing_source = base / "missing_source";
    KADOKA_REQUIRE(store.install(other, missing_source.string()).error == InstallError::CopyFailed);
    KADOKA_REQUIRE(!fs::exists(store.pack_dir("adv.alpha", "2.0.0")));

    const fs::path tampered = base / "tampered";
    write_text(tampered / "weights" / "model.bin", "hello modem");
    KADOKA_REQUIRE(store.install(other, tampered.string()).error == InstallError::VerificationFailed);
    KADOKA_REQUIRE(!fs::exists(store.pack_dir("adv.alpha", "2.0.0")));
    KADOKA_REQUIRE(store.installed().size() == 1);

    // 不正な宣言（版が空）は導入の前に拒否する
    auto bad = advanced_manifest();
    bad.version = "";
    KADOKA_REQUIRE(store.install(bad, source.string()).error == InstallError::InvalidManifest);
    // フォルダ名に使えない版も拒否する
    auto unsafe = advanced_manifest("../escape");
    KADOKA_REQUIRE(store.install(unsafe, source.string()).error == InstallError::InvalidManifest);
}

// 中断された導入の一時フォルダは起動時に消え、最終位置には影響しない（#336）
void test_interrupted_install_is_recovered() {
    const fs::path base = work_dir("interrupted");
    const auto manifest = advanced_manifest();
    const fs::path source = make_source(base, manifest);
    ModelPackStore store((base / "store").string());
    KADOKA_REQUIRE(store.install(manifest, source.string()).ok);

    // 途中で止まった導入の残りを模す
    write_text(base / "store" / "staging" / "adv.alpha-2.0.0-99" / "weights" / "model.bin", "partial");
    KADOKA_REQUIRE(store.recover_interrupted() == 1);
    KADOKA_REQUIRE(!fs::exists(base / "store" / "staging" / "adv.alpha-2.0.0-99"));
    KADOKA_REQUIRE(store.installed().size() == 1);
    KADOKA_REQUIRE(store.recover_interrupted() == 0);
}

// 削除は参照中を拒否し、その版のフォルダだけを消す。Standard の同梱物には触れない（#336）
void test_uninstall_guard_and_standard_unaffected() {
    const fs::path base = work_dir("uninstall");

    // 同梱の Standard 相当のフォルダ（store の外）を用意し、内容を控える
    const fs::path standard = base / "standard_package";
    write_text(standard / "model_pack.json", "standard bytes");
    write_text(standard / "rules.txt", "keep");
    const std::string before_manifest = read_text(standard / "model_pack.json");

    const auto first = advanced_manifest("1.0.0");
    const auto second = advanced_manifest("1.1.0");
    const fs::path source = make_source(base, first);
    ModelPackStore store((base / "store").string());
    KADOKA_REQUIRE(store.install(first, source.string()).ok);
    KADOKA_REQUIRE(store.install(second, source.string()).ok);

    // 参照中は消さない
    const PackReferenceGuard in_use = [](const std::string& id, const std::string& version) {
        return id == "adv.alpha" && version == "1.0.0";
    };
    KADOKA_REQUIRE(store.uninstall("adv.alpha", "1.0.0", in_use).error == InstallError::InUse);
    KADOKA_REQUIRE(fs::exists(store.pack_dir("adv.alpha", "1.0.0")));

    // 参照が無ければ、その版だけが消え、同じ id の別の版は残る
    KADOKA_REQUIRE(store.uninstall("adv.alpha", "1.1.0", in_use).ok);
    KADOKA_REQUIRE(!fs::exists(store.pack_dir("adv.alpha", "1.1.0")));
    KADOKA_REQUIRE(fs::exists(store.pack_dir("adv.alpha", "1.0.0")));
    KADOKA_REQUIRE(store.uninstall("adv.alpha", "1.1.0").error == InstallError::NotInstalled);

    // Standard の同梱物は一切変わらない
    KADOKA_REQUIRE(read_text(standard / "model_pack.json") == before_manifest);
    KADOKA_REQUIRE(read_text(standard / "rules.txt") == "keep");
}

}  // namespace

int main() {
    try {
        test_sha256_known_vectors();
        test_verify_reasons();
        test_download_verifies_before_placing();
        test_install_and_failure_cleanup();
        test_interrupted_install_is_recovered();
        test_uninstall_guard_and_standard_unaffected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "model pack store tests: OK\n";
    return 0;
}
