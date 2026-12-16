#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/time_control.hpp"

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
    // 子プロセスの寿命（#452）。process_per_match（既定）か reusable_with_reset（protocol v2 だけ）
    std::string session_mode{"process_per_match"};

    // 対局の時間制御の希望（任意項目 time_control）。空なら無制限。CLI の指定があればそちらが優先される
    std::optional<TimeControl> time_control;

    // v2 の成果物参照（#445・#457）。共有の ArtifactRef を使う。locator が manifest からの相対パス、読み込み時に内容を検証する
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

/*
{
  "責務": { "migrate_v1_capability": "v1 の board_sizes から v2 の宣言を作る（#445 の移行規則・#153 の許可一覧）" },
  "処理": [
    "対応盤面は board_sizes と同じにする",
    "選択可能盤面は board_sizes と同じにし、ただし許可一覧に無い AI からは 10x10 を外す",
    "対応規則は標準規則だけにする",
    "役割は全役割を許可する（v1 には役割の宣言が無いため）"
  ],
  "引数": {
    "ai_id": "AI package の id（許可一覧の判定に使う）",
    "board_sizes": "v1 の盤面一覧"
  },
  "戻り値": { "CapabilityDescriptor": "移行後の宣言" }
}
*/
[[nodiscard]] CapabilityDescriptor migrate_v1_capability(
    std::string_view ai_id,
    const std::vector<std::size_t>& board_sizes);

/*
{
  "責務": { "check_ai_admission": "manifest の AI が対局の要求で使えるかを、製品上の許可一覧も含めて確かめる（#311）" },
  "引数": {
    "manifest": "検証済みの宣言",
    "request": "対局の要求"
  },
  "戻り値": { "CapabilityCheck": "判定結果と理由" },
  "補足": ["読み込みの前に呼ぶ。AI の実体・モデル・外部プロセスは作らない"]
}
*/
[[nodiscard]] CapabilityCheck check_ai_admission(const AIPackageManifest& manifest, const MatchRequest& request);

/*
{
  "責務": { "require_ai_admission": "対局の要求で AI が使えなければ、機械可読な理由を含めて拒否する（#311）" },
  "引数": {
    "manifest": "検証済みの宣言",
    "request": "対局の要求"
  },
  "副作用": "なし",
  "エラー": { "invalid_argument": "拒否された時。メッセージは reject=<理由> ai=<id> board_size=<n> role=<役割> の形" }
}
*/
void require_ai_admission(const AIPackageManifest& manifest, const MatchRequest& request);

}  // namespace kadoka::othello
