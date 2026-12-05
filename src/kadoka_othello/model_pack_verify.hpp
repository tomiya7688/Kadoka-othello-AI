#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "kadoka_othello/model_pack_manifest.hpp"

namespace kadoka::othello {

// 検証の失敗の理由。分岐はこの値で行い、表示は pack_verify_error_name を使う（#337）
enum class PackVerifyError : std::uint8_t {
    None,
    MissingArtifact,
    SizeMismatch,
    ChecksumMismatch,
    VersionMismatch,
    SignatureRejected,
    ReadFailed,
};

/*
{
  "責務": { "PackVerifyResult": "pack の検証の結果。失敗の理由と、どの成果物で失敗したかを表示できる形で返す（#337）" },
  "フィールド": {
    "ok": "検証を通ったら true",
    "error": "失敗の理由。ok のときは None",
    "path": "失敗した成果物の相対パス（版・署名の失敗では空）",
    "message": "利用者に見せる説明の文（日本語）"
  }
}
*/
struct PackVerifyResult {
    bool ok{false};
    PackVerifyError error{PackVerifyError::None};
    std::string path;
    std::string message;
};

// 署名・attestation の検証 hook。true で受理、false で拒否する。未設定なら署名は確かめない（#337）
using SignatureVerifier = std::function<bool(const ModelPackManifest& manifest, std::string_view canonical_text)>;

/*
{
  "責務": { "verify_model_pack": "導入前の pack フォルダを、宣言に照らして検証する（#337）" },
  "処理": [
    "expected_version が指定されていれば、宣言の版と一致することを確かめる（版の不一致は拒否）",
    "各成果物について、ファイルの存在・通常ファイルであること・バイト数・sha256 を順に確かめる",
    "署名 hook が設定されていれば、正規の宣言の文字列を渡して結果を確かめる",
    "最初に失敗した理由で止め、利用者に見せる文を付けて返す"
  ],
  "引数": {
    "manifest": "検証する宣言",
    "pack_dir": "成果物を置いたフォルダ",
    "expected_version": "期待する版（省略可能）",
    "signature": "署名の検証 hook（省略可能）"
  },
  "戻り値": { "PackVerifyResult": "検証の結果" },
  "補足": ["シンボリックリンクの成果物は通常のファイルではないため拒否する（pack の外を読ませない）"]
}
*/
[[nodiscard]] PackVerifyResult verify_model_pack(
    const ModelPackManifest& manifest,
    const std::string& pack_dir,
    const std::optional<std::string>& expected_version = std::nullopt,
    const SignatureVerifier& signature = {});

/*
{
  "責務": { "pack_verify_error_name": "検証の理由を、ログや診断に使う名前にする（#337）" },
  "引数": { "error": "理由" },
  "戻り値": { "string_view": "理由の名前（none・missing_artifact など）" }
}
*/
[[nodiscard]] std::string_view pack_verify_error_name(PackVerifyError error) noexcept;

}  // namespace kadoka::othello
