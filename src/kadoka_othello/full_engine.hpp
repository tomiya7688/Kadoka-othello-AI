#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/core_state.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "FullEngineSpec": "フルエンジン（対局で使う完成した AI）の同一性を決める情報（#399・Engine adapter）" },
  "フィールド": {
    "engine_id": "エンジンの識別名。空は不可",
    "engine_version": "エンジンの版。空は不可",
    "package_fingerprint": "元になる AI パッケージの fingerprint（fnv1a64:<16桁>）。空は不可",
    "config_fingerprint": "エンジンの設定の fingerprint。空なら設定なし",
    "variants": "対応する勝敗規則。1 つ以上。並べ替えても同じ",
    "board_sizes": "対応する盤面の大きさ。1 つ以上。並べ替えても同じ"
  }
}
*/
struct FullEngineSpec {
    std::string engine_id;
    std::string engine_version;
    std::string package_fingerprint;
    std::string config_fingerprint;
    std::vector<RulesetIdentity> variants;
    std::vector<std::size_t> board_sizes;
};

/*
{
  "責務": { "full_engine_fingerprint": "フルエンジンの内容から fingerprint を作る（#399）" },
  "処理": [
    "識別名・版・パッケージ・設定の fingerprint を含める",
    "規則と盤面の大きさは並べ替えてから含める（対応の並びに意味がないため）",
    "必須の項目が空、または fingerprint の形式が違う時は拒否する"
  ],
  "引数": { "spec": "フルエンジンの内容" },
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "必須の項目が空、対応が空、または fingerprint の形式が違う時" }
}
*/
[[nodiscard]] std::string full_engine_fingerprint(const FullEngineSpec& spec);

/*
{
  "責務": { "make_full_engine_envelope": "フルエンジンの envelope を作る。親には元の AI パッケージを必ず含める（#399）" },
  "処理": [
    "親（parents）に package_fingerprint と同じ fingerprint の AI パッケージの参照が無ければ拒否する",
    "config_fingerprint は full_engine_fingerprint の結果。規則は対応する規則の一覧（並べ替え済み）、盤面は 1 つの時だけその大きさ"
  ],
  "引数": {
    "spec": "フルエンジンの内容",
    "code_fingerprint": "エンジンを組み立てたコードの fingerprint（空は不可）",
    "parents": "元の AI パッケージなどの参照"
  },
  "戻り値": { "ArtifactEnvelope": "FullEngine の envelope" },
  "エラー": { "invalid_argument": "パッケージの参照が無い、または形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_full_engine_envelope(
    const FullEngineSpec& spec,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents);

}  // namespace kadoka::othello
