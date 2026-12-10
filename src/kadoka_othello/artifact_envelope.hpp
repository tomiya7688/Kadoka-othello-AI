#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/core_state.hpp"

namespace kadoka::othello {

// 成果物の種類。fingerprint の対象に含まれる（#457）
enum class ArtifactType {
    Dataset,
    DatasetRecipe,
    TrainingRun,
    Model,
    Book,
    Tree,
    AIPackage,
    FullEngine,
    LeagueEvaluation,
    Benchmark,
    PromotionDecision,
    ModelPack,
};

/*
{
  "責務": { "ArtifactRef": "親となる成果物への参照。内容の fingerprint で同一性を決め、locator は場所の情報にすぎない（#457）" },
  "フィールド": {
    "type": "参照先の成果物の種類",
    "fingerprint": "参照先の semantic fingerprint（fnv1a64:<16桁>）",
    "locator": "省略可能な場所。fingerprint の計算には含めない"
  }
}
*/
struct ArtifactRef {
    ArtifactType type{ArtifactType::Dataset};
    std::string fingerprint;
    std::optional<std::string> locator;
};

/*
{
  "責務": { "ArtifactEnvelope": "成果物の provenance を表す。semantic な項目だけを fingerprint の対象にする（#457）" },
  "フィールド": {
    "schema_id": "成果物の schema の識別名",
    "schema_version": "schema の版。上がると fingerprint も変わる（移行は新しい成果物を作る）",
    "type": "成果物の種類",
    "fingerprint": "この envelope の fingerprint。compute_envelope_fingerprint で計算した値を入れる",
    "parents": "親となる成果物の参照",
    "code_fingerprint": "成果物を作ったコードの fingerprint",
    "config_fingerprint": "成果物を作った有効な設定の fingerprint",
    "rules_identity": "成果物が扱う規則の同一性の一覧（RulesetIdentity）。複数の規則を扱う成果物（FullEngine・ModelPack）は複数を持つ。空は規則を持たないことを表す",
    "board_size": "盤面の一辺。盤面に依らない成果物では空"
  },
  "補足": ["created_at・name・version・license などは metadata / provenance extension に置き、fingerprint の対象にしない", "rules_identity の canonical な文字列は rules_identity_text で作る（例: standard.v1・misere.v1+standard.v1）"]
}
*/
struct ArtifactEnvelope {
    std::string schema_id;
    std::uint32_t schema_version{1};
    ArtifactType type{ArtifactType::Dataset};
    std::string fingerprint;
    std::vector<ArtifactRef> parents;
    std::string code_fingerprint;
    std::string config_fingerprint;
    std::vector<RulesetIdentity> rules_identity;
    std::optional<std::size_t> board_size;
};

/*
{
  "責務": { "artifact_type_name": "成果物の種類を canonical な文字列にする（#457）" },
  "引数": { "type": "成果物の種類" },
  "戻り値": { "string_view": "snake_case の名前（例: dataset_recipe）" }
}
*/
[[nodiscard]] std::string_view artifact_type_name(ArtifactType type) noexcept;

/*
{
  "責務": { "artifact_type_from_name": "snake_case の名前から成果物の種類を読む。旧形式の宣言（package の model・book・tree など）を移行するために使う（#457）" },
  "引数": { "name": "artifact_type_name が返す名前" },
  "戻り値": { "optional<ArtifactType>": "対応する種類。知らない名前なら空" },
  "補足": ["artifact_type_name の逆写像。名前は大文字小文字を区別する"]
}
*/
[[nodiscard]] std::optional<ArtifactType> artifact_type_from_name(std::string_view name) noexcept;

/*
{
  "責務": { "ruleset_identity_text": "規則の同一性を canonical な文字列にする。envelope の rules_identity の1要素に使う（#457）" },
  "処理": [
    "<勝敗規則の名前>.v<規則の版> の形で書く（例: standard.v1）",
    "規則の版が0の規則は、識別できないため拒否する"
  ],
  "引数": { "rules": "規則の同一性" },
  "戻り値": { "string": "例: standard.v1" },
  "エラー": { "invalid_argument": "規則の版が0の時" }
}
*/
[[nodiscard]] std::string ruleset_identity_text(const RulesetIdentity& rules);

/*
{
  "責務": { "rules_identity_text": "規則の一覧を envelope の rules_identity の canonical な文字列にする（#457）" },
  "処理": [
    "各規則を ruleset_identity_text で書く",
    "同じ規則は1つにまとめ、文字列として昇順に並べ、+ で連ねる（例: misere.v1+standard.v1）",
    "一覧が空なら空文字列を返す。空は規則を持たないことを表し、fingerprint では空の値として扱う"
  ],
  "引数": { "rules": "規則の同一性の一覧（並びと重複は問わない）" },
  "戻り値": { "string": "canonical な文字列。空の一覧なら空文字列" },
  "エラー": { "invalid_argument": "規則の版が0の規則を含む時" },
  "補足": ["単独の規則の文字列は ruleset_identity_text と同じになるため、既存の fingerprint は変わらない"]
}
*/
[[nodiscard]] std::string rules_identity_text(const std::vector<RulesetIdentity>& rules);

/*
{
  "責務": { "canonical_envelope_text": "fingerprint の計算に使う canonical な文字列を作る（#457）" },
  "処理": [
    "fingerprint の算法の版（fnv1a64-v1）を先頭に書く",
    "envelope 自身の fingerprint・parents の locator・表示用の項目は書かない",
    "parents は種類と fingerprint で並べ替えて書く",
    "値は長さを付けて書き、区切り文字の混在で別の値と衝突しないようにする"
  ],
  "引数": { "envelope": "書き出す envelope" },
  "戻り値": { "string": "canonical な文字列" }
}
*/
[[nodiscard]] std::string canonical_envelope_text(const ArtifactEnvelope& envelope);

/*
{
  "責務": { "compute_envelope_fingerprint": "envelope の semantic fingerprint を計算する（#457）" },
  "処理": ["canonical_envelope_text を fnv1a64 で fingerprint にする"],
  "引数": { "envelope": "計算する envelope。自身の fingerprint の値は使わない" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string compute_envelope_fingerprint(const ArtifactEnvelope& envelope);

/*
{
  "責務": { "validate_envelope": "1 つの envelope の形式と、親参照の整合性を確かめる（#457）" },
  "処理": [
    "fingerprint が計算値と一致すること",
    "親の fingerprint の形式が正しいこと",
    "親が自分自身を指さないこと",
    "同じ親の fingerprint が重複しないこと",
    "schema_id が空でないこと"
  ],
  "引数": { "envelope": "確かめる envelope" },
  "エラー": { "invalid_argument": "どれかの条件を満たさない時" }
}
*/
void validate_envelope(const ArtifactEnvelope& envelope);

/*
{
  "責務": { "check_provenance_graph": "複数の envelope の親参照が、全て既知で循環しないことを確かめる（#457）" },
  "処理": [
    "fingerprint が重複しないことを確かめる",
    "各 envelope を validate_envelope で確かめる",
    "親が集合に無ければ拒否する（欠けた provenance を黙って受けない）",
    "親から子への有向グラフで循環を探す"
  ],
  "引数": { "envelopes": "確かめる envelope の集合" },
  "エラー": { "invalid_argument": "重複・不正・未知の親・循環のどれかがある時" }
}
*/
void check_provenance_graph(const std::vector<ArtifactEnvelope>& envelopes);

/*
{
  "責務": { "provenance_lineage": "成果物の全ての祖先の fingerprint を、親が先に来る順序で返す（#399）" },
  "処理": [
    "check_provenance_graph で集合を先に検査する",
    "root から親へ DFS し、各祖先を1回ずつ集める（root 自身は含めない）",
    "同じ祖先が複数の経路にあっても、最初に完了した位置で1回だけ返す"
  ],
  "引数": {
    "envelopes": "祖先をたどる集合",
    "root_fingerprint": "調べる成果物の fingerprint"
  },
  "戻り値": { "vector<string>": "祖先の fingerprint。親が子より前に来る順序" },
  "エラー": { "invalid_argument": "集合が不正、root が集合に無い時" }
}
*/
[[nodiscard]] std::vector<std::string> provenance_lineage(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint);

/*
{
  "責務": { "provenance_lineage_types": "成果物と全祖先の種類を、初めて現れた順に重複なく返す（#399）" },
  "処理": ["provenance_lineage の祖先に root を加え、それぞれの種類を集める"],
  "引数": {
    "envelopes": "祖先をたどる集合",
    "root_fingerprint": "調べる成果物の fingerprint"
  },
  "戻り値": { "vector<ArtifactType>": "系譜に含まれる種類の一覧。promotion gate が必要な種類を確かめるために使う" },
  "エラー": { "invalid_argument": "provenance_lineage と同じ" },
  "補足": ["系譜の種類が必要な集合（例: Dataset と Model）を含むかは、呼び出し側が判断する"]
}
*/
[[nodiscard]] std::vector<ArtifactType> provenance_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint);

/*
{
  "責務": { "provenance_report": "成果物の系譜を、人が読める行の並びにする（end-to-end の系譜の問い合わせ・#399）" },
  "処理": [
    "根を先頭に、その親を字下げして並べる。同じ祖先が複数の経路にある時は、初めての出現でだけ展開する",
    "各行は、種類・fingerprint・規則・盤面の大きさを含める。locator があれば末尾に書く"
  ],
  "引数": {
    "envelopes": "系譜をたどる集合",
    "root_fingerprint": "報告の根の fingerprint"
  },
  "戻り値": { "vector<string>": "1 行ずつの報告" },
  "エラー": { "invalid_argument": "集合が不正、または根が集合に無い時" }
}
*/
[[nodiscard]] std::vector<std::string> provenance_report(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint);

/*
{
  "責務": { "ArtifactProvenance": "成果物の表示・出所の情報（作成日時・ライセンス・取得元）。fingerprint の対象にしない（#399）" },
  "フィールド": {
    "created_at": "作成日時（UTC の RFC3339。YYYY-MM-DDTHH:MM:SSZ）。空は未設定",
    "license": "ライセンスの識別（例: CC0-1.0）。空は未設定",
    "source": "取得元の説明（例: 公開棋譜の名前）。空は未設定"
  },
  "補足": ["内容の同一性は envelope の fingerprint で決まる。この情報を変えても fingerprint は変わらない"]
}
*/
struct ArtifactProvenance {
    std::string created_at;
    std::string license;
    std::string source;
};

/*
{
  "責務": { "validate_provenance": "出所の情報が書ける形かを確かめる（#399）" },
  "処理": [
    "created_at が空、または YYYY-MM-DDTHH:MM:SSZ の形であること",
    "license と source が 256 文字以下で、制御文字を含まないこと"
  ],
  "引数": { "provenance": "確かめる出所の情報" },
  "エラー": { "invalid_argument": "どれかの条件を満たさない時" }
}
*/
void validate_provenance(const ArtifactProvenance& provenance);

/*
{
  "責務": { "missing_lineage_types": "根の系譜に含まれない、必要な種類を返す（promotion gate の完全性確認・#399）" },
  "処理": [
    "provenance_lineage_types で根と祖先の種類を集める",
    "required のうち、系譜に無い種類を required の順に返す"
  ],
  "引数": {
    "envelopes": "系譜をたどる集合",
    "root_fingerprint": "判定の根（例: 昇格判定）の fingerprint",
    "required": "系譜に必要な種類"
  },
  "戻り値": { "vector<ArtifactType>": "足りない種類。空なら完全" },
  "エラー": { "invalid_argument": "provenance_lineage_types と同じ" }
}
*/
[[nodiscard]] std::vector<ArtifactType> missing_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint,
    const std::vector<ArtifactType>& required);

/*
{
  "責務": { "require_lineage_types": "系譜に必要な種類が全て含まれることを確かめる（promotion gate・#399）" },
  "引数": {
    "envelopes": "系譜をたどる集合",
    "root_fingerprint": "判定の根の fingerprint",
    "required": "系譜に必要な種類"
  },
  "エラー": { "invalid_argument": "足りない種類がある時。種類の名前を含める" }
}
*/
void require_lineage_types(
    const std::vector<ArtifactEnvelope>& envelopes,
    std::string_view root_fingerprint,
    const std::vector<ArtifactType>& required);

/*
{
  "責務": { "protected_artifacts": "残すと決めた根（roots）と、その全祖先の fingerprint を返す（保持方針・#431）" },
  "処理": [
    "check_provenance_graph で集合を先に検査する",
    "各根について provenance_lineage と同じ DFS で祖先をたどる",
    "根と祖先を重複なく集める"
  ],
  "引数": {
    "envelopes": "保持方針の対象の集合",
    "roots": "残す成果物の fingerprint（チャンピオン・公開中のモデルなど）"
  },
  "戻り値": { "set<string>": "保護する fingerprint の集合" },
  "エラー": { "invalid_argument": "集合が不正、または根が集合に無い時" }
}
*/
[[nodiscard]] std::set<std::string> protected_artifacts(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& roots);

/*
{
  "責務": { "collectable_artifacts": "保持方針で守られていない成果物の fingerprint を、集合の順に返す（回収の候補・#431）" },
  "処理": [
    "protected_artifacts で守る集合を求める",
    "集合の中で守られないものだけを、入力の順序で返す",
    "何も削除しない。削除は呼び出し側が判断する"
  ],
  "引数": {
    "envelopes": "保持方針の対象の集合",
    "roots": "残す成果物の fingerprint"
  },
  "戻り値": { "vector<string>": "回収の候補の fingerprint" },
  "エラー": { "invalid_argument": "protected_artifacts と同じ" },
  "補足": ["親が守られるなら子も守られる。子を残すと、その由来を失わないため"]
}
*/
[[nodiscard]] std::vector<std::string> collectable_artifacts(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& roots);

/*
{
  "責務": { "retention_roots": "保持方針の根を決める。役割の指す先と、世代の鎖の新しい方から keep_last 個を根にする（#431）" },
  "処理": [
    "役割（alias）が指す fingerprint を根に入れる",
    "世代の鎖（古い順）の末尾から keep_last 個を根に入れる。鎖より多く指定しても、鎖の全てまで",
    "根は重複なく、入力の順に返す"
  ],
  "引数": {
    "aliases": "役割が指す fingerprint",
    "generations": "古い順に並べた世代の fingerprint",
    "keep_last": "新しい方から残す世代の数"
  },
  "戻り値": { "vector<string>": "保持方針の根" }
}
*/
[[nodiscard]] std::vector<std::string> retention_roots(
    const std::vector<std::string>& aliases,
    const std::vector<std::string>& generations,
    std::size_t keep_last);

/*
{
  "責務": { "require_teacher_pin": "蒸留の成果物が、教師モデルの fingerprint を親として固定していることを確かめる（#429・distillation teacher pin）" },
  "処理": [
    "親のうち、種類が Model で fingerprint が teacher_fingerprint と同じものがあること",
    "教師が無い・別の版の教師を使った時は拒否する（教師を黙って差し替えない）"
  ],
  "引数": {
    "distilled": "蒸留で作られた成果物の envelope",
    "teacher_fingerprint": "固定する教師モデルの fingerprint"
  },
  "エラー": { "invalid_argument": "教師が親に無い時" }
}
*/
void require_teacher_pin(const ArtifactEnvelope& distilled, const std::string& teacher_fingerprint);

/*
{
  "責務": { "make_next_generation": "基の世代を変えずに、その次の世代を新しい envelope として作る（#410・new generation fingerprint）" },
  "処理": [
    "基の世代を validate_envelope で確かめ、基を親（種類と fingerprint）に持つ新しい envelope を作る",
    "種類と schema・規則・盤面は基から引き継ぎ、設定の fingerprint（new_config_fingerprint）と追加の親を新しく入れる",
    "新しい設定が基と同じなら拒否する（同じ内容を別の世代として作らない）"
  ],
  "引数": {
    "base": "次の世代の基（変えない）",
    "new_config_fingerprint": "次の世代の設定の fingerprint",
    "extra_parents": "基に加えて親にする成果物（データなど）"
  },
  "戻り値": { "ArtifactEnvelope": "新しい世代の envelope。基は変わらない" },
  "エラー": { "invalid_argument": "基が不正、設定が基と同じ、または親の形式が不正な時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_next_generation(
    const ArtifactEnvelope& base,
    const std::string& new_config_fingerprint,
    const std::vector<ArtifactRef>& extra_parents);

/*
{
  "責務": { "check_generation_chain": "学習・自己対局の世代の並びが、前の世代を親に持つ一本の鎖で、未来の世代を参照しないことを確かめる（#429）" },
  "処理": [
    "check_provenance_graph で集合を先に検査する",
    "世代の fingerprint が集合にあり、重複しないこと",
    "2 番目以降の世代は、直前の世代を親に持つこと（世代を飛ばさない）",
    "どの世代も、自分より後の世代を親に持たないこと（自己教師の循環を作らない）"
  ],
  "引数": {
    "envelopes": "世代の集合",
    "generations": "古い順に並べた世代の fingerprint"
  },
  "エラー": { "invalid_argument": "世代が集合に無い、重複、鎖が切れている、または未来の世代を参照する時" }
}
*/
void check_generation_chain(
    const std::vector<ArtifactEnvelope>& envelopes,
    const std::vector<std::string>& generations);

/*
{
  "責務": { "artifact_metadata_json": "envelope の内容と出所の情報を、1つの JSON オブジェクトの文字列にする（#399）" },
  "処理": [
    "envelope の schema・種類・fingerprint・親の参照（種類・fingerprint・locator）を書く",
    "出所の情報は provenance の下に書く。空の項目は null にする",
    "文字列は JSON の規則で必要な文字をエスケープする"
  ],
  "引数": {
    "envelope": "書き出す envelope",
    "provenance": "書き出す出所の情報（validate_provenance で確かめる）"
  },
  "戻り値": { "string": "1行の JSON オブジェクト" },
  "エラー": { "invalid_argument": "出所の情報が不正な時" }
}
*/
[[nodiscard]] std::string artifact_metadata_json(
    const ArtifactEnvelope& envelope,
    const ArtifactProvenance& provenance);

/*
{
  "責務": { "ArtifactRecord": "読み込んだ成果物の envelope と出所の情報の組（#399）" },
  "フィールド": {
    "envelope": "成果物の envelope（fingerprint は読んだ内容と一致することを確かめ済み）",
    "provenance": "出所の情報（null の項目は空の文字列になる）"
  }
}
*/
struct ArtifactRecord {
    ArtifactEnvelope envelope;
    ArtifactProvenance provenance;
};

/*
{
  "責務": { "parse_artifact_record_json": "artifact_metadata_json が書いた1行の JSON を読み、内容の fingerprint を照合する（#399）" },
  "処理": [
    "format が kadoka.artifact_record.v1 であることを確かめる",
    "種類の名前は artifact_type_from_name で読み、知らない名前は拒否する",
    "読んだ envelope を validate_envelope で確かめ、書き換えられた内容を拒否する",
    "出所の情報は validate_provenance で確かめる"
  ],
  "引数": { "text": "artifact_metadata_json が書いた JSON 文字列" },
  "戻り値": { "ArtifactRecord": "検査を通った envelope と出所の情報" },
  "エラー": { "invalid_argument": "形式・項目・種類・fingerprint の照合のどれかが合わない時" }
}
*/
[[nodiscard]] ArtifactRecord parse_artifact_record_json(std::string_view text);

/*
{
  "責務": { "check_rules_compatibility": "親と子の規則の同一性が一致することを確かめる。Standard と Misère など、規則の違う成果物の混在を拒否する（#389）" },
  "処理": [
    "check_provenance_graph で集合を先に検査する",
    "集合の中で親が見つかる参照について、子の rules_identity と親の rules_identity が同じ文字列であることを確かめる",
    "規則の版（.v<版>）も含めて比べる。版が違う規則は別の規則として扱う"
  ],
  "引数": { "envelopes": "確かめる envelope の集合" },
  "エラー": { "invalid_argument": "集合が不正、または親と子の規則が違う時" },
  "補足": ["規則の同一性は fingerprint の対象なので、規則が違う成果物は親子で結べない"]
}
*/
void check_rules_compatibility(const std::vector<ArtifactEnvelope>& envelopes);

/*
{
  "責務": { "migrate_envelope": "schema の版を上げた新しい envelope を作る。既存の envelope は書き換えない（#457）" },
  "処理": [
    "移行元を validate_envelope で確かめる",
    "移行元の種類と fingerprint を親に持つ新しい envelope を作る（移行元の親は引き継がない）",
    "schema_version を新しい値にし、fingerprint を計算し直す",
    "新しい版が移行元と同じなら拒否する（同じ成果物を別物として作らないため）"
  ],
  "引数": {
    "source": "移行元の envelope",
    "new_schema_version": "新しい schema の版（移行元より大きいこと）",
    "new_schema_id": "新しい schema の識別名。空なら移行元の schema_id を使う"
  },
  "戻り値": { "ArtifactEnvelope": "移行元を親に持つ、新しい fingerprint の envelope" },
  "エラー": { "invalid_argument": "移行元が不正、または新しい版が移行元以下の時" },
  "補足": ["移行元の成果物はそのまま残る。新旧は親参照で結ばれ、check_provenance_graph で両方を確かめられる"]
}
*/
[[nodiscard]] ArtifactEnvelope migrate_envelope(
    const ArtifactEnvelope& source,
    std::uint32_t new_schema_version,
    std::string_view new_schema_id = {});

/*
{
  "責務": { "SchemaSupport": "読み手が扱える schema の版の範囲（両端を含む）。範囲の外は読まない（#400）" },
  "フィールド": {
    "min_version": "読める最も古い版",
    "max_version": "読める最も新しい版"
  }
}
*/
struct SchemaSupport {
    std::uint32_t min_version{1};
    std::uint32_t max_version{1};
};

/*
{
  "責務": { "check_schema_supported": "envelope の schema 版が、読み手の対応範囲にあることを確かめる（fail-closed・#400）" },
  "処理": [
    "範囲の下限より古い版は拒否する（移行は明示的な移行ツールで行う）",
    "範囲の上限より新しい版は拒否する（知らない版の意味を推測しない）",
    "範囲が空（下限が上限より大きい）なら拒否する"
  ],
  "引数": {
    "envelope": "確かめる envelope",
    "support": "読み手が対応する版の範囲"
  },
  "エラー": { "invalid_argument": "範囲の外の版、または範囲が不正な時" },
  "補足": ["移行は migrate_envelope で新しい成果物を作る。読み手が古い版を黙って読み替えることはしない"]
}
*/
void check_schema_supported(const ArtifactEnvelope& envelope, SchemaSupport support);

/*
{
  "責務": { "plan_schema_migrations": "読み手の範囲に対して、移行が必要な成果物と読めない成果物を分けて返す（#400・移行ツールの境界）" },
  "処理": [
    "何も変えない（計画だけを返す）",
    "範囲より古い版は移行の候補（needs_migration）、新しい版は読めない（unsupported）に分ける",
    "範囲の中の成果物は含めない"
  ],
  "引数": {
    "envelopes": "確かめる成果物の集合",
    "support": "読み手が対応する版の範囲"
  },
  "戻り値": { "pair<vector<string>, vector<string>>": "(移行の候補の fingerprint, 読めない fingerprint)" },
  "エラー": { "invalid_argument": "範囲が空の時" }
}
*/
[[nodiscard]] std::pair<std::vector<std::string>, std::vector<std::string>> plan_schema_migrations(
    const std::vector<ArtifactEnvelope>& envelopes,
    SchemaSupport support);

}  // namespace kadoka::othello
