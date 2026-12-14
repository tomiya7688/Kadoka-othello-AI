#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kFamilyLabelMergeFormat = "kadoka.family_label_merge.v1";

/*
{
  "責務": { "FamilyLabelInput": "統合の入力1件。教師ラベルと、元の局面から正準形へ移した対称変換を組にして保持する" },
  "フィールド": {
    "label": "統合する教師ラベル。family_id と selected_move を使う",
    "transform_from_raw": "元の局面から正準形へ移した対称変換（CanonicalFamily の同名フィールド）。着手位置を正準形へ写すのに使う。TeacherLabel は盤面を持たないため呼び出し側が渡す"
  },
  "補足": ["盤面が対称な局面では同じ family の変換が複数ありうる。どれを渡しても正準形の着手位置が同じになる"]
}
*/
struct FamilyLabelInput {
    TeacherLabel label;
    BoardSymmetry transform_from_raw{BoardSymmetry::Identity};
};

/*
{
  "責務": { "FamilyLabelExclusionReason": "同じ family・同じ正準手の代表に負けて除外された理由を表す。判定は品質・版・label_id の順" },
  "補足": [
    "LowerQuality: 代表より品質が低い（T0 > T1 > T2 > T3 > T4 の順で代表が勝つ）",
    "OlderVersion: 同じ品質で、代表より版が古い",
    "LargerLabelId: 同じ品質・同じ版で、代表より label_id が大きい（小さい方を採る）"
  ]
}
*/
enum class FamilyLabelExclusionReason {
    LowerQuality,
    OlderVersion,
    LargerLabelId,
};

/*
{
  "責務": { "FamilyLabelExclusion": "統合で除外したラベルを、全内容（昇格履歴を含む）と理由とともに保持する" },
  "フィールド": {
    "label": "除外されたラベルの全内容。上書きせず、そのまま残す（履歴も失わない）",
    "canonical_move": "除外されたラベルの着手位置を正準形へ写した手（統合の判定に使った値）",
    "representative_label_id": "同じ family・同じ正準手で代表に選ばれたラベルの label_id",
    "reason": "代表に負けた理由（FamilyLabelExclusionReason）"
  }
}
*/
struct FamilyLabelExclusion {
    TeacherLabel label;
    Position canonical_move{};
    std::string representative_label_id;
    FamilyLabelExclusionReason reason{FamilyLabelExclusionReason::LowerQuality};
};

/*
{
  "責務": { "FamilyLabelMergeResult": "統合の結果。残すラベル（代表と統合対象外）と、除外したラベルと理由を保持する" },
  "フィールド": {
    "kept": "残すラベルの全内容。入力と同じ順。同じ family・同じ正準手の群は代表1件だけが入り、統合対象外（family_id が無い・着手が無い）は全件入る",
    "exclusions": "除外したラベル（入力と同じ順）",
    "group_count": "統合の対象になった（family_id と正準手が揃った）群の数",
    "unmerged_count": "統合の対象外として、そのまま残したラベルの数（family_id か selected_move が無い）"
  },
  "補足": ["kept と exclusions を合わせると入力件数と一致する（除外も履歴も失わない）"]
}
*/
struct FamilyLabelMergeResult {
    std::vector<TeacherLabel> kept;
    std::vector<FamilyLabelExclusion> exclusions;
    std::size_t group_count{};
    std::size_t unmerged_count{};
};

/*
{
  "責務": { "family_label_exclusion_reason_name": "除外理由を JSON 用の固定文字列へ変換する" },
  "引数": { "reason": "変換する理由" },
  "戻り値": { "string_view": "lower_quality・older_version・larger_label_id のいずれか" }
}
*/
[[nodiscard]] std::string_view family_label_exclusion_reason_name(FamilyLabelExclusionReason reason) noexcept;

/*
{
  "責務": { "merge_family_labels": "同じ family_id かつ同じ正準手のラベルを1件に統合する純粋関数。代表は T0 > T1 > … の品質順、同品質なら版が新しい方、同版なら label_id が小さい方" },
  "処理": [
    "入力の label_id が空・重複していれば拒否する",
    "family_id と selected_move が揃うラベルは、selected_move を transform_from_raw で正準形へ写し、(family_id, 正準手) で群を作る",
    "family_id か selected_move が無いラベルは統合の対象外として、そのまま kept に入れる",
    "群ごとに代表を選ぶ。品質（小さい方が強い）・版（大きい方）・label_id（小さい方）の順に比べる",
    "代表以外は exclusions に全内容と代表・理由を入れる（上書きや削除はしない）",
    "kept と exclusions は入力と同じ順に並べる"
  ],
  "引数": { "inputs": "統合するラベルと対称変換の組。盤面の大きさ（board_size）は label から取る" },
  "戻り値": { "FamilyLabelMergeResult": "残すラベル・除外したラベルと理由・群と対象外の件数" },
  "副作用": "なし",
  "エラー": [
    "label_id が空の時、または同じ label_id が2件以上ある時は std::invalid_argument（代表を一意に決められないため）",
    "selected_move が盤面の外にある時は std::invalid_argument（map_move_to_canonical と同じ）"
  ],
  "補足": [
    "異なる正準手の群は統合しない（不一致を潰さない）",
    "transform_from_raw が誤っていると別の手どうしを統合しうる。呼び出し側は make_canonical_family の結果を渡すこと"
  ]
}
*/
[[nodiscard]] FamilyLabelMergeResult merge_family_labels(const std::vector<FamilyLabelInput>& inputs);

/*
{
  "責務": { "family_label_merge_to_json": "統合の結果を kadoka.family_label_merge.v1 の1行 JSON にし、統合の決定と除外の理由を残す" },
  "引数": { "result": "書き出す統合結果" },
  "戻り値": { "string": "JSON 文字列（改行なし）" },
  "処理": [
    "counts に入力・残した件数・除外件数・群数・対象外件数を書く",
    "kept は各ラベルの label_id・family_id・正準手・品質・版の要約を書く",
    "exclusions は除外理由・代表の label_id と、除外したラベルの全内容（teacher_label_to_json）を書く"
  ],
  "補足": ["除外したラベルの全内容を含むため、統合の前の情報をこの JSON から戻せる"]
}
*/
[[nodiscard]] std::string family_label_merge_to_json(const FamilyLabelMergeResult& result);

} // namespace kadoka::othello
