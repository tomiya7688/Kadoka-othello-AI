#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kTeacherLabelFormat = "kadoka.teacher_label.v1";

/*
{
  "責務": { "TeacherQuality": "教師ラベルの品質階層を表す。小さい値ほど強い教師である" },
  "補足": [
    "T0 Exact: 完全読みが全候補を終えた結果",
    "T1 StrongDeterministic: 深い決定的探索（完了深さ・PV・安定性が必要。本単位では割り当てない）",
    "T2 StrongEnsemble: 2つ以上の合法なエンジン評価の集約",
    "T3 SingleEngine: 合法なエンジン評価が1つだけ",
    "T4 OutcomeOnly: エンジン評価がなく、対局結果だけに頼る弱い教師"
  ]
}
*/
enum class TeacherQuality {
    T0Exact = 0,
    T1StrongDeterministic = 1,
    T2StrongEnsemble = 2,
    T3SingleEngine = 3,
    T4OutcomeOnly = 4,
};

/*
{
  "責務": { "TeacherLabelCandidate": "教師ラベル内の1手の集約値を保持する" },
  "フィールド": {
    "move": "対象の手",
    "engine_count": "この手を評価した評価元の数（T0 は完全読み1件）",
    "value": "評価値の平均。尺度が採用基準と違う値・不正な値は含めない",
    "value_stddev": "評価元間の標準偏差（母集団）。評価値が2件未満なら空。不一致を潰さないための値",
    "q": "Q値の平均。無ければ空",
    "regret": "teacher_best の値から value を引いた差。最善手は 0",
    "policy_target": "候補の方策を合計1に正規化した目標。方策が無い、または合計が0なら空",
    "rank": "value の降順での順位（1始まり・同値は同順位）。value が無ければ空"
  }
}
*/
struct TeacherLabelCandidate {
    Position move{};
    std::size_t engine_count{};
    std::optional<double> value;
    std::optional<double> value_stddev;
    std::optional<double> q;
    std::optional<double> regret;
    std::optional<double> policy_target;
    std::optional<std::size_t> rank;
};

/*
{
  "責務": { "TeacherLabelHistoryEntry": "昇格の前に存在していた教師ラベルの要約を保持する" },
  "補足": [
    "過去のラベルは上書きせず、履歴として残す",
    "候補の全内容は親ラベルの artifact（label_id で参照）に残す"
  ]
}
*/
struct TeacherLabelHistoryEntry {
    int label_version{1};
    std::string label_id;
    TeacherQuality quality{TeacherQuality::T4OutcomeOnly};
    bool exact{false};
    std::optional<Position> selected_move;
};

/*
{
  "責務": { "TeacherLabel": "1局面の教師ラベルを、品質・候補別の派生値・昇格履歴とともに保持する" },
  "フィールド": {
    "label_id": "このラベルの識別子",
    "label_version": "1 から始まる版番号。昇格のたびに1増える",
    "parent_label_id": "昇格元のラベル。初回作成は空",
    "game_id / ply / board_size": "対象局面の識別子。昇格時に同一局面か確認する",
    "family_id": "局面の D4 canonical family の識別子（teacher_label_family_id で作る）。不明な旧ラベルは空。family 単位の分割に使うため、空のラベルは分割できない",
    "quality": "教師の品質（TeacherQuality）",
    "exact": "完全読みの結果なら true",
    "selected_move": "teacher の最善手（teacher_best_set の先頭）。無ければ空",
    "teacher_best_set": "最善値を持つ手の全体。同点を捨てない",
    "best_value": "最善値の ScoreValue（意味・視点・尺度を含む）。無ければ空",
    "final_disc_difference": "T0 のみ。手番側視点の最終石差",
    "candidates": "手ごとの集約値",
    "excluded_value_count": "採用基準（意味・視点・尺度）に合わず捨てた評価値の数",
    "history": "昇格前のラベルの要約（古い順）"
  },
  "補足": [
    "Othello特徴は持たない。教師の値の代替にしない",
    "T4 は候補を持たない",
    "JSON では family_id を10進数の文字列で書く（uint64 は number だと精度を失うため）"
  ]
}
*/
struct TeacherLabel {
    std::string label_id;
    int label_version{1};
    std::optional<std::string> parent_label_id;
    std::string game_id;
    std::size_t ply{};
    std::size_t board_size{};
    std::optional<std::uint64_t> family_id;
    TeacherQuality quality{TeacherQuality::T4OutcomeOnly};
    bool exact{false};
    std::optional<Position> selected_move;
    std::vector<Position> teacher_best_set;
    std::optional<ScoreValue> best_value;
    std::optional<int> final_disc_difference;
    std::vector<TeacherLabelCandidate> candidates;
    std::size_t excluded_value_count{};
    std::vector<TeacherLabelHistoryEntry> history;
};

/*
{
  "責務": { "teacher_quality_name": "教師の品質を artifact 用の固定文字列へ変換する" },
  "引数": { "quality": "変換する品質" },
  "戻り値": { "string_view": "T0_exact などの固定文字列" }
}
*/
[[nodiscard]] std::string_view teacher_quality_name(
    TeacherQuality quality) noexcept;

/*
{
  "責務": { "build_teacher_label": "relabel 記録から教師ラベルを作り、候補ごとに regret・policy・rank を派生する" },
  "引数": {
    "record": "入力となる relabel 記録。exact が完了していれば T0 を優先する",
    "label_id": "作成するラベルの識別子。空は不可",
    "family_id": "局面の family_id（teacher_label_family_id で作る）。盤面を持たない record からは決められないため呼び出し側が渡す。不明なら空"
  },
  "戻り値": { "TeacherLabel": "品質・候補の派生値・最善手を含むラベル" },
  "処理": [
    "family_id をそのままラベルへ入れる（record からは導出しない）",
    "exact が完了し候補があれば T0 とし、完全読みの候補だけを使う",
    "そうでなければ合法なエンジン結果の数で T2（2件以上）・T3（1件）・T4（0件）を決める",
    "評価値は最初に見つかった値の意味・視点・尺度に合うものだけを採用する",
    "手ごとに評価元の平均を取り、評価元間の標準偏差を残す",
    "最善値から regret を、値の降順から rank を、方策を正規化した policy_target を作る"
  ],
  "エラー": "label_id が空なら std::invalid_argument",
  "補足": [
    "T1 は完了深さ・PV・安定性が必要なため、本関数では割り当てない",
    "不正な値（NaN・無限大・負の方策）は採用せず、excluded_value_count や欠損で表す"
  ]
}
*/
[[nodiscard]] TeacherLabel build_teacher_label(
    const RelabelRecord& record,
    std::string label_id,
    std::optional<std::uint64_t> family_id = std::nullopt);

/*
{
  "責務": { "teacher_label_family_id": "局面から D4 canonical family の family_id を作る。教師ラベルの family_id に使う" },
  "処理": [
    "make_position_identity で規則・手番・盤面から局面の同一性を作る",
    "make_canonical_family の family_id を返す（8対称形は同じ値になる）"
  ],
  "引数": {
    "board": "正方形の盤面",
    "side_to_move": "手番（色の入れ替えは別の family になる）",
    "rules": "勝敗規則の識別子"
  },
  "戻り値": { "uint64_t": "family_id。同じ family なら同じ値" },
  "エラー": { "std::invalid_argument": "盤面が正方形でない時（make_canonical_family と同じ）" }
}
*/
[[nodiscard]] std::uint64_t teacher_label_family_id(
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules);

/*
{
  "責務": { "upgrade_teacher_label": "既存の教師ラベルより強い教師へ昇格し、版と履歴を付けて新しいラベルを返す" },
  "引数": {
    "parent": "昇格元のラベル。変更しない",
    "stronger": "昇格先として作ったラベル（品質が親より高いこと）",
    "label_id": "新しいラベルの識別子。空は不可"
  },
  "戻り値": { "TeacherLabel": "版が1増え、親の要約を history の末尾に持つラベル。family_id は昇格先が空なら親から引き継ぐ" },
  "エラー": [
    "品質が親以上なら std::invalid_argument（T0 の上書きや同格の置換を防ぐ）",
    "game_id・ply・board_size が親と違えば std::invalid_argument",
    "両方に family_id があり値が違えば std::invalid_argument（別の局面の系譜を混ぜない）",
    "label_id が空なら std::invalid_argument"
  ]
}
*/
[[nodiscard]] TeacherLabel upgrade_teacher_label(
    const TeacherLabel& parent,
    TeacherLabel stronger,
    std::string label_id);

/*
{
  "責務": { "teacher_label_to_json": "教師ラベルを kadoka.teacher_label.v1 の1行 JSON 文字列にする" },
  "引数": { "label": "書き出すラベル" },
  "戻り値": { "string": "JSON 文字列（改行なし）" }
}
*/
[[nodiscard]] std::string teacher_label_to_json(const TeacherLabel& label);

/*
{
  "責務": { "teacher_label_from_json": "kadoka.teacher_label.v1 の1行 JSON から教師ラベルを読む。family_id の無い旧形式も読める" },
  "処理": [
    "parse_json_strict で厳密に読み、format が kadoka.teacher_label.v1 であることを確かめる",
    "family_id は無い項目と null を空（旧形式・不明）として読む。文字列なら10進数として読む",
    "その他の項目は型と範囲を確かめて読む。未知の項目は無視する"
  ],
  "引数": { "text": "teacher_label_to_json が書いた1行の JSON 文字列" },
  "戻り値": { "TeacherLabel": "読んだラベル。teacher_label_to_json で書き直すと同じ文字列になる" },
  "エラー": { "std::invalid_argument": "JSON が不正、format が違う、項目の型や範囲が違う、family_id が数字でも10進数でもない時" },
  "補足": ["family_id が無い旧ラベルは family_id が空のまま読み、family 単位の分割には使えない（assign_teacher_label_splits が拒否する）"]
}
*/
[[nodiscard]] TeacherLabel teacher_label_from_json(std::string_view text);

/*
{
  "責務": { "assign_teacher_label_splits": "教師ラベルの family_id から、同じ family を同じ側へ入れる分割を決める" },
  "処理": [
    "各ラベルの family_id を取り出し、assign_family_splits に渡す",
    "結果は入力と同じ順で、各ラベルが入る側を返す"
  ],
  "引数": {
    "labels": "分割するラベル。全件に family_id が必要",
    "rule": "分割規則（seed と validation の比率）"
  },
  "戻り値": { "std::vector<FamilySplitSide>": "入力と同じ順の、各ラベルが入る側" },
  "エラー": { "std::invalid_argument": "family_id の無いラベル（旧形式や不明な局面）が1件でもある時。family を決められないまま分割しない" },
  "補足": ["検査は require_no_cross_split_families に、family_id と返された側を渡して行う"]
}
*/
[[nodiscard]] std::vector<FamilySplitSide> assign_teacher_label_splits(
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule);

}  // namespace kadoka::othello
