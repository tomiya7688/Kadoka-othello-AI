#include "kadoka_othello/model_pack_store.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <system_error>

#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello {

namespace {

namespace fs = std::filesystem;

constexpr const char* kPacksDirName = "packs";
constexpr const char* kStagingDirName = "staging";
constexpr const char* kManifestFileName = "model_pack.json";

// フォルダ名として安全な 1 要素か（英数字・『.』『_』『-』だけ。『.』『..』は拒否する）
bool is_safe_component(const std::string& text) {
    if (text.empty() || text == "." || text == "..") return false;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '.' || c == '_' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// 利用者に見せる失敗の結果を作る
InstallResult install_failure(InstallError error, const std::string& message) {
    InstallResult result;
    result.ok = false;
    result.error = error;
    result.message = message;
    return result;
}

// 一時フォルダを消す。消せなくても導入の結果には影響させない（起動時の掃除で再度消す）
void remove_quietly(const fs::path& path) {
    std::error_code ec;
    fs::remove_all(path, ec);
}

// 通常のファイルとして読めるかを確かめ、コピーする
void copy_artifact(const fs::path& source, const fs::path& destination) {
    std::error_code ec;
    const auto status = fs::symlink_status(source, ec);
    if (ec || !fs::is_regular_file(status)) {
        throw std::runtime_error("成果物が通常のファイルではありません: " + source.string());
    }
    fs::create_directories(destination.parent_path());
    fs::copy_file(source, destination, fs::copy_options::overwrite_existing);
}

}  // namespace

PackVerifyResult download_pack_asset(
    const PackAssetDescriptor& asset,
    const std::string& destination,
    const PackDownloader& downloader) {
    const std::string part = destination + ".part";
    auto fail = [&](PackVerifyError error, const std::string& message) {
        std::error_code ec;
        fs::remove(part, ec);
        PackVerifyResult result;
        result.ok = false;
        result.error = error;
        result.message = message;
        return result;
    };

    if (!downloader) {
        return fail(PackVerifyError::ReadFailed, "取得の手段が設定されていません");
    }
    std::string error_text;
    if (!downloader(asset.url, part, &error_text)) {
        return fail(PackVerifyError::ReadFailed, "取得に失敗しました: " + error_text);
    }

    std::error_code ec;
    const auto size = fs::file_size(part, ec);
    if (ec || size != asset.size_bytes) {
        return fail(PackVerifyError::SizeMismatch, "取得したファイルのサイズが一致しません");
    }
    std::string actual;
    try {
        actual = sha256_of_file(part);
    } catch (const std::runtime_error&) {
        return fail(PackVerifyError::ReadFailed, "取得したファイルを読めませんでした");
    }
    if (actual != asset.sha256) {
        return fail(PackVerifyError::ChecksumMismatch, "取得したファイルの sha256 が一致しません");
    }

    // 検証が通ってから最終的な名前にする。途中で止まっても destination は現れない
    fs::rename(part, destination, ec);
    if (ec) {
        return fail(PackVerifyError::ReadFailed, "保存先へ置けませんでした");
    }
    PackVerifyResult result;
    result.ok = true;
    result.error = PackVerifyError::None;
    result.message = "取得と検証に成功しました";
    return result;
}

ModelPackStore::ModelPackStore(std::string root) : root_(std::move(root)) {}

std::string ModelPackStore::pack_dir(const std::string& id, const std::string& version) const {
    return (fs::path(root_) / kPacksDirName / id / version).string();
}

InstallResult ModelPackStore::install(
    const ModelPackManifest& manifest,
    const std::string& source_dir,
    const SignatureVerifier& signature) {
    try {
        validate_model_pack_manifest(manifest);
    } catch (const std::invalid_argument& error) {
        return install_failure(InstallError::InvalidManifest, error.what());
    }
    if (!is_safe_component(manifest.id) || !is_safe_component(manifest.version)) {
        return install_failure(InstallError::InvalidManifest, "id と版はフォルダ名として安全な文字だけにしてください");
    }

    const fs::path final_dir = pack_dir(manifest.id, manifest.version);
    std::error_code ec;
    if (fs::exists(final_dir, ec)) {
        return install_failure(InstallError::AlreadyInstalled, "この版は導入済みです: " + manifest.id + " " + manifest.version);
    }

    // 一時フォルダへ成果物と宣言を集める。最終位置はまだ作らない
    const fs::path staging = fs::path(root_) / kStagingDirName /
                             (manifest.id + "-" + manifest.version + "-" + std::to_string(++staging_counter_));
    remove_quietly(staging);
    try {
        fs::create_directories(staging);
        for (const auto& artifact : manifest.artifacts) {
            copy_artifact(fs::path(source_dir) / artifact.path, staging / artifact.path);
        }
        std::ofstream manifest_out(staging / kManifestFileName, std::ios::binary);
        manifest_out << serialize_model_pack_manifest(manifest);
        manifest_out.close();
        if (!manifest_out) {
            throw std::runtime_error("宣言を書けませんでした");
        }
    } catch (const std::exception& error) {
        remove_quietly(staging);
        return install_failure(InstallError::CopyFailed, std::string("導入の準備に失敗しました: ") + error.what());
    }

    // 一時フォルダの内容を、宣言に照らして検証する
    const auto verified = verify_model_pack(manifest, staging.string(), manifest.version, signature);
    if (!verified.ok) {
        remove_quietly(staging);
        return install_failure(InstallError::VerificationFailed, verified.message);
    }

    // 最終位置へ移す。同じファイルシステム内の rename なので、中途半端な状態は現れない
    try {
        fs::create_directories(final_dir.parent_path());
        fs::rename(staging, final_dir);
    } catch (const std::exception& error) {
        remove_quietly(staging);
        return install_failure(InstallError::CopyFailed, std::string("導入先へ置けませんでした: ") + error.what());
    }

    InstallResult result;
    result.ok = true;
    result.error = InstallError::None;
    result.pack_dir = final_dir.string();
    result.message = "導入しました: " + manifest.id + " " + manifest.version;
    return result;
}

InstallResult ModelPackStore::uninstall(
    const std::string& id,
    const std::string& version,
    const PackReferenceGuard& is_referenced) {
    if (!is_safe_component(id) || !is_safe_component(version)) {
        return install_failure(InstallError::NotInstalled, "指定された id または版が不正です");
    }
    const fs::path target = pack_dir(id, version);
    std::error_code ec;
    if (!fs::exists(target, ec)) {
        return install_failure(InstallError::NotInstalled, "導入されていません: " + id + " " + version);
    }
    if (is_referenced && is_referenced(id, version)) {
        return install_failure(InstallError::InUse, "使用中のため削除できません: " + id + " " + version);
    }

    // この版のフォルダだけを消す。同じ id の別の版や、Standard には触れない
    fs::remove_all(target, ec);
    if (ec) {
        return install_failure(InstallError::CopyFailed, "削除に失敗しました: " + ec.message());
    }
    // 空になった id のフォルダだけ片付ける
    const fs::path id_dir = target.parent_path();
    if (fs::is_empty(id_dir, ec) && !ec) {
        fs::remove(id_dir, ec);
    }

    InstallResult result;
    result.ok = true;
    result.error = InstallError::None;
    result.pack_dir = target.string();
    result.message = "削除しました: " + id + " " + version;
    return result;
}

std::size_t ModelPackStore::recover_interrupted() {
    const fs::path staging_root = fs::path(root_) / kStagingDirName;
    std::error_code ec;
    if (!fs::is_directory(staging_root, ec)) {
        return 0;
    }
    std::size_t removed = 0;
    for (const auto& entry : fs::directory_iterator(staging_root, ec)) {
        fs::remove_all(entry.path(), ec);
        ++removed;
    }
    return removed;
}

std::vector<ModelPackManifest> ModelPackStore::installed() const {
    std::vector<ModelPackManifest> manifests;
    const fs::path packs_root = fs::path(root_) / kPacksDirName;
    std::error_code ec;
    if (!fs::is_directory(packs_root, ec)) {
        return manifests;
    }
    for (const auto& id_entry : fs::directory_iterator(packs_root, ec)) {
        if (!id_entry.is_directory()) continue;
        for (const auto& version_entry : fs::directory_iterator(id_entry.path(), ec)) {
            if (!version_entry.is_directory()) continue;
            std::ifstream input(version_entry.path() / kManifestFileName, std::ios::binary);
            if (!input) continue;
            std::stringstream buffer;
            buffer << input.rdbuf();
            try {
                manifests.push_back(parse_model_pack_manifest(buffer.str()));
            } catch (const std::invalid_argument&) {
                // 壊れた宣言は一覧に入れない。検証の結果は導入時に示している
                continue;
            }
        }
    }
    std::sort(manifests.begin(), manifests.end(), [](const ModelPackManifest& a, const ModelPackManifest& b) {
        if (a.id != b.id) return a.id < b.id;
        return a.version < b.version;
    });
    return manifests;
}

}  // namespace kadoka::othello
