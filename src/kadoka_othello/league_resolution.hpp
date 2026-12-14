#pragma once

#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_registry.hpp"
#include "kadoka_othello/league.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "resolve_league_references": "過去の対局記録の参加者と metrics の参照を、登録簿の成果物として解決する（#397・過去の結果から成果物を辿る）" },
  "処理": [
    "黒と白の参加者の fingerprint を登録簿で引く。空（未知）の参加者は解決しない",
    "metrics_ref があれば、その fingerprint を登録簿で引く",
    "登録が無い参照は、解決できないものとして報告する（黙って省かない）"
  ],
  "引数": {
    "registry": "成果物の登録簿",
    "record": "解決する対局記録（v2）"
  },
  "戻り値": { "vector<ArtifactEnvelope>": "解決できた成果物（黒・白・metrics の順、重複は1つ）" },
  "エラー": { "invalid_argument": "参照の fingerprint が登録されていない時（何が欠けたかを含む）" }
}
*/
[[nodiscard]] std::vector<ArtifactEnvelope> resolve_league_references(
    const ArtifactRegistry& registry,
    const LeagueGameRecord& record);

/*
{
  "責務": { "check_record_environment": "対局記録が参照する実行環境の fingerprint が、実際に使った環境と一致することを確かめる（#402・結果の参照）" },
  "処理": [
    "記録の execution_environment_fingerprint が空（未知）なら、一致の確認はできないので拒否する",
    "記録の値が、env から計算した fingerprint と一致しなければ拒否する"
  ],
  "引数": {
    "record": "確かめる対局記録（v2）",
    "env": "その対局を実行した環境"
  },
  "エラー": { "invalid_argument": "記録の環境が未知、または env と一致しない時" }
}
*/
void check_record_environment(const LeagueGameRecord& record, const ExecutionEnvironment& env);

}  // namespace kadoka::othello
