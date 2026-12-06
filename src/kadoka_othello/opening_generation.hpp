#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace kadoka::othello::opening_generation {

// generation manifest の書式の識別子（#290）
inline constexpr const char* kGenerationManifestFormat = "kadoka.generation_manifest.v1";

/*
{
  "責務": { "StageKind": "特定定石の 1 世代の段階の種類。固定の順序で並ぶ（#290）" },
  "処理": [
    "collect → aggregate → mine → relabel → worst_reply_audit → propose → train（任意）→ build_bundle → benchmark → gate → promote（任意）"
  ]
}
*/
enum class StageKind : std::uint8_t {
    Collect,
    Aggregate,
    Mine,
    Relabel,
    WorstReplyAudit,
    Propose,
    Train,
    BuildBundle,
    Benchmark,
    Gate,
    Promote,
};

/*
{
  "責務": { "StageState": "段階の状態。resume は succeeded を再実行しない（#290）" },
  "処理": [
    "pending は未実行、running は実行中",
    "succeeded は成果物が確定した状態、failed は例外や検査の失敗",
    "blocked は前段の失敗やゲートの不合格で実行されなかった状態、skipped は任意段の省略（dry-run など）"
  ]
}
*/
enum class StageState : std::uint8_t {
    Pending,
    Running,
    Succeeded,
    Failed,
    Blocked,
    Skipped,
};

/*
{
  "責務": { "stage_kind_name": "StageKind を書式用の snake_case 文字列にする（#290）" },
  "引数": { "kind": "段階の種類" },
  "戻り値": { "string": "段階の名前" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string stage_kind_name(StageKind kind);

/*
{
  "責務": { "stage_state_name": "StageState を書式用の文字列にする（#290）" },
  "引数": { "state": "状態" },
  "戻り値": { "string": "pending・running・succeeded・failed・blocked・skipped のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string stage_state_name(StageState state);

/*
{
  "責務": { "StageOutput": "段階の実行結果。成果物の checksum と、ゲート・seed の判定を保持する（#290）" },
  "フィールド": {
    "artifact_checksum": "成果物の checksum（次段の入力になる）",
    "summary": "人が読む要約",
    "frontier_count": "mine の段階が数えた frontier 局面の数（0 も正常な結果）",
    "promotable": "gate の段階の判定。true の時だけ promote へ進める",
    "seed_checksum": "build_bundle の段階が持つ seed の checksum（config の seed と一致する必要がある）"
  }
}
*/
struct StageOutput {
    std::string artifact_checksum;
    std::string summary;
    std::size_t frontier_count{0};
    bool promotable{false};
    std::string seed_checksum;
};

/*
{
  "責務": { "StageInput": "段階の実行に渡す入力。前段の成果物と設定の参照だけを持つ（#290）" },
  "フィールド": {
    "stage_id": "この段階の識別子（hash）",
    "input_checksums": "前段の成果物の checksum の一覧（collect は空）",
    "config_hash": "世代の設定の hash",
    "code_version": "コードの版"
  }
}
*/
struct StageInput {
    std::string stage_id;
    std::vector<std::string> input_checksums;
    std::string config_hash;
    std::string code_version;
};

/*
{
  "責務": { "StageExecutor": "段階の実際の処理。例外を投げたら failed になる（#290）" },
  "引数": { "input": "段階の入力" },
  "戻り値": { "StageOutput": "成果物" }
}
*/
using StageExecutor = std::function<StageOutput(const StageInput& input)>;

/*
{
  "責務": { "StagePlan": "世代の計画の 1 段階。任意段かどうかと実行関数を持つ（#290）" },
  "フィールド": {
    "kind": "段階の種類",
    "optional": "任意段なら true（train・promote）。省略しても後段が成り立つ時だけ true にする",
    "run": "実行関数"
  }
}
*/
struct StagePlan {
    StageKind kind{StageKind::Collect};
    bool optional{false};
    StageExecutor run;
};

/*
{
  "責務": { "StageRecord": "段階の 1 回の実行の記録。resume と監査に使う（#290）" },
  "フィールド": {
    "stage_id": "段階の識別子",
    "kind": "段階の種類",
    "state": "最終状態",
    "reused": "成功済みの成果物を再利用したか",
    "output_checksum": "成果物の checksum（成功時）",
    "failure": "失敗・blocked・skipped の理由",
    "summary": "実行結果の要約"
  }
}
*/
struct StageRecord {
    std::string stage_id;
    StageKind kind{StageKind::Collect};
    StageState state{StageState::Pending};
    bool reused{false};
    std::string output_checksum;
    std::string failure;
    std::string summary;
};

/*
{
  "責務": { "ArtifactStore": "成功した段階の成果物を stage_id で保持する。resume の根拠になる（#290）" },
  "フィールド": {
    "succeeded": "stage_id から成功時の出力（checksum と要約）への対応"
  },
  "補足": ["同じ stage_id の成功が残っていれば、再実行せず再利用する（二重登録・二重 proposal の防止）"]
}
*/
struct ArtifactStore {
    std::map<std::string, StageOutput> succeeded;
};

/*
{
  "責務": { "GenerationRun": "1 回の実行の結果（段階の記録・champion の変更の有無・判定）を保持する（#290）" },
  "フィールド": {
    "generation_id": "世代の識別子（段階の識別子を並べた hash）",
    "records": "段階ごとの記録（計画の順）",
    "champion_changed": "promote が成功して champion の pointer を変えたか",
    "decision": "accepted・rejected・dry_run・failed のいずれか",
    "frontier_count": "mine が数えた frontier 局面の数",
    "coverage": "frontier の網羅の状態。0 件の時は unverified（完全とは判定しない）"
  }
}
*/
struct GenerationRun {
    std::string generation_id;
    std::vector<StageRecord> records;
    bool champion_changed{false};
    std::string decision;
    std::size_t frontier_count{0};
    std::string coverage;
};

/*
{
  "責務": { "stage_id_of": "段階の識別子を、種類・入力の checksum・設定の hash・コードの版から作る（#290）" },
  "処理": ["固定の書式の文字列を sha256 で hash にする。同じ入力なら同じ値になる"],
  "引数": { "kind": "段階の種類", "input_checksums": "入力の checksum", "config_hash": "設定の hash", "code_version": "コードの版" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string stage_id_of(StageKind kind, const std::vector<std::string>& input_checksums,
                                      const std::string& config_hash, const std::string& code_version);

/*
{
  "責務": { "run_generation": "世代の計画を順に実行する。成功済みは再利用し、失敗・ゲート不合格の後は昇格しない（#290）" },
  "処理": [
    "計画の順に段階を見る。前段が failed・blocked なら以降は blocked にする",
    "stage_id を入力から作り、store に成功済みがあれば実行せず再利用する",
    "mine が 0 件でも audit は実行する。coverage は unverified にして完全とは扱わない",
    "build_bundle の seed が config の seed と違えば failed（seed_route_changed）にする",
    "promote は、直前の gate が promotable の時だけ実行する。gate が無ければ blocked（gate_missing）、不合格なら blocked（gate_rejected）",
    "dry_run の時は promote を skipped にし、decision を dry_run にする"
  ],
  "引数": { "plan": "段階の計画", "store": "成果物の保存先（再実行時に同じ store を渡す）", "config_hash": "設定の hash", "code_version": "コードの版", "seed_checksum": "config の seed の checksum", "dry_run": "true なら promote しない" },
  "戻り値": { "GenerationRun": "実行の結果" },
  "副作用": "store に成功した段階の出力を追加する。champion の pointer は promote の executor だけが変える",
  "エラー": { "std::invalid_argument": "計画が空、または promote が最後でない時" }
}
*/
[[nodiscard]] GenerationRun run_generation(const std::vector<StagePlan>& plan, ArtifactStore& store,
                                           const std::string& config_hash, const std::string& code_version,
                                           const std::string& seed_checksum, bool dry_run);

/*
{
  "責務": { "generation_run_to_json": "実行の結果を kadoka.generation_manifest.v1 の JSON にする（#290）" },
  "引数": { "run": "実行の結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string generation_run_to_json(const GenerationRun& run);

}  // namespace kadoka::othello::opening_generation
