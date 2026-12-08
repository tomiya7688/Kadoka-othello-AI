#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/model_pack_verify.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "PackAssetDescriptor": "release に置いた pack の成果物 1 件の参照。取得先・サイズ・sha256 を持つ（#336）" },
  "フィールド": {
    "url": "取得先の URL（取得は PackDownloader が行う）",
    "size_bytes": "期待するバイト数",
    "sha256": "期待する sha256（sha256:<64桁>）"
  }
}
*/
struct PackAssetDescriptor {
    std::string url;
    std::uint64_t size_bytes{0};
    std::string sha256;
};

// 取得の hook。destination に内容を書き、失敗なら false と理由を返す（ネットワークの実装は呼び出し側）（#336）
using PackDownloader = std::function<bool(const std::string& url, const std::string& destination, std::string* error)>;

/*
{
  "責務": { "download_pack_asset": "成果物を取得し、サイズと sha256 を確かめてから最終的な場所へ置く（#336・#337）" },
  "処理": [
    "取得先を『destination.part』へ書かせる",
    "サイズと sha256 を descriptor と照らす。一致しなければ .part を消して失敗を返す",
    "一致したら .part を destination へ改名する（途中で止まっても destination は現れない）"
  ],
  "引数": {
    "asset": "取得する成果物の参照",
    "destination": "最終的な保存先のパス",
    "downloader": "取得の hook"
  },
  "戻り値": { "PackVerifyResult": "取得と検証の結果" }
}
*/
[[nodiscard]] PackVerifyResult download_pack_asset(
    const PackAssetDescriptor& asset,
    const std::string& destination,
    const PackDownloader& downloader);

// 導入・削除の失敗の理由（#336）
enum class InstallError : std::uint8_t {
    None,
    InvalidManifest,
    AlreadyInstalled,
    VerificationFailed,
    CopyFailed,
    NotInstalled,
    InUse,
};

/*
{
  "責務": { "InstallResult": "導入・削除の結果。失敗の理由と、利用者に見せる文を返す（#336）" },
  "フィールド": {
    "ok": "成功なら true",
    "error": "失敗の理由。成功なら None",
    "pack_dir": "導入先のフォルダ（成功時）",
    "message": "利用者に見せる説明の文（日本語）"
  }
}
*/
struct InstallResult {
    bool ok{false};
    InstallError error{InstallError::None};
    std::string pack_dir;
    std::string message;
};

// 参照中かを返す hook。true の pack は削除を拒否する（#338 の lifetime manager と結ぶ）（#336）
using PackReferenceGuard = std::function<bool(const std::string& id, const std::string& version)>;

/*
{
  "責務": { "ModelPackStore": "導入済み pack のフォルダを管理する。導入は一時フォルダで行い、検証を通った後で最終位置へ移す（#336）" },
  "処理": [
    "install: 宣言を検証し、成果物を一時フォルダへコピーし、verify_model_pack で確かめてから最終位置へ rename する",
    "途中で失敗した導入は一時フォルダを消し、最終位置には何も残さない",
    "uninstall: 参照中の pack は拒否し、そうでなければその版のフォルダだけを消す",
    "recover_interrupted: 中断された導入の一時フォルダを起動時に消す",
    "installed: 最終位置にある宣言を読み、不正なものは一覧に入れない"
  ],
  "補足": [
    "保存先は root/packs/<id>/<version>/ と root/staging/ だけで、Standard の同梱ファイルには触れない",
    "id と版は、フォルダ名として安全な文字（英数字・『.』『_』『-』）だけを許す"
  ]
}
*/
class ModelPackStore {
public:
    explicit ModelPackStore(std::string root);

    // 宣言と成果物のフォルダを導入する。source_dir には成果物を置いておく
    [[nodiscard]] InstallResult install(
        const ModelPackManifest& manifest,
        const std::string& source_dir,
        const SignatureVerifier& signature = {});

    // 導入済みの版を削除する。参照中なら拒否する
    [[nodiscard]] InstallResult uninstall(
        const std::string& id,
        const std::string& version,
        const PackReferenceGuard& is_referenced = {});

    // 中断された導入の残り（一時フォルダ）を消し、消した件数を返す
    std::size_t recover_interrupted();

    // 導入済みの宣言を id と版の順に返す
    [[nodiscard]] std::vector<ModelPackManifest> installed() const;

    // 版のフォルダの場所（導入されているかは見ない）
    [[nodiscard]] std::string pack_dir(const std::string& id, const std::string& version) const;

private:
    std::string root_;
    std::uint64_t staging_counter_{0};
};

}  // namespace kadoka::othello
