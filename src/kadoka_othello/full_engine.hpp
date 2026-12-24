#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/package.hpp"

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

/*
{
  "責務": { "serialize_full_engine_manifest": "フルエンジンの宣言を canonical な JSON 文字列にする（#109）" },
  "処理": [
    "キーは固定の順に書く。規則は <名前>.v<版> の文字列、盤面は数値を、並べ替えて重複を除いて書く",
    "config_fingerprint が空なら null と書く",
    "fingerprint の項目に full_engine_fingerprint の結果を書く。読み込み時に照合する",
    "空の必須項目や形式が違う fingerprint は書く前に拒否する（full_engine_fingerprint の検査を通す）"
  ],
  "引数": { "spec": "フルエンジンの内容" },
  "戻り値": { "string": "改行なしの JSON 文字列。parse_full_engine_manifest で同じ内容に戻せる" },
  "エラー": { "invalid_argument": "必須の項目が空、または形式が違う時" }
}
*/
[[nodiscard]] std::string serialize_full_engine_manifest(const FullEngineSpec& spec);

/*
{
  "責務": { "parse_full_engine_manifest": "フルエンジンの宣言の JSON を厳密に読み、検証済みの内容を返す（#109）" },
  "処理": [
    "parse_json_strict で読み、未知のキーと欠けたキーを拒否する",
    "schema が kadoka.full_engine_manifest・schema_version が 1 でなければ拒否する",
    "規則の文字列と盤面の数値を読み、full_engine_fingerprint で検査する",
    "fingerprint の項目が計算結果と違えば拒否する（書き換えられた宣言を通さないため）"
  ],
  "引数": { "json": "宣言の JSON 文字列" },
  "戻り値": { "FullEngineSpec": "検証済みの内容" },
  "エラー": { "invalid_argument": "JSON が不正、項目が欠けた・余分、規則の文字列が不正、または fingerprint が一致しない時" }
}
*/
[[nodiscard]] FullEngineSpec parse_full_engine_manifest(std::string_view json);

/*
{
  "責務": { "require_full_engine_package": "フルエンジンが元にする AI パッケージと整合することを確かめる（#109）" },
  "処理": [
    "パッケージの effective_manifest_identity が spec.package_fingerprint と一致することを確かめる",
    "フルエンジンの盤面の大きさが、すべてパッケージの board_sizes に含まれることを確かめる"
  ],
  "引数": {
    "spec": "フルエンジンの内容",
    "package": "読み込み済みの AI パッケージの宣言"
  },
  "戻り値": { "void": "整合する時は何もしない" },
  "エラー": { "invalid_argument": "fingerprint が一致しない、または盤面の大きさをパッケージが対応しない時" }
}
*/
void require_full_engine_package(const FullEngineSpec& spec, const AIPackageManifest& package);

}  // namespace kadoka::othello
