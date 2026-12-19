#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "simple_learning/mlp10.hpp"

namespace kadoka::othello::simple_learning {

// network.json の weights の参照先（canonical tensor order の little-endian f32）
inline constexpr std::string_view kWeightsFileName = "weights.f32";
// 必須の JSON ファイル名（manifest.json 以外。manifest が各ファイルの sha256 を持つ）
inline constexpr std::string_view kModelFileName = "model.json";
inline constexpr std::string_view kMetadataFileName = "metadata.json";
inline constexpr std::string_view kInputContractFileName = "input_contract.json";
inline constexpr std::string_view kNetworkFileName = "network.json";
inline constexpr std::string_view kManifestFileName = "manifest.json";
// artifact の上限サイズ（1 MiB 未満）
inline constexpr std::size_t kArtifactSizeLimitBytes = 1024 * 1024;

/*
{
  "責務": { "ArtifactMetadata": "モデルの識別名と学習の記録（seed・件数・更新数・学習 run の識別子）を保持する（#313・#314）" },
  "フィールド": {
    "model_id": "モデルの識別名（空は不可）",
    "init_seed": "重みの初期化に使った seed",
    "training_seed": "学習の shuffle に使った seed（学習していなければ 0）",
    "training_examples": "学習に使った例の数",
    "training_updates": "重みを更新した回数",
    "trainer_version": "学習 run を作った trainer の版（空なら学習 run から作っていない・#313 の artifact）",
    "run_id": "学習 run の短い識別子（run fingerprint の先頭 16 桁）。空なら未設定",
    "run_fingerprint": "学習 run の fingerprint（sha256:<64桁>）。空なら未設定"
  },
  "補足": "trainer_version・run_id・run_fingerprint は 3 つとも設定するか、3 つとも空にする。空の時は metadata.json に書かない（#313 の形式と同じ）"
}
*/
struct ArtifactMetadata {
    std::string model_id;
    std::uint64_t init_seed{0};
    std::uint64_t training_seed{0};
    std::size_t training_examples{0};
    std::size_t training_updates{0};
    std::string trainer_version;
    std::string run_id;
    std::string run_fingerprint;
};

/*
{
  "責務": { "LoadedArtifact": "読み込み検査を通った artifact の重みと metadata を保持する（#313）" },
  "フィールド": {
    "network": "検査済みの重み",
    "metadata": "metadata.json の内容",
    "weights_sha256": "weights.f32 の sha256（sha256:<64桁>）"
  }
}
*/
struct LoadedArtifact {
    Network network;
    ArtifactMetadata metadata;
    std::string weights_sha256;
};

/*
{
  "責務": { "save_artifact": "重みと metadata を artifact ディレクトリへ書き出す（#313）" },
  "処理": [
    "重みの形・有限性と model_id を検査する",
    "weights.f32 を canonical tensor order の little-endian f32 で書く",
    "network.json・input_contract.json・model.json・metadata.json を書き、最後に各ファイルの sha256 を持つ manifest.json を書く",
    "manifest.json が既にあれば上書きせず拒否する"
  ],
  "引数": {
    "directory": "書き出し先のディレクトリ（無ければ作る）",
    "network": "書き出す重み",
    "metadata": "書き出す metadata"
  },
  "副作用": "ディレクトリとファイルを作る",
  "エラー": {
    "invalid_argument": "形・有限性・model_id が不正な時",
    "runtime_error": "既存の artifact がある時、またはファイルを書けない時"
  },
  "補足": "manifest を最後に書くため、manifest があれば全ファイルが揃っている"
}
*/
void save_artifact(
    const std::string& directory,
    const Network& network,
    const ArtifactMetadata& metadata);

/*
{
  "責務": { "load_artifact": "artifact ディレクトリを厳密に読み、全ての互換性と整合性を検査してから重みを返す（#313）" },
  "処理": [
    "manifest の各ファイルについて、サイズと sha256 が一致することを確かめる",
    "engine・architecture id・盤面の一辺・入力契約・MoveEncoding の版・tensor order・形を検査する",
    "weights.f32 は要素数と一致する長さであることを確かめ、NaN と Inf を拒否する"
  ],
  "引数": { "directory": "読み込むディレクトリ" },
  "戻り値": { "LoadedArtifact": "検査を通った重みと metadata" },
  "エラー": {
    "runtime_error": "ファイルの欠落・切り詰め・余分なバイト・sha256 の不一致・書式や互換性の不一致・NaN/Inf がある時"
  },
  "副作用": "ディレクトリ内のファイルを読むだけで、書き換えない"
}
*/
[[nodiscard]] LoadedArtifact load_artifact(const std::string& directory);

/*
{
  "責務": { "artifact_namespace_dir": "artifact の人が読める保存先を作る。盤面サイズと run の fingerprint を含む（#316）" },
  "処理": [
    "盤面サイズが 10 でなければ拒否する（8x8 などの artifact を 10x10 の名前空間に置かない）",
    "run_fingerprint が sha256:<64桁> の形でなければ拒否する",
    "<root>/othello/standard/<N>x<N>/simple_learning/<run_id> の形にする（run_id は fingerprint の先頭 16 桁）"
  ],
  "引数": {
    "root": "保存先の根",
    "board_size": "盤面の一辺",
    "run_fingerprint": "学習 run の fingerprint（sha256:<64桁>）"
  },
  "戻り値": { "string": "保存先のディレクトリのパス" },
  "エラー": { "invalid_argument": "盤面サイズが 10 でない時、または fingerprint の形が不正な時" },
  "補足": "パスは人が読むための名前。同一性は load_artifact と fingerprint で判定し、パスだけでは判定しない（#316）"
}
*/
[[nodiscard]] std::string artifact_namespace_dir(
    const std::string& root,
    std::size_t board_size,
    const std::string& run_fingerprint);

/*
{
  "責務": { "promotion_identity_key": "昇格（Champion）の識別子を、系統・盤面サイズ・fingerprint から作る。名前の別名では区別しない（#316）" },
  "処理": [
    "盤面サイズが 10 でなければ拒否する（10x10 の昇格に 8x8 の評価を混ぜない）",
    "system（系統の名前。空は不可）・盤面・fingerprint を連結した固定の書式の文字列にする",
    "fingerprint は sha256:<64桁> の形だけを受け付ける"
  ],
  "引数": {
    "system": "系統の名前（例: simple_learning・evaluate_learning）",
    "board_size": "盤面の一辺",
    "fingerprint": "昇格する model の fingerprint"
  },
  "戻り値": { "string": "<system>/othello/standard/10x10/<fingerprint>" },
  "エラー": { "invalid_argument": "系統が空、盤面が 10 でない、または fingerprint の形が不正な時" },
  "補足": "同じ fingerprint でも系統が違えば別の識別子になる。別名（alias）の文字列は比較に使わない"
}
*/
[[nodiscard]] std::string promotion_identity_key(
    std::string_view system,
    std::size_t board_size,
    const std::string& fingerprint);

}  // namespace kadoka::othello::simple_learning
