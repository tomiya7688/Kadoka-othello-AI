#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/input_contract.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/metric_registry.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/relabel.hpp"
#include "simple_learning/mlp10.hpp"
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
  "責務": { "model_record_positions": "ModelRecord の局面を、位置の同一性（規則・盤面の大きさ・手番・盤面）として取り出す（#458・Dataset の dedup の入力）" },
  "処理": ["記録の規則・盤面の大きさ・手番・盤面から PositionIdentity を作る（盤面の検査を含む）"],
  "引数": { "records": "局面の記録の並び" },
  "戻り値": { "vector<PositionIdentity>": "記録と同じ順の局面の同一性" },
  "エラー": { "invalid_argument": "盤面の大きさが合わない記録がある時" }
}
*/
[[nodiscard]] std::vector<PositionIdentity> model_record_positions(const std::vector<ModelRecord>& records);
/*
{
  "責務": { "make_model_pack_envelope": "検証済みのモデルパックの宣言から ModelPack の envelope を作る（#397・同じ原則を適用）" },
  "処理": [
    "validate_model_pack_manifest で宣言を確かめ、正規の文字列（serialize_model_pack_manifest）から fingerprint を作る",
    "規則は対応する勝敗規則の一覧（並べ替え済み）、盤面は対応する大きさが 1 つの時だけ書く",
    "親は呼び出し側が渡す（パックに入るモデルなどの参照）"
  ],
  "引数": {
    "manifest": "モデルパックの宣言",
    "code_fingerprint": "パックを作ったコードの fingerprint（空は不可）",
    "parents": "パックに入る成果物の参照"
  },
  "戻り値": { "ArtifactEnvelope": "ModelPack の envelope" },
  "エラー": { "invalid_argument": "宣言が不正、または code_fingerprint・親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_model_pack_envelope(
    const ModelPackManifest& manifest,
    const std::string& code_fingerprint,
    const std::vector<ArtifactRef>& parents);


/*
{
  "責務": { "dedupe_model_records": "対称変換で同じになる局面の記録を、最初の1つだけ残す（#458・Dataset の dedup adapter）" },
  "処理": [
    "model_record_positions で局面の同一性を作り、canonical_first_occurrence で代表を求める",
    "代表自身の記録だけを、元の順序を保って残す"
  ],
  "引数": { "records": "重複を除く記録の並び" },
  "戻り値": { "vector<ModelRecord>": "重複を除いた記録。残った記録は元の順序" },
  "エラー": { "invalid_argument": "model_record_positions と同じ" }
}
*/
[[nodiscard]] std::vector<ModelRecord> dedupe_model_records(const std::vector<ModelRecord>& records);

/*
{
  "責務": { "RecordTrainingExample": "ModelRecord を学習の1例に変換した結果。規則（variant と版）を保持する（#389）" },
  "フィールド": {
    "ruleset": "記録の規則。変換の時に期待した規則と一致している",
    "encoded": "盤面を手番側視点で符号化した入力と合法性マスク",
    "selected_index": "選んだ手の policy 添字（0 以上 100 未満）。Pass の時は kPassIndex",
    "is_pass": "判断が Pass かどうか"
  }
}
*/
struct RecordTrainingExample {
    RulesetIdentity ruleset{};
    simple_learning::EncodedPosition encoded{};
    std::size_t selected_index{};
    bool is_pass{false};
};

/*
{
  "責務": { "record_to_training_example": "ModelRecord を simple_learning の学習の1例に変換する。規則が違う記録は混ぜない（#389）" },
  "処理": [
    "記録の規則が expected_ruleset と一致しないなら拒否する（Standard と Misère を1つの学習に混ぜないため）",
    "盤面の一辺は simple_learning の 10 のみ。他の大きさは拒否する",
    "盤面と手番から encode_position で入力と合法性マスクを作る",
    "Move の時は手の添字を選び、その手が合法性マスクに無ければ拒否する。Pass は kPassIndex にする",
    "Error・Timeout・Cancelled は学習の正解にならないので拒否する"
  ],
  "引数": {
    "record": "変換する ModelRecord",
    "expected_ruleset": "学習の対象にする規則"
  },
  "戻り値": { "RecordTrainingExample": "変換された1例" },
  "エラー": { "invalid_argument": "規則・盤面の大きさ・判断・合法性のどれかが合わない時" }
}
*/
[[nodiscard]] RecordTrainingExample record_to_training_example(
    const ModelRecord& record,
    const RulesetIdentity& expected_ruleset);

/*
{
  "責務": { "check_promotion_target": "昇格させるモデルが、判定で評価した候補と同じ fingerprint であることを確かめる（#430）" },
  "処理": [
    "decision の種類が PromotionDecision であること",
    "評価した候補（candidate_fingerprint）が decision の親（種類 Model）にあること",
    "昇格させる fingerprint（promoted_fingerprint）が、評価した候補と一致すること。チャンピオンや別のモデルは拒否する"
  ],
  "引数": {
    "decision": "昇格判定の envelope",
    "candidate_fingerprint": "判定で評価した候補モデルの fingerprint",
    "promoted_fingerprint": "昇格させようとしている成果物の fingerprint"
  },
  "エラー": { "invalid_argument": "種類が違う、候補が判定の親に無い、または昇格の fingerprint が候補と違う時" },
  "補足": ["評価していない成果物を、名前や版の違いで昇格させないための検査。判定の内容は check_provenance_graph で別に確かめる"]
}
*/
void check_promotion_target(
    const ArtifactEnvelope& decision,
    const std::string& candidate_fingerprint,
    const std::string& promoted_fingerprint);

/*
{
  "責務": { "ExecutionEnvironment": "評価や対局を実行した環境（OS・CPU・コンパイラ・ビルド種別）を表す。結果の比べやすさの判断に使う（#402）" },
  "フィールド": {
    "os": "OS の名前と版（例: linux-6.x）。空は不可",
    "arch": "CPU の構成（例: x86_64）。空は不可",
    "compiler": "コンパイラの名前と版。空は不可",
    "build_type": "ビルドの種別（例: Release）。空は不可",
    "cpu_model": "CPU の型番。空は未知",
    "logical_cpus": "論理 CPU の数。1 以上"
  },
  "補足": ["ハードウェアの項目（cpu_model・logical_cpus）と、ソフトウェアの項目（os・arch・compiler・build_type）を分けて比べる"]
}
*/
struct ExecutionEnvironment {
    std::string os;
    std::string arch;
    std::string compiler;
    std::string build_type;
    std::string cpu_model;
    std::size_t logical_cpus{0};
};

/*
{
  "責務": { "execution_environment_fingerprint": "実行環境の内容から fingerprint を作る（#402）" },
  "処理": [
    "必須の項目（os・arch・compiler・build_type）が空でないこと、論理 CPU が 1 以上であることを確かめる",
    "項目を長さ付きで並べて fingerprint にする"
  ],
  "引数": { "env": "fingerprint を計算する実行環境" },
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "必須の項目が空、または論理 CPU が 0 の時" }
}
*/
[[nodiscard]] std::string execution_environment_fingerprint(const ExecutionEnvironment& env);

/*
{
  "責務": { "environment_mismatches": "2 つの実行環境で違う項目の名前を、固定の順で返す（#402）" },
  "処理": ["os・arch・compiler・build_type・cpu_model・logical_cpus の順に比べる"],
  "引数": {
    "expected": "基準にする実行環境",
    "actual": "比べる実行環境"
  },
  "戻り値": { "vector<string>": "違う項目の名前。同じなら空" }
}
*/
[[nodiscard]] std::vector<std::string> environment_mismatches(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual);

/*
{
  "責務": { "require_environment_match": "fast profile の昇格など、実行環境が一致しなければならない場面で、違えば拒否する（#402）" },
  "処理": [
    "environment_mismatches で違う項目を求める",
    "違う項目が1つでもあれば、項目名を含めて拒否する。ハードウェアだけの違いも拒否する"
  ],
  "引数": {
    "expected": "基準にする実行環境",
    "actual": "比べる実行環境"
  },
  "エラー": { "invalid_argument": "どれかの項目が違う時" }
}
*/
void require_environment_match(const ExecutionEnvironment& expected, const ExecutionEnvironment& actual);

/*
{
  "責務": { "environment_warnings": "ハードウェアの違いを、拒否せずに警告として返す（#402・ハードウェアの違い）" },
  "処理": [
    "cpu_model と logical_cpus の違いを、項目ごとに警告の文字列にする",
    "ソフトウェアの違い（os・arch・compiler・build_type）は警告に含めない（一致の要求で拒否する対象）"
  ],
  "引数": {
    "expected": "基準にする実行環境",
    "actual": "比べる実行環境"
  },
  "戻り値": { "vector<string>": "ハードウェアの違いの警告。違いが無ければ空" }
}
*/
[[nodiscard]] std::vector<std::string> environment_warnings(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual);

/*
{
  "責務": { "check_fast_profile_promotion": "fast profile での昇格は実行環境の一致を要求し、それ以外の昇格は違いを警告として返す（#402）" },
  "処理": [
    "fast_profile が true なら require_environment_match で一致を確かめる（違えば拒否する）",
    "fast_profile が false なら、違いを environment_warnings の警告として返す"
  ],
  "引数": {
    "expected": "昇格の基準になる実行環境",
    "actual": "昇格の結果を出した実行環境",
    "fast_profile": "fast profile での昇格かどうか"
  },
  "戻り値": { "vector<string>": "警告の並び（fast profile では空）" },
  "エラー": { "invalid_argument": "fast profile で実行環境が一致しない時" }
}
*/
[[nodiscard]] std::vector<std::string> check_fast_profile_promotion(
    const ExecutionEnvironment& expected,
    const ExecutionEnvironment& actual,
    bool fast_profile);

/*
{
  "責務": { "execution_environment_json": "実行環境を、fingerprint つきの1行の JSON にする（#402・artifact schema）" },
  "処理": [
    "format は kadoka.execution_environment.v1、項目と fingerprint を書く",
    "文字列は JSON の規則でエスケープする。数は文字列で書く（桁落ちを避ける）"
  ],
  "引数": { "env": "書き出す実行環境" },
  "戻り値": { "string": "1行の JSON オブジェクト" },
  "エラー": { "invalid_argument": "実行環境が検査を通らない時" }
}
*/
[[nodiscard]] std::string execution_environment_json(const ExecutionEnvironment& env);

/*
{
  "責務": { "parse_execution_environment_json": "execution_environment_json の記録を読み、fingerprint を導き直して照合する（#402）" },
  "処理": [
    "format が kadoka.execution_environment.v1 であることを確かめ、知らない項目は拒否する",
    "読んだ内容から fingerprint を計算し直し、記録と一致しなければ拒否する（書き換えを拒否する）"
  ],
  "引数": { "text": "execution_environment_json が書いた JSON" },
  "戻り値": { "ExecutionEnvironment": "検査を通った実行環境" },
  "エラー": { "invalid_argument": "形式・項目・fingerprint の照合のどれかが合わない時" }
}
*/
[[nodiscard]] ExecutionEnvironment parse_execution_environment_json(std::string_view text);

/*
{
  "責務": { "make_benchmark_envelope": "ベンチマークの結果が報告する指標の登録から Benchmark の envelope を作る（#413・benchmark artifact）" },
  "処理": [
    "報告する指標の鍵（名前空間・名前・版・単位）を、鍵の順に並べて config_fingerprint にする",
    "指標の単位や版が変われば、ベンチマークの同一性も変わる（比べられない結果を同じものとして扱わないため）",
    "親は呼び出し側が渡す（ベンチマークの対象の成果物など）"
  ],
  "引数": {
    "metrics": "報告する指標の登録（validate_metric_descriptor で確かめる）",
    "code_fingerprint": "ベンチマークを実行したコードの fingerprint（空は不可）",
    "rules": "規則の同一性",
    "parents": "ベンチマークの対象の成果物の参照"
  },
  "戻り値": { "ArtifactEnvelope": "Benchmark の envelope" },
  "エラー": { "invalid_argument": "指標の宣言・code_fingerprint・親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_benchmark_envelope(
    const std::vector<MetricDescriptor>& metrics,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    const std::vector<ArtifactRef>& parents);

/*
{
  "責務": { "make_relabel_recipe_envelope": "再ラベルの手順（予算・エンジンの設定）から DatasetRecipe の envelope を作る（#399・Relabel adapter）" },
  "処理": [
    "予算のうち結果に影響する項目（件数・エンジン呼び出し・ノード・時間・候補モード・top_k・終盤の正確計算）を含める",
    "チェックポイントと計測の設定は含めない（再開や時間の測り方で、ラベルの内容は変えないため）",
    "エンジンの seed・rating・search_config を含める。manifest のパスは含めない（親の参照で同一性を示すため）",
    "親は再ラベルに使ったデータと、エンジンの成果物の参照を呼び出し側が渡す"
  ],
  "引数": {
    "budget": "再ラベルの予算",
    "engines": "使うエンジンの設定の並び",
    "code_fingerprint": "再ラベルを実行したコードの fingerprint（空は不可）",
    "rules": "規則の同一性",
    "board_size": "盤面の一辺",
    "parents": "データ・エンジンの参照"
  },
  "戻り値": { "ArtifactEnvelope": "DatasetRecipe の envelope" },
  "エラー": { "invalid_argument": "code_fingerprint または親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_relabel_recipe_envelope(
    const RelabelBudget& budget,
    const std::vector<RelabelEngineSpec>& engines,
    const std::string& code_fingerprint,
    const RulesetIdentity& rules,
    std::size_t board_size,
    const std::vector<ArtifactRef>& parents);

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
