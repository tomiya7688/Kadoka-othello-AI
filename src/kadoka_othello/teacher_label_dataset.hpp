#pragma once

#include <string>
#include <vector>

#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/teacher_label.hpp"

namespace kadoka::othello {

// 派生 Entry の usage 規則: train 側は Training、validation 側は Validation にする（entry 単位の既存の規則は変えない）
// 派生 Entry の provenance.derivation_tag の値
inline constexpr const char* kTeacherLabelDerivationTag = "teacher_label";
// 側ごとの教師ラベル（JSON Lines）の拡張子（ファイル名は dataset_id + この拡張子）
inline constexpr const char* kTeacherLabelRowsSuffix = ".teacher_labels.jsonl";
// 分割の記録（kadoka.family_split.v1 の1行）の拡張子（ファイル名は train 側の dataset_id + この拡張子）
inline constexpr const char* kTeacherLabelManifestSuffix = ".family_split.jsonl";
// 派生 Entry の JSON Lines（kadoka.dataset_entry.v1 の2行）の拡張子（ファイル名は train 側の dataset_id + この拡張子）
inline constexpr const char* kTeacherLabelEntriesSuffix = ".dataset_entries.jsonl";

/*
{
  "責務": { "TeacherLabelDatasetEntries": "family 単位の分割で作った派生 Entry 2件と、書き出し内容をまとめる" },
  "処理": [
    "train と validation の派生 Entry を、親の provenance を引き継いで作る",
    "分割の内容（側ごとの JSON Lines と分割の記録）を artifact に持つ"
  ],
  "フィールド": {
    "train": "train 側の派生 Entry（usage は Training）",
    "validation": "validation 側の派生 Entry（usage は Validation）",
    "artifact": "側ごとの JSON Lines と分割の記録（build_family_split_teacher_artifact の結果）"
  },
  "副作用": "なし",
  "補足": ["relabel_history には run の1行と、分割の記録（family_split=...）の1行が入る"]
}
*/
struct TeacherLabelDatasetEntries {
    DatasetEntry train;
    DatasetEntry validation;
    TeacherLabelSplitArtifact artifact;
};

/*
{
  "責務": { "make_family_split_teacher_datasets": "局面単位の教師ラベルを family 単位で train と validation に分け、派生 Dataset Entry 2件を作る（ファイルへは書かない）" },
  "処理": [
    "labels が空、または dataset_id・teacher_run_id が空・同一なら拒否する",
    "build_family_split_teacher_artifact で側を決め、跨がりが無いことを確認する（跨がりや family_id の欠落は例外で、以降を行わない）",
    "側ごとの game_id を入力の順に重複なく集め、どちらの側も1件以上なければ拒否する",
    "derive_dataset で親から派生 Entry を作る（train は Training、validation は Validation）",
    "relabel_history に run の1行と分割の記録の1行を追加し、artifacts に書き出すファイル名を入れる"
  ],
  "引数": {
    "parent": "派生元の Dataset Entry（game_id は labels の game_id をすべて含むこと）",
    "train_dataset_id": "train 側の派生 Entry の dataset_id",
    "validation_dataset_id": "validation 側の派生 Entry の dataset_id",
    "teacher_run_id": "教師ラベルを作った run の識別子（relabel_history に残す）",
    "created_at": "派生 Entry の作成時刻",
    "labels": "書き出す教師ラベル。全件に family_id が必要",
    "rule": "分割規則（seed と validation の比率）"
  },
  "戻り値": { "TeacherLabelDatasetEntries": "派生 Entry 2件と書き出し内容" },
  "エラー": [
    "labels が空、ID が空または同一、側が空、game_id が親に無い時は std::invalid_argument",
    "family_id の欠落は std::invalid_argument、跨がりは std::runtime_error（いずれも内容を返さない）"
  ],
  "副作用": "なし。ファイルへは書かない",
  "補足": ["既存の make_relabelled_dataset_entry は親の usage を引き継ぐ。分割の派生 Entry は側に応じた usage にする（この関数だけの規則）"]
}
*/
[[nodiscard]] TeacherLabelDatasetEntries make_family_split_teacher_datasets(
    const DatasetEntry& parent,
    std::string train_dataset_id,
    std::string validation_dataset_id,
    std::string teacher_run_id,
    std::string created_at,
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule);

/*
{
  "責務": { "write_family_split_teacher_datasets": "分割の内容と派生 Entry を、ディレクトリへ一時ファイル経由で書き出す（Dataset Pool への登録の材料）" },
  "処理": [
    "書き出し先に同名のファイルが1つでもあれば拒否する（既存の内容を上書きしない）",
    "側ごとの JSON Lines・分割の記録・派生 Entry の JSON Lines をそれぞれ <名前>.tmp へ書き、失敗時は一時ファイルを消して拒否する",
    "すべての一時ファイルが書けてから、rename で正式な名前へ置き換える"
  ],
  "引数": {
    "directory": "書き出し先のディレクトリ（無ければ作る）",
    "entries": "make_family_split_teacher_datasets の結果"
  },
  "戻り値": "なし",
  "エラー": [
    "同名のファイルがある時、書き込みに失敗した時は std::runtime_error（書き出し先の既存のファイルは変えない）"
  ],
  "副作用": "directory に最大4つのファイルを作る。途中で失敗した場合は作りかけの一時ファイルを消す",
  "補足": [
    "書き出すファイル: <train id>.teacher_labels.jsonl、<validation id>.teacher_labels.jsonl、<train id>.family_split.jsonl、<train id>.dataset_entries.jsonl",
    "fsync はしない（既存の書き出し方式と同じ）"
  ]
}
*/
void write_family_split_teacher_datasets(
    const std::string& directory,
    const TeacherLabelDatasetEntries& entries);

}  // namespace kadoka::othello
