#pragma once

#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/promotion.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "ruleset_identity_text": "規則の同一性を型付きの値から canonical な文字列にする（#457）" },
  "処理": [
    "勝敗規則の名前と規則の版を、<規則>.v<版> の形で書く",
    "envelope の rules_identity はこの文字列を使う"
  ],
  "引数": { "rules": "規則の同一性" },
  "戻り値": { "string": "例: standard.v1" }
}
*/
[[nodiscard]] std::string ruleset_identity_text(const RulesetIdentity& rules);

/*
{
  "責務": { "dataset_provenance_fingerprint": "Dataset の意味のある来歴から fingerprint を作る（#457）" },
  "処理": [
    "元データ・盤面・生成モデル・相手モデル・親データセット・検索設定・再ラベル履歴を含める",
    "対局 ID は並びに依らないように並べ替えてから含める",
    "created_at と license は metadata なので含めない"
  ],
  "引数": { "provenance": "Dataset の来歴" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string dataset_provenance_fingerprint(const DatasetProvenance& provenance);

/*
{
  "責務": { "make_dataset_envelope": "Dataset の来歴から ArtifactEnvelope を作る（#457）" },
  "処理": [
    "親は呼び出し側が fingerprint つきの ArtifactRef で渡す（DatasetProvenance は親の fingerprint を持たない）",
    "来歴の意味のある内容を config_fingerprint にまとめる",
    "board_size と rules_identity を入れ、compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "provenance": "Dataset の来歴",
    "code_fingerprint": "生成に使ったコードの fingerprint",
    "rules": "規則の同一性",
    "parents": "親となる成果物の参照（種類と fingerprint つき）"
  },
  "戻り値": { "ArtifactEnvelope": "Dataset の envelope" },
  "エラー": { "invalid_argument": "code_fingerprint または親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_dataset_envelope(
    const DatasetProvenance& provenance,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents);

/*
{
  "責務": { "promotion_decision_fingerprint": "昇格判定の根拠から fingerprint を作る（#457）" },
  "処理": [
    "判定の ID・昇格の結果・理由（順序つき）・評価の ID と盤面ごとの指標を含める",
    "対局 ID は並べ替えてから含める",
    "指標の数は、欠けた値（未計測）と 0 を区別して書く"
  ],
  "引数": { "decision": "昇格判定" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string promotion_decision_fingerprint(const PromotionDecision& decision);

/*
{
  "責務": { "make_promotion_decision_envelope": "昇格判定から PromotionDecision の ArtifactEnvelope を作る（#457）" },
  "処理": [
    "親は評価したモデルの参照（種類は Model）だけを受け付ける",
    "判定の根拠を config_fingerprint にまとめ、盤面に依らないので board_size は空にする",
    "compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "decision": "昇格判定",
    "code_fingerprint": "判定に使ったコードの fingerprint",
    "rules": "規則の同一性",
    "parents": "評価したモデルの参照（候補・チャンピオン）"
  },
  "戻り値": { "ArtifactEnvelope": "PromotionDecision の envelope" },
  "エラー": { "invalid_argument": "形式が不正、または親が Model でない時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_promotion_decision_envelope(
    const PromotionDecision& decision,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents);

}  // namespace kadoka::othello
