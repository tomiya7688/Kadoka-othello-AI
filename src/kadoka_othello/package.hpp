#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/capability.hpp"

namespace kadoka::othello {

enum class AIPackageInterface {
    Native,
    DynamicLibrary,
    ExternalProcess,
    Python,
    Network,
};

/*
{
  "責務": { "ArtifactRef": "AI package が使う成果物への参照。パスと内容の fingerprint を組にする（#445）" },
  "フィールド": {
    "type": "成果物の種類。model・book・tree のいずれか",
    "path": "manifest の置かれたフォルダからの相対パス。絶対パスと .. は拒否する",
    "fingerprint": "成果物の内容の fingerprint。形式は artifact_fingerprint.hpp を参照"
  },
  "補足": ["読み込み時に内容の fingerprint を計算し、一致しなければ宣言を拒否する"]
}
*/
struct ArtifactRef {
    std::string type;
    std::string path;
    std::string fingerprint;
};

/*
{
  "責務": { "AIPackageManifest": "AI package の宣言を保持する。v1 は移行元、v2 は構造化された宣言（#445）" },
  "フィールド": {
    "schema_version": "manifest の版。schema_version を持たない旧形式は 1 として読む",
    "capability": "対応する盤面・規則・役割。v1 は移行して作り、v2 は manifest の capability から読む",
    "board_sizes": "互換のための盤面一覧。v2 では capability.supported_board_sizes と同じ",
    "transport": "persistent（既定）または legacy_oneshot",
    "artifacts": "v2 の成果物参照。内容の fingerprint を読み込みで検証する。v1 は空"
  },
  "補足": [
    "読み込みは parse_ai_manifest（厳密な JSON）で行い、不正な宣言は読み込みで拒否する",
    "v2 では未知のトップレベルキーを拒否する。v1 は互換のため未知のキーを無視する"
  ]
}
*/
struct AIPackageManifest {
    std::string id;
    std::string name;
    std::string version;
    std::size_t schema_version{1};
    std::size_t protocol_version{1};
    std::vector<std::size_t> board_sizes;
    CapabilityDescriptor capability;
    AIPackageInterface interface_type{AIPackageInterface::Native};
    std::string entry;
    std::string model;
    std::string metadata;
    std::vector<std::string> capabilities;

    // External/script runtime settings. Persistent stdin/stdout sessions are
    // the default; legacy_oneshot keeps the old temp-file compatibility path.
    std::string transport{"persistent"};
    std::string executable;
    std::size_t timeout_ms{5000};

    // v2 の成果物参照（#445）。読み込み時に内容を検証する
    std::vector<ArtifactRef> artifacts;

    std::string source_directory;
};

/*
{
  "責務": { "effective_manifest_identity": "宣言の既定値を適用した後の設定から、設定の同一性を表す fingerprint を作る（#445）" },
  "処理": [
    "id・版・protocol_version・interface・entry・model・transport・executable・timeout_ms を含める",
    "capability は盤面・規則・役割を並べ替えて含める",
    "artifacts は種類・パス・fingerprint を並べ替えて含める",
    "name・metadata・capabilities（自由形式）は含めない。動作を変えない表示用または拡張用の項目だから",
    "manifest の置かれたフォルダや絶対パスは含めない。同じ宣言を別の場所に置いても同じ値になる"
  ],
  "引数": { "manifest": "読み込み済みの宣言" },
  "戻り値": { "string": "fnv1a64 形式の fingerprint" }
}
*/
[[nodiscard]] std::string effective_manifest_identity(const AIPackageManifest& manifest);

/*
{
  "責務": { "load_ai_manifest": "manifest ファイルを読み、検証済みの宣言を返す（#445）" },
  "処理": [
    "ファイルを読み、parse_ai_manifest に渡す",
    "source_directory には manifest の置かれたフォルダを入れる"
  ],
  "引数": { "path": "manifest.json のパス" },
  "戻り値": { "AIPackageManifest": "検証済みの宣言" },
  "エラー": {
    "runtime_error": "ファイルを開けない時",
    "invalid_argument": "宣言が不正な時"
  }
}
*/
[[nodiscard]] AIPackageManifest load_ai_manifest(const std::string& path);

/*
{
  "責務": { "parse_ai_manifest": "manifest の JSON 文字列を厳密に読み、検証済みの宣言を返す（#445）" },
  "処理": [
    "厳密な JSON として読む。余分な文字・重複キーは拒否する",
    "schema_version が無ければ 1、1 と 2 だけを受け付ける",
    "v1 は board_sizes から標準規則・全役割の宣言へ移行する",
    "v2 は capability を読み、対応・選択可能・規則・役割を検証する",
    "共通項目（id・name・version・interface・transport・timeout_ms）を検証する"
  ],
  "引数": {
    "json": "manifest の JSON 文字列",
    "source_directory": "manifest の置かれたフォルダ"
  },
  "戻り値": { "AIPackageManifest": "検証済みの宣言" },
  "エラー": { "invalid_argument": "JSON・版・項目・値のどれかが不正な時" }
}
*/
[[nodiscard]] AIPackageManifest parse_ai_manifest(std::string_view json, const std::string& source_directory);

/*
{
  "責務": { "migrate_ai_manifest_v1_to_v2": "v1 の manifest を v2 の JSON 文字列へ移行する（#445）" },
  "処理": [
    "v1 として読み、版が 1 であることを確かめる",
    "移行規則: 標準規則だけ・全役割を許可・プレイヤー選択可能は対応盤面と同じ",
    "v2 の JSON として書き出す"
  ],
  "引数": { "v1_json": "v1 の manifest の JSON 文字列" },
  "戻り値": { "string": "v2 の manifest の JSON 文字列" },
  "エラー": { "invalid_argument": "v1 として不正な時、または版が 1 でない時" }
}
*/
[[nodiscard]] std::string migrate_ai_manifest_v1_to_v2(std::string_view v1_json);

[[nodiscard]] std::string package_interface_name(AIPackageInterface type);

}  // namespace kadoka::othello
