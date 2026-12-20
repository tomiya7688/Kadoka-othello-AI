#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace kadoka::othello::tuning {

// 線形 evaluator の weight 設定の書式の名前。schema 検証はこの書式だけを受け付ける
inline constexpr const char* kLinearWeightFormat = "kadoka.evaluator.linear.v1";

// weight の値の絶対値の上限。これを超える値は手動調整の範囲を外れるので拒否する
inline constexpr double kMaxAbsWeight = 10.0;

// 記録の origin に許す値。手動調整だけを記録し、自動探索（optimizer）の結果は受け付けない
inline constexpr const char* kManualOrigin = "manual";

/*
{
  "責務": { "WeightConfig": "線形 evaluator の weight 設定（書式の名前と、feature 名→値の対応）を保持する。人間が編集する対象" },
  "フィールド": {
    "format": "書式の名前。kLinearWeightFormat と一致する必要がある",
    "features": "feature 名から weight への対応。空は不可。キーは順序を持つ map なので canonical の並びが決まる"
  },
  "補足": ["値は有限で、絶対値が kMaxAbsWeight 以下。feature 名は小文字・数字・_ のみで、先頭は英字"]
}
*/
struct WeightConfig {
    std::string format{kLinearWeightFormat};
    std::map<std::string, double> features;
};

/*
{
  "責務": { "WeightChange": "1 つの feature の weight が変わった記録（変更前後の値）" },
  "フィールド": {
    "feature": "変わった feature 名",
    "before": "変更前の値",
    "after": "変更後の値（before と異なる）"
  }
}
*/
struct WeightChange {
    std::string feature;
    double before{0.0};
    double after{0.0};
};

/*
{
  "責務": { "TuningEvidence": "採否の根拠として参照する測定結果（benchmark と League）の参照と内容の fingerprint" },
  "フィールド": {
    "benchmark_ref": "benchmark corpus の実行結果を指す参照（ファイル名や ID）。空は不可",
    "benchmark_fingerprint": "benchmark 結果の内容の fingerprint（fnv1a64:<16桁>）",
    "league_ref": "League 比較の結果を指す参照。空は不可",
    "league_fingerprint": "League 結果の内容の fingerprint（fnv1a64:<16桁>）"
  }
}
*/
struct TuningEvidence {
    std::string benchmark_ref;
    std::string benchmark_fingerprint;
    std::string league_ref;
    std::string league_fingerprint;
};

/*
{
  "責務": { "TuningChangeRecord": "手動調整 1 回分の変更記録。base と candidate の内容、差分、理由、根拠、採否、commit を残す" },
  "フィールド": {
    "record_id": "記録の識別子（英数字と _ . - のみ。空は不可）",
    "origin": "記録の由来。kManualOrigin（manual）だけを受け付ける",
    "rationale": "変更の理由（作者のメモ）。空は不可",
    "recorded_at": "記録した日時（UTC の YYYY-MM-DDTHH:MM:SSZ）",
    "base_fingerprint": "変更前の config の fingerprint（現 Champion の複製元）",
    "candidate_fingerprint": "変更後の config の fingerprint。base と異なる必要がある",
    "changes": "変更前後の値の差分。base と candidate から自動計算した結果と一致する必要がある。空は不可",
    "evidence": "benchmark と League の参照（採否の根拠）",
    "decision": "採否。accepted か rejected のどちらか",
    "git_commit": "この記録を含むコミットの hash（7 ～ 40 桁の小文字の16進数）"
  },
  "補足": ["記録の欠落（理由・根拠・採否・commit・日時）は拒否する", "自動探索の結果（origin が manual 以外）は拒否する"]
}
*/
struct TuningChangeRecord {
    std::string record_id;
    std::string origin{kManualOrigin};
    std::string rationale;
    std::string recorded_at;
    std::string base_fingerprint;
    std::string candidate_fingerprint;
    std::vector<WeightChange> changes;
    TuningEvidence evidence;
    std::string decision;
    std::string git_commit;
};

/*
{
  "責務": { "TuningMeta": "記録を作る時に人間が与える項目（識別子・理由・日時・根拠・採否・commit）" },
  "フィールド": {
    "record_id": "記録の識別子",
    "rationale": "変更の理由",
    "recorded_at": "記録した日時（UTC の YYYY-MM-DDTHH:MM:SSZ）",
    "evidence": "benchmark と League の参照",
    "decision": "accepted か rejected",
    "git_commit": "コミットの hash（コミット前の作成時は空でよいが、検証の時は必要）"
  }
}
*/
struct TuningMeta {
    std::string record_id;
    std::string rationale;
    std::string recorded_at;
    TuningEvidence evidence;
    std::string decision;
    std::string git_commit;
};

/*
{
  "責務": { "validate_weight_config": "weight 設定が書式と値の範囲を満たすか確かめる（schema validation）" },
  "処理": [
    "format が kLinearWeightFormat と一致するか確かめる",
    "features が空でないことと、feature 名が小文字・数字・_ で先頭が英字であることを確かめる",
    "各値が有限で、絶対値が kMaxAbsWeight 以下であることを確かめる"
  ],
  "引数": { "config": "確かめる weight 設定" },
  "戻り値": { "void": "なし" },
  "エラー": { "invalid_argument": "書式・feature 名・値のどれかが規則に合わない時" },
  "副作用": "なし"
}
*/
void validate_weight_config(const WeightConfig& config);

/*
{
  "責務": { "canonical_weight_config": "weight 設定を、fingerprint の元になる正規の文字列にする" },
  "処理": [
    "validate_weight_config で確かめてから書く（不正な設定は fingerprint を作らない）",
    "1 行目に書式の版（kadoka.weight_config.v1）、2 行目に書式の名前、以降は feature 名の昇順に 'feature=値' を %.17g で書く"
  ],
  "引数": { "config": "正規化する weight 設定" },
  "戻り値": { "string": "改行区切りの正規の文字列" },
  "エラー": { "invalid_argument": "validate_weight_config が拒否した時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string canonical_weight_config(const WeightConfig& config);

/*
{
  "責務": { "weight_config_fingerprint": "weight 設定の内容から fingerprint を作る（base_hash・candidate_hash に使う）" },
  "引数": { "config": "識別する weight 設定" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "エラー": { "invalid_argument": "validate_weight_config が拒否した時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string weight_config_fingerprint(const WeightConfig& config);

/*
{
  "責務": { "compute_weight_diff": "base から candidate への weight の差分を、feature 名の昇順で作る（config diff）" },
  "処理": [
    "両方を validate_weight_config で確かめる",
    "feature 名の集合が一致しなければ拒否する（feature の追加・削除は手動の weight 調整の範囲外）",
    "値が変わった feature だけを、変更前後の値つきで並べる"
  ],
  "引数": {
    "base": "変更前の weight 設定",
    "candidate": "変更後の weight 設定"
  },
  "戻り値": { "vector<WeightChange>": "変わった feature の差分。同じなら空" },
  "エラー": { "invalid_argument": "どちらかが不正、または feature 名の集合が違う時" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<WeightChange> compute_weight_diff(const WeightConfig& base, const WeightConfig& candidate);

/*
{
  "責務": { "build_tuning_change_record": "base と candidate と人間の入力から、変更記録を作る（fingerprint と差分は自動で作る）" },
  "処理": [
    "compute_weight_diff で差分を作り、両方の fingerprint を計算する",
    "作った記録を validate_tuning_change_record の規則（commit 以外）で確かめてから返す"
  ],
  "引数": {
    "base": "変更前の weight 設定（現 Champion の複製元）",
    "candidate": "人間が編集した後の weight 設定",
    "meta": "識別子・理由・日時・根拠・採否"
  },
  "戻り値": { "TuningChangeRecord": "検証済みの変更記録（git_commit は meta の値のまま）" },
  "エラー": { "invalid_argument": "差分が空（変更なし）、または記録の項目が規則を満たさない時" },
  "副作用": "なし"
}
*/
[[nodiscard]] TuningChangeRecord build_tuning_change_record(const WeightConfig& base, const WeightConfig& candidate,
                                                            const TuningMeta& meta);

/*
{
  "責務": { "validate_tuning_change_record": "変更記録が規則を満たし、base と candidate の内容と一致するかを確かめる（記録の欠落・改ざん・schema 違反を拒否する）" },
  "処理": [
    "origin が manual であること、record_id が安全な文字列であることを確かめる",
    "rationale・evidence の各参照・decision（accepted か rejected）・recorded_at の形式を確かめる",
    "base_fingerprint と candidate_fingerprint が base・candidate の内容の fingerprint と一致し、両者が異なることを確かめる",
    "changes が compute_weight_diff の結果と一致することを確かめる（空は拒否）",
    "git_commit が 7 ～ 40 桁の小文字の16進数であることを確かめる"
  ],
  "引数": {
    "record": "確かめる変更記録",
    "base": "変更前の weight 設定",
    "candidate": "変更後の weight 設定"
  },
  "戻り値": { "void": "なし" },
  "エラー": { "invalid_argument": "上の規則のどれかに合わない時（理由を文字列に含める）" },
  "副作用": "なし"
}
*/
void validate_tuning_change_record(const TuningChangeRecord& record, const WeightConfig& base,
                                   const WeightConfig& candidate);

/*
{
  "責務": { "serialize_tuning_change_record": "変更記録を、保存用の JSON 風の文字列にする（キーの順序は固定）" },
  "処理": [
    "validate_tuning_change_record と同じ規則は呼び出し側で済ませている前提で、項目を固定の順で書く",
    "文字列は JSON の文字列として必要な escape を行う",
    "changes は feature の昇順で、before と after を %.17g で書く"
  ],
  "引数": { "record": "書き出す変更記録" },
  "戻り値": { "string": "1 つの JSON オブジェクトの文字列（改行なし）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string serialize_tuning_change_record(const TuningChangeRecord& record);

}  // namespace kadoka::othello::tuning
