#include "kadoka_othello/model_pack_verify.hpp"

#include <filesystem>
#include <stdexcept>
#include <system_error>

#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello {

namespace {

// 失敗の結果を作る。利用者向けの文は成果物のパスを含めて組み立てる
PackVerifyResult failure(PackVerifyError error, const std::string& path, const std::string& message) {
    PackVerifyResult result;
    result.ok = false;
    result.error = error;
    result.path = path;
    result.message = message;
    return result;
}

}  // namespace

PackVerifyResult verify_model_pack(
    const ModelPackManifest& manifest,
    const std::string& pack_dir,
    const std::optional<std::string>& expected_version,
    const SignatureVerifier& signature) {
    if (expected_version && *expected_version != manifest.version) {
        return failure(
            PackVerifyError::VersionMismatch,
            "",
            "版が一致しません（期待: " + *expected_version + "、宣言: " + manifest.version + "）");
    }

    const std::filesystem::path root(pack_dir);
    for (const auto& artifact : manifest.artifacts) {
        const std::filesystem::path file = root / artifact.path;
        std::error_code ec;
        const auto status = std::filesystem::symlink_status(file, ec);
        // 成果物が無い、または通常のファイルでない（リンク・フォルダ）場合は拒否する
        if (ec || !std::filesystem::exists(status) || !std::filesystem::is_regular_file(status)) {
            return failure(PackVerifyError::MissingArtifact, artifact.path,
                           "成果物が見つからないか、通常のファイルではありません: " + artifact.path);
        }

        const auto size = std::filesystem::file_size(file, ec);
        if (ec || size != artifact.size_bytes) {
            return failure(PackVerifyError::SizeMismatch, artifact.path,
                           "成果物のサイズが宣言と一致しません: " + artifact.path);
        }

        std::string actual;
        try {
            actual = sha256_of_file(file.string());
        } catch (const std::runtime_error&) {
            return failure(PackVerifyError::ReadFailed, artifact.path,
                           "成果物を読めませんでした: " + artifact.path);
        }
        if (actual != artifact.sha256) {
            return failure(PackVerifyError::ChecksumMismatch, artifact.path,
                           "成果物の sha256 が宣言と一致しません（改変の疑い）: " + artifact.path);
        }
    }

    if (signature && !signature(manifest, serialize_model_pack_manifest(manifest))) {
        return failure(PackVerifyError::SignatureRejected, "", "署名の検証に失敗しました");
    }

    PackVerifyResult result;
    result.ok = true;
    result.error = PackVerifyError::None;
    result.message = "検証に成功しました";
    return result;
}

std::string_view pack_verify_error_name(PackVerifyError error) noexcept {
    switch (error) {
        case PackVerifyError::None: return "none";
        case PackVerifyError::MissingArtifact: return "missing_artifact";
        case PackVerifyError::SizeMismatch: return "size_mismatch";
        case PackVerifyError::ChecksumMismatch: return "checksum_mismatch";
        case PackVerifyError::VersionMismatch: return "version_mismatch";
        case PackVerifyError::SignatureRejected: return "signature_rejected";
        case PackVerifyError::ReadFailed: return "read_failed";
    }
    return "none";
}

}  // namespace kadoka::othello
