#pragma once

#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/input_contract.hpp"
#include "kadoka_othello/model_data.hpp"
#include "kadoka_othello/opening_book.hpp"
#include "kadoka_othello/promotion.hpp"
#include "simple_learning/artifact.hpp"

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

/*
{
  "責務": { "model_record_fingerprint": "ModelRecord の意味のある内容から fingerprint を作る（#446）" },
  "処理": [
    "盤面・手番・規則・合法手・判断結果（種類と手）・候補（手・型付きの value と Q・方策）を含める",
    "候補は手の位置で並べ替えてから含める（候補の書き出し順に依らないため）",
    "モデル・特徴量・入力契約・手の表現の fingerprint と識別名を含める",
    "診断（diagnostics）と format_version は含めない。診断は表示用で、判断の意味を変えないため",
    "game_id と ply は含める。同じ盤面でも局面の位置が違えば別の記録として扱うため"
  ],
  "引数": { "record": "fingerprint を計算する ModelRecord" },
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "判断結果・候補・fingerprint が契約を満たさない時（書き出しと同じ検査）" }
}
*/
[[nodiscard]] std::string model_record_fingerprint(const ModelRecord& record);

/*
{
  "責務": { "make_model_record_envelope": "ModelRecord から ArtifactEnvelope を作る。記録は Dataset の1行として扱う（#446）" },
  "処理": [
    "モデルの参照（identity の model_fingerprint が既知の時だけ、種類 Model）を先頭の親にする",
    "呼び出し側の親（記録を含む Dataset など）を続けて親に加える。重複した fingerprint は親の検査で拒否される",
    "code_fingerprint は identity の値、rules_identity は ruleset_identity_text の値を使う",
    "config_fingerprint は model_record_fingerprint の結果を使い、特徴量・入力契約・手の表現は model_record_fingerprint に含める",
    "board_size は記録の盤面の一辺を入れ、compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "record": "envelope を作る ModelRecord",
    "parents": "記録を含む成果物などの参照（モデル以外の親）"
  },
  "戻り値": { "ArtifactEnvelope": "ModelRecord の envelope" },
  "エラー": { "invalid_argument": "記録の検査・親の形式が不正な時" },
  "補足": ["モデルが未知（identity が空）の記録は、モデルの親を持たない envelope になる。参照を作らないことで、未知を既知として扱わない"]
}
*/
[[nodiscard]] ArtifactEnvelope make_model_record_envelope(
    const ModelRecord& record,
    const std::vector<ArtifactRef>& parents);

/*
{
  "責務": { "check_records_share_ruleset": "同じ Dataset に入れる ModelRecord が、全て同じ規則（勝敗規則と版）であることを確かめる（#389）" },
  "処理": [
    "先頭の記録の規則を基準にし、違う規則の記録が1つでもあれば拒否する",
    "規則の比べ方は ruleset_identity_text と同じ（種類と版の両方）"
  ],
  "引数": { "records": "確かめる記録の集合" },
  "エラー": { "invalid_argument": "規則の違う記録が混ざる時" },
  "補足": ["空の集合は拒否しない。規則を決める記録が無いことは、呼び出し側が判断する"]
}
*/
void check_records_share_ruleset(const std::vector<ModelRecord>& records);

/*
{
  "責務": { "check_record_input_contract": "ModelRecord が記録した入力契約・手の表現・盤面の大きさが、実行時の入力契約と一致することを確かめる（#406）" },
  "処理": [
    "記録の identity の input_contract と、実行時の契約の name が同じであること",
    "記録の identity の move_encoding と、実行時の契約の move_encoding が同じであること",
    "記録の盤面の一辺と、実行時の契約の board_size が同じであること",
    "違えば、どの項目が違うかを含めて拒否する（記録と実行の drift を黙って通さない）"
  ],
  "引数": {
    "record": "確かめる ModelRecord",
    "runtime": "実行時に読む入力契約（validate_input_contract で確かめる）"
  },
  "エラー": { "invalid_argument": "どれかの項目が違う時、または契約が不正な時" },
  "補足": ["入力の長さ（input_size）と視点は、記録に入らないため照合しない"]
}
*/
void check_record_input_contract(const ModelRecord& record, const InputContract& runtime);

/*
{
  "責務": { "make_opening_book_envelope": "定石の表から Book の ArtifactEnvelope を作る（#399）" },
  "処理": [
    "config_fingerprint は表の fingerprint（内容と規則から作られる）を使う",
    "rules_identity は表の規則、board_size は表の盤面の一辺を入れる",
    "親は呼び出し側が渡す（表を作った Dataset・対局記録など）。compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "book": "envelope を作る定石の表",
    "code_fingerprint": "表を作ったコードの fingerprint（空は不可）",
    "parents": "表の元になった成果物の参照"
  },
  "戻り値": { "ArtifactEnvelope": "Book の envelope" },
  "エラー": { "invalid_argument": "code_fingerprint・表の fingerprint・親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_opening_book_envelope(
    const opening::OpeningBook& book,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents);

/*
{
  "責務": { "training_run_fingerprint": "学習 run の意味のある内容（モデル・seed・件数・更新数・trainer の版・run の fingerprint）から fingerprint を作る（#399）" },
  "処理": [
    "run_id と run_fingerprint が空なら未設定として書く",
    "学習の結果に影響する項目だけを含める。作成日時などの表示用の項目は持たない"
  ],
  "引数": { "metadata": "学習 run の metadata" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string training_run_fingerprint(const simple_learning::ArtifactMetadata& metadata);

/*
{
  "責務": { "make_training_run_envelope": "学習 run の metadata から TrainingRun の ArtifactEnvelope を作る（#399）" },
  "処理": [
    "config_fingerprint は training_run_fingerprint の結果を使う",
    "board_size は simple_learning の盤面（10 のみ）、rules_identity は standard.v1 にする",
    "親は学習に使った Dataset などの参照。compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "metadata": "学習 run の metadata",
    "code_fingerprint": "学習に使ったコードの fingerprint（空は不可）",
    "parents": "学習に使った成果物の参照（Dataset など）"
  },
  "戻り値": { "ArtifactEnvelope": "TrainingRun の envelope" },
  "エラー": { "invalid_argument": "code_fingerprint・親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_training_run_envelope(
    const simple_learning::ArtifactMetadata& metadata,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents);

}  // namespace kadoka::othello
