#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/capability.hpp"

namespace kadoka::othello {

// model pack の schema の識別名と版（#334）。版が違う宣言は読み込みで拒否する
inline constexpr std::string_view kModelPackSchemaId = "kadoka.model_pack";
inline constexpr std::uint32_t kModelPackSchemaVersion = 1;

// モデルの区分。Standard は同梱の軽量 AI、Advanced は外部から入れる重い AI（#334）
enum class ModelClass : std::uint8_t {
    Standard,
    Advanced,
};

// GPU の扱い。CpuOnly は GPU を使わず、GpuOptional は GPU があれば使う（CPU でも動く）（#339）
enum class GpuPolicy : std::uint8_t {
    CpuOnly,
    GpuOptional,
    GpuRecommended,
    GpuRequired,
};

/*
{
  "責務": { "ModelResourceRequirements": "モデルの実行資源の要求を表す。どの項目も省略可能で、省略は『要求なし』ではなく『未宣言』を表す（#334）" },
  "フィールド": {
    "ram_mb": "必要なメモリ（MB）。省略は未宣言",
    "vram_mb": "必要な VRAM（MB）。省略は未宣言",
    "gpu": "GPU の扱い。省略は未宣言",
    "threads": "必要なスレッド数の目安（1 以上）。省略は未宣言",
    "expected_move_ms": "1 手あたりの想定時間（ミリ秒）。省略は未宣言"
  },
  "補足": ["資源は CapabilityDescriptor（盤面・規則・役割）に混ぜない"]
}
*/
struct ModelResourceRequirements {
    std::optional<std::uint64_t> ram_mb;
    std::optional<std::uint64_t> vram_mb;
    std::optional<GpuPolicy> gpu;
    std::optional<std::uint32_t> threads;
    std::optional<std::uint32_t> expected_move_ms;
};

/*
{
  "責務": { "ModelPackArtifact": "model pack の成果物（重みファイルなど）の参照。内容は size と sha256 で検証する（#334・#337）" },
  "フィールド": {
    "path": "pack フォルダからの相対パス。絶対パス・『..』・バックスラッシュは拒否する",
    "size_bytes": "期待するバイト数",
    "sha256": "内容の sha256（sha256:<64桁の小文字 16 進数>）"
  }
}
*/
struct ModelPackArtifact {
    std::string path;
    std::uint64_t size_bytes{0};
    std::string sha256;
};

/*
{
  "責務": { "ModelPackManifest": "model pack の宣言（schema v1）。区分・対応・資源・成果物・出自を一つの宣言にまとめる（#334）" },
  "フィールド": {
    "id": "pack の id（小文字・数字・『.』『_』『-』）",
    "version": "pack の版（空でない文字列）",
    "model_class": "Standard または Advanced",
    "model_type": "モデルの種類（空でない文字列）",
    "capability": "対応する盤面・規則・役割（check_compatibility と同じ宣言）",
    "resources": "実行資源の要求。省略可能な項目は未宣言のまま残す",
    "artifacts": "成果物の一覧。Standard は空、Advanced は 1 件以上",
    "license": "ライセンス（空でない文字列）",
    "training_version": "学習の版（空でない文字列）",
    "strength_estimate": "強さの目安の説明（省略可能）。資源の区分とは別に表示する（#341）"
  },
  "補足": [
    "読み込みは parse_model_pack_manifest で行い、未知のキー・未知の版は拒否する",
    "serialize_model_pack_manifest の出力を読み直すと同じ宣言になる（round-trip）"
  ]
}
*/
struct ModelPackManifest {
    std::string id;
    std::string version;
    ModelClass model_class{ModelClass::Standard};
    std::string model_type;
    CapabilityDescriptor capability;
    ModelResourceRequirements resources;
    std::vector<ModelPackArtifact> artifacts;
    std::string license;
    std::string training_version;
    std::optional<std::string> strength_estimate;
};

/*
{
  "責務": { "parse_model_pack_manifest": "model pack の JSON を厳密に読み、検証済みの宣言を返す（#334）" },
  "処理": [
    "厳密な JSON として読む（parse_json_strict）。余分な文字・重複キーは拒否する",
    "schema_id と schema_version が一致しなければ拒否する（未知の版を含む）",
    "トップレベルと各オブジェクトの未知のキーを拒否する",
    "validate_model_pack_manifest で、区分・対応・資源・成果物の値を検証する"
  ],
  "引数": { "json": "model pack の JSON 文字列" },
  "戻り値": { "ModelPackManifest": "検証済みの宣言" },
  "エラー": { "invalid_argument": "JSON・版・キー・値のどれかが不正な時（理由の文を付ける）" }
}
*/
[[nodiscard]] ModelPackManifest parse_model_pack_manifest(std::string_view json);

/*
{
  "責務": { "serialize_model_pack_manifest": "宣言を、キーの順序が固定の正規の JSON 文字列にする（#334・#335）" },
  "処理": [
    "省略可能な項目は、値があるときだけ書く",
    "同じ宣言からは常に同じ文字列を作る（fingerprint の入力に使う）"
  ],
  "引数": { "manifest": "書き出す宣言（検証済みであること）" },
  "戻り値": { "string": "正規の JSON 文字列" }
}
*/
[[nodiscard]] std::string serialize_model_pack_manifest(const ModelPackManifest& manifest);

/*
{
  "責務": { "validate_model_pack_manifest": "宣言の値が schema v1 の規則を満たすかを検証する（#334）" },
  "処理": [
    "id・version・model_type・license・training_version が空でないことを確かめる",
    "盤面の一辺が偶数で 4 以上、選択可能な盤面が対応の部分集合であることを確かめる",
    "規則と役割の一覧が空でないことを確かめる",
    "Standard は成果物を持たず、Advanced は成果物を 1 件以上持つことを確かめる",
    "成果物のパスと sha256 の形式を確かめる",
    "資源の threads が 1 以上であることを確かめる"
  ],
  "引数": { "manifest": "検証する宣言" },
  "エラー": { "invalid_argument": "どこかの規則に違反した時（理由の文を付ける）" }
}
*/
void validate_model_pack_manifest(const ModelPackManifest& manifest);

/*
{
  "責務": { "is_valid_model_pack_path": "成果物のパスが pack フォルダの内側を指す相対パスかを判定する（#336）" },
  "処理": [
    "空・先頭の『/』・ドライブ名（『:』を含む）・バックスラッシュを拒否する",
    "『.』『..』の要素を含むパスを拒否する"
  ],
  "引数": { "path": "確かめるパス" },
  "戻り値": { "bool": "pack フォルダの内側の相対パスなら true" }
}
*/
[[nodiscard]] bool is_valid_model_pack_path(std::string_view path) noexcept;

/*
{
  "責務": { "is_valid_sha256_text": "『sha256:』付きの 64 桁の小文字 16 進数かを判定する（#337）" },
  "引数": { "text": "確かめる文字列" },
  "戻り値": { "bool": "形式が正しければ true" }
}
*/
[[nodiscard]] bool is_valid_sha256_text(std::string_view text) noexcept;

[[nodiscard]] std::string_view model_class_name(ModelClass model_class) noexcept;
[[nodiscard]] std::string_view gpu_policy_name(GpuPolicy policy) noexcept;
[[nodiscard]] std::string_view ai_role_name(AIRole role) noexcept;

/*
{
  "責務": { "build_capability_for_pack": "pack の宣言から、対局の要求と照らすための CapabilityDescriptor を作る（#335）" },
  "引数": { "manifest": "検証済みの宣言" },
  "戻り値": { "CapabilityDescriptor": "宣言の capability をそのまま返す（互換判定の入力）" }
}
*/
[[nodiscard]] CapabilityDescriptor build_capability_for_pack(const ModelPackManifest& manifest);

}  // namespace kadoka::othello
