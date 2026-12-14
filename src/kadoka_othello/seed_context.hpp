#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>

namespace kadoka::othello {

// 乱数 stream の用途。同じ root seed でも用途が違えば独立な stream になる（#455）
inline constexpr std::string_view kSeedPurposeMoveSelection = "move_selection";
inline constexpr std::string_view kSeedPurposeRollout = "rollout";
inline constexpr std::string_view kSeedPurposeTieBreak = "tie_break";
inline constexpr std::string_view kSeedPurposeAugmentation = "augmentation";
inline constexpr std::string_view kSeedPurposeSampling = "sampling";
inline constexpr std::string_view kSeedPurposeSlimeMemoryAllocation = "slime_memory_allocation";
inline constexpr std::string_view kSeedPurposeRandomAI = "random_ai";
// 定石 adapter の weighted 選択（#326）。evaluator の乱数（#331）とは別の stream にする
inline constexpr std::string_view kSeedPurposeOpeningChoice = "opening_choice";
// 有段者型 AI の候補手の weighted 選択（#331）。対局・手ごとに 1 つの stream を使う
inline constexpr std::string_view kSeedPurposeCandidateChoice = "candidate_choice";
// simple learning の学習 run の用途（#314）。同じ root seed でも stream を共有しない
inline constexpr std::string_view kSeedPurposeParameterInit = "parameter_init";
inline constexpr std::string_view kSeedPurposeDatasetShuffle = "dataset_shuffle";
inline constexpr std::string_view kSeedPurposeMinibatchSampling = "minibatch_sampling";

// 現在の導出規則の版。v1 の値を変えたら版を上げる
inline constexpr std::uint32_t kSeedDerivationVersion = 1;

/*
{
  "責務": { "SeedContext": "乱数 stream の identity を表す。root seed と、対局・手・部品・用途の組で stream を一意に決める（#455）" },
  "フィールド": {
    "root_seed": "利用者が与える根の seed",
    "game_id": "対局の識別子。対局に依らない用途では空文字",
    "ply": "手数（0 始まり）",
    "component_id": "乱数を使う部品の識別子（例: package ID）。空は不可",
    "candidate_index": "候補手の番号（候補単位の stream の時だけ指定）",
    "worker_index": "並列 worker の番号（診断用。決定論モードでは指定しない）",
    "purpose": "用途。kSeedPurpose* のいずれか。空は不可",
    "derivation_version": "導出規則の版。v1 だけ受け付ける"
  },
  "補足": [
    "候補順序は呼び出し側が CandidateOrderPolicy::MovePositionAscendingV1 に従って決める",
    "詳細な規則は doc/seed-context.md を参照"
  ]
}
*/
struct SeedContext {
    std::uint64_t root_seed{0};
    std::string game_id;
    std::uint64_t ply{0};
    std::string component_id;
    std::optional<std::uint64_t> candidate_index;
    std::optional<std::uint64_t> worker_index;
    std::string purpose;
    std::uint32_t derivation_version{kSeedDerivationVersion};
};

// 候補手の並び順の規約。候補は手の位置（行優先の盤面 index）の昇順に並べる
enum class CandidateOrderPolicy : std::uint8_t {
    MovePositionAscendingV1,
};

/*
{
  "責務": { "serialize_seed_context": "SeedContext を導出用の正準な文字列へ変換する。artifact や replay の metadata にもそのまま残せる（#455）" },
  "引数": { "context": "変換する文脈。purpose と component_id は空であってはならない" },
  "戻り値": "kadoka.seed.v1| で始まる書式の文字列",
  "副作用": "なし",
  "エラー": "purpose または component_id が空、derivation_version が v1 でない場合は std::invalid_argument",
  "補足": [
    "文字列は長さ付きで書くため、game_id などに区切り文字を含んでも曖昧にならない",
    "書式は版を変えない限り変更しない"
  ]
}
*/
std::string serialize_seed_context(const SeedContext& context);

/*
{
  "責務": { "derive_seed": "SeedContext から 64 bit の seed を導出する。同じ文脈なら常に同じ値になる（#455）" },
  "引数": { "context": "導出の元になる文脈" },
  "戻り値": "導出した seed。0 にはならない（0 は 1 に置き換える）",
  "副作用": "なし",
  "エラー": "serialize_seed_context と同じ条件で std::invalid_argument",
  "補足": [
    "導出は serialize_seed_context の文字列の FNV-1a 64 bit に、SplitMix64 の仕上げ関数を通した値",
    "golden vector は src/tests/seed_context_tests.cpp で固定する"
  ]
}
*/
std::uint64_t derive_seed(const SeedContext& context);

/*
{
  "責務": { "make_seed_rng": "SeedContext から導出した seed で乱数生成器を作る（#455）" },
  "引数": { "context": "stream の identity になる文脈" },
  "戻り値": "その stream 専用の std::mt19937_64",
  "副作用": "なし",
  "エラー": "derive_seed と同じ条件で std::invalid_argument",
  "補足": ["呼び出しごとに新しい生成器を作るため、同じ文脈なら同じ乱数列になる"]
}
*/
std::mt19937_64 make_seed_rng(const SeedContext& context);

/*
{
  "責務": { "seed_replay_json": "成果物に残す再現用の記録を、1行の JSON にする（#455・artifact/replay metadata）" },
  "処理": [
    "SeedContext の全項目と、その文脈から導いた seed（derived_seed）を書く",
    "seed は桁落ちを避けるため文字列で書く。空の任意項目は null にする"
  ],
  "引数": { "context": "再現に使った文脈" },
  "戻り値": { "string": "1行の JSON オブジェクト" },
  "エラー": { "invalid_argument": "文脈が検査を通らない時（serialize_seed_context と同じ）" }
}
*/
[[nodiscard]] std::string seed_replay_json(const SeedContext& context);

/*
{
  "責務": { "parse_seed_replay_json": "seed_replay_json の記録を読み、文脈から seed を導き直して一致を確かめる（#455）" },
  "処理": [
    "書式が正しいことを確かめ、文脈の項目を取り出す",
    "取り出した文脈から derive_seed を計算し直し、記録された derived_seed と一致しなければ拒否する"
  ],
  "引数": { "text": "seed_replay_json が書いた JSON 文字列" },
  "戻り値": { "SeedContext": "検査を通った文脈。この文脈で同じ乱数の流れが再現できる" },
  "エラー": { "invalid_argument": "書式の違い、項目の欠落、または記録された seed が一致しない時（改ざんを含む）" }
}
*/
[[nodiscard]] SeedContext parse_seed_replay_json(std::string_view text);

/*
{
  "責務": { "worker_independent_context": "ワーカーの割り当てに依らない決定的な実行のため、文脈からワーカーの番号を外す（#455）" },
  "処理": [
    "worker_index を空にした文脈を返す。他の項目は変えない",
    "同じ対局・構成要素・候補の文脈は、どのワーカーで走らせても同じ seed になる"
  ],
  "引数": { "context": "元の文脈" },
  "戻り値": { "SeedContext": "ワーカーの番号を外した文脈" }
}
*/
[[nodiscard]] SeedContext worker_independent_context(const SeedContext& context);

/*
{
  "責務": { "candidate_order_name": "候補順序の規約を書式用の名前へ変換する（#455）" },
  "引数": { "policy": "候補順序の規約" },
  "戻り値": "規約の名前（例: move_position_ascending:v1）",
  "副作用": "なし",
  "補足": ["artifact の metadata に記録するための名前"]
}
*/
std::string_view candidate_order_name(CandidateOrderPolicy policy) noexcept;

}  // namespace kadoka::othello
