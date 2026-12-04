#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/family_split.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

inline constexpr const char* kTeacherLabelFormat = "kadoka.teacher_label.v1";

// T1 に必要な最小の完了深さ（反復深化で、この深さの反復まで完了していること）
inline constexpr std::uint32_t kT1MinCompletedDepth = 10;
// T1 に必要な安定深さ数（最終深さから末尾へ、最善手が最終と同じ深さの連続数）
inline constexpr std::uint32_t kT1MinStableDepthCount = 3;

/*
{
  "責務": { "TeacherQuality": "教師ラベルの品質階層を表す。小さい値ほど強い教師である" },
  "補足": [
    "T0 Exact: 完全読みが全候補を終えた結果",
    "T1 StrongDeterministic: 深い決定的探索（完了深さ・PV・安定性が必要。build_strong_teacher_label で割り当てる）",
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
  "責務": { "StrongSearchDepthEntry": "反復深化の1深さぶんの結果（完了した反復だけ）を保持する" },
  "フィールド": {
    "depth": "完了した反復の深さ（1始まり・連続）",
    "best_move": "この深さで最善とした手",
    "pv": "この深さの主要変化。先頭は best_move と同じであること",
    "nodes": "この深さを完了した時点の累計ノード数。計測できなければ空"
  }
}
*/
struct StrongSearchDepthEntry {
    std::uint32_t depth{};
    Position best_move{};
    std::vector<Position> pv;
    std::optional<std::uint64_t> nodes;
};

/*
{
  "責務": { "StrongSearchRootValue": "最終深さで評価した1手の値と境界を保持する" },
  "フィールド": {
    "move": "対象の手",
    "value": "評価値（意味・視点・尺度を含む）",
    "lower_bound": "値の下限。T1 では必須",
    "upper_bound": "値の上限。T1 では必須"
  }
}
*/
struct StrongSearchRootValue {
    Position move{};
    ScoreValue value;
    std::optional<double> lower_bound;
    std::optional<double> upper_bound;
};

/*
{
  "責務": { "StrongSearchRecord": "決定的な反復深化探索の記録（深さごとの結果と最終深さの根の値）を保持する" },
  "フィールド": {
    "depths": "完了した反復の結果。浅い順に並べ、深さは1から連続すること。途中で止まった反復は入れない",
    "root_values": "最終深さで評価した全候補の値と境界"
  },
  "補足": ["完了深さは depths の最後の深さになる"]
}
*/
struct StrongSearchRecord {
    std::vector<StrongSearchDepthEntry> depths;
    std::vector<StrongSearchRootValue> root_values;
};

/*
{
  "責務": { "StrongSearchSummary": "T1 と判定した探索から、ラベルに残す要約を保持する" },
  "フィールド": {
    "completed_depth": "完了した最後の反復の深さ",
    "best_move": "最終深さの最善手",
    "pv": "最終深さの主要変化",
    "nodes": "最終深さを完了した時点の累計ノード数",
    "stable_depth_count": "最終深さから末尾へ続く、最善手が最終と同じ深さの数（安定深さ数）",
    "score_gap": "最終深さで最善手と次善手（別の手）の値の差。候補が1手だけなら空",
    "best_lower_bound": "最善手の値の下限",
    "best_upper_bound": "最善手の値の上限"
  }
}
*/
struct StrongSearchSummary {
    std::uint32_t completed_depth{};
    Position best_move{};
    std::vector<Position> pv;
    std::uint64_t nodes{};
    std::uint32_t stable_depth_count{};
    std::optional<double> score_gap;
    double best_lower_bound{};
    double best_upper_bound{};
};

// T1 の判定結果。Accepted 以外は T1 にせず、T2/T3/T4 へ戻す理由になる
enum class StrongSearchVerdict {
    Accepted,             // T1 として採用する
    NoDepth,              // 完了した深さが無い
    DepthNotContiguous,   // 深さが1から連続していない
    DepthTooShallow,      // 完了深さが kT1MinCompletedDepth 未満
    BestMoveUnstable,     // 安定深さ数が kT1MinStableDepthCount 未満（深さで最善手が反転した）
    PvInvalid,            // 最終深さの PV が空、または先頭が最善手と違う
    NodesMissing,         // 最終深さの累計ノード数が無い
    RootValuesIncomplete, // 根の値が欠ける・境界が不完全・尺度が違う・最善手が最大でない
};

/*
{
  "責務": { "StrongSearchJudgement": "T1 判定の結果（判定理由と、採用時の要約）を保持する" },
  "フィールド": {
    "verdict": "判定結果",
    "summary": "Accepted の時だけ要約を持つ。それ以外は空"
  }
}
*/
struct StrongSearchJudgement {
    StrongSearchVerdict verdict{StrongSearchVerdict::NoDepth};
    std::optional<StrongSearchSummary> summary;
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
    "canonical_transform": "元の局面から正準形へ移した対称変換（with_canonical_position で入る）。family が無い時は空。JSON では identity・rotate90 などの識別子で書く",
    "canonical_move": "selected_move を canonical_transform で正準形へ写した手。selected_move か canonical_transform が無い時は空。逆写像で元の手に戻せる",
    "quality": "教師の品質（TeacherQuality）",
    "exact": "完全読みの結果なら true",
    "selected_move": "teacher の最善手（teacher_best_set の先頭）。無ければ空",
    "teacher_best_set": "最善値を持つ手の全体。同点を捨てない",
    "best_value": "最善値の ScoreValue（意味・視点・尺度を含む）。無ければ空",
    "final_disc_difference": "T0 のみ。手番側視点の最終石差",
    "candidates": "手ごとの集約値",
    "excluded_value_count": "採用基準（意味・視点・尺度）に合わず捨てた評価値の数",
    "strong_search": "T1 の時だけ、完了深さ・PV・ノード数・安定深さ数などの要約。他の品質では空",
    "history": "昇格前のラベルの要約（古い順）"
  },
  "補足": [
    "Othello特徴は持たない。教師の値の代替にしない",
    "T4 は候補を持たない",
    "T1 は strong_search を必ず持つ（無い T1 は読めない）",
    "JSON では family_id を10進数の文字列で書く（uint64 は number だと精度を失うため）",
    "canonical_move があるなら canonical_transform と selected_move が必要で、canonical_move は selected_move を canonical_transform で写した値と一致する（読み込み時に検査する）"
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
    std::optional<BoardSymmetry> canonical_transform;
    std::optional<Position> canonical_move;
    TeacherQuality quality{TeacherQuality::T4OutcomeOnly};
    bool exact{false};
    std::optional<Position> selected_move;
    std::vector<Position> teacher_best_set;
    std::optional<ScoreValue> best_value;
    std::optional<int> final_disc_difference;
    std::vector<TeacherLabelCandidate> candidates;
    std::size_t excluded_value_count{};
    std::optional<StrongSearchSummary> strong_search;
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
    "T1 は完了深さ・PV・安定性が必要なため、本関数では割り当てない（build_strong_teacher_label を使う）",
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
  "責務": { "judge_strong_search": "決定的な反復深化探索の記録から、T1 と認めるかを判定する（純粋関数）" },
  "処理": [
    "深さが1から連続しているか確かめる",
    "完了深さが kT1MinCompletedDepth 以上か確かめる",
    "末尾から最善手が最終と同じ深さを数え、kT1MinStableDepthCount 以上か確かめる（安定深さ数）",
    "最終深さの PV が空でなく、先頭が最善手と同じか確かめる",
    "最終深さの累計ノード数が計測されているか確かめる",
    "最終深さの根の値が全て有限で、境界（下限・上限）を持ち、値が境界の中にあり、尺度が揃い、手が重複せず、最善手が最大値か確かめる",
    "score gap は最善手と別の手の最大値との差とする（候補が1手だけなら空）"
  ],
  "引数": { "search": "判定する探索の記録" },
  "戻り値": { "StrongSearchJudgement": "判定結果。Accepted の時だけ要約を持つ" },
  "副作用": "なし",
  "補足": ["判定は盤面を使わない。合法性は RelabelRecord 側の情報と合わせて上位で扱う"]
}
*/
[[nodiscard]] StrongSearchJudgement judge_strong_search(
    const StrongSearchRecord& search);

/*
{
  "責務": { "build_strong_teacher_label": "完全読みが無く、探索が T1 と認められる時だけ T1 のラベルを作り、それ以外は build_teacher_label へ戻す" },
  "処理": [
    "exact が完了し候補があれば、build_teacher_label の T0 をそのまま返す（T0 を優先する）",
    "judge_strong_search が Accepted なら T1 とし、候補は最終深さの根の値だけから作る（エンジン結果は使わない）",
    "T1 の代表手は最善手とし、最善値の同点集合に含まれる時だけ採用する",
    "要約は strong_search に残す",
    "T1 と認められなければ build_teacher_label（T2・T3・T4）を返す"
  ],
  "引数": {
    "record": "relabel 記録。exact の完了判定に使う",
    "search": "決定的な反復深化探索の記録",
    "label_id": "作成するラベルの識別子。空は不可",
    "family_id": "局面の family_id。不明なら空"
  },
  "戻り値": { "TeacherLabel": "T0・T1・T2・T3・T4 のいずれかのラベル" },
  "エラー": "label_id が空なら std::invalid_argument（build_teacher_label と同じ）",
  "補足": ["T1 の候補の評価元は1つの探索なので、engine_count は1になる"]
}
*/
[[nodiscard]] TeacherLabel build_strong_teacher_label(
    const RelabelRecord& record,
    const StrongSearchRecord& search,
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
  "責務": { "with_canonical_position": "教師ラベルに family_id・正準形への対称変換・正準手を付ける" },
  "処理": [
    "label.family_id が既にあり family.family_id と違えば拒否する",
    "family_id と canonical_transform（family.transform_from_raw）を入れる",
    "selected_move があれば map_move_to_canonical で正準手を作り canonical_move に入れる。無ければ空にする"
  ],
  "引数": {
    "label": "付与するラベル。盤面の大きさは board_size を使う",
    "family": "元の局面の make_canonical_family の結果"
  },
  "戻り値": { "TeacherLabel": "正準形の情報を付けたラベル" },
  "エラー": { "std::invalid_argument": "label.family_id と family.family_id が違う時。または着手が盤面の外にある時" },
  "補足": ["正準手は元の手から一意に決まる。逆写像 map_move_from_canonical で元の手へ戻せる"]
}
*/
[[nodiscard]] TeacherLabel with_canonical_position(TeacherLabel label, const CanonicalFamily& family);

/*
{
  "責務": { "upgrade_teacher_label": "既存の教師ラベルより強い教師へ昇格し、版と履歴を付けて新しいラベルを返す" },
  "引数": {
    "parent": "昇格元のラベル。変更しない",
    "stronger": "昇格先として作ったラベル（品質が親より高いこと）",
    "label_id": "新しいラベルの識別子。空は不可"
  },
  "戻り値": { "TeacherLabel": "版が1増え、親の要約を history の末尾に持つラベル。family_id は昇格先が空なら親から引き継ぐ。family_id が同じ時は正準形の変換も親から引き継ぎ、正準手は昇格先の selected_move から作り直す" },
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

/*
{
  "責務": { "StrongSearchTraceIteration": "探索が1反復ぶんを書き出した結果を保持する。完了した反復と、途中で止まった反復の両方を書ける" },
  "フィールド": {
    "depth": "反復の深さ（1始まり）",
    "best_move": "この反復で最善とした手",
    "pv": "この反復の主要変化。先頭は best_move と同じであること",
    "nodes": "この反復を終えた時点の累計ノード数。計測できなければ空",
    "completed": "反復が最後まで完了したなら true。止まった反復は false",
    "root_values": "この反復で評価した全候補の値と境界。完了した最後の反復の値だけを T1 に使う"
  },
  "補足": ["止まった反復（completed が false）は StrongSearchRecord に入れない。その結果、途中で止まった反復の前後で深さが連続しなければ T1 にならない"]
}
*/
struct StrongSearchTraceIteration {
    std::uint32_t depth{};
    Position best_move{};
    std::vector<Position> pv;
    std::optional<std::uint64_t> nodes;
    bool completed{false};
    std::vector<StrongSearchRootValue> root_values;
};

/*
{
  "責務": { "StrongSearchTrace": "決定的な反復深化探索が深さごとに書き出した記録の入力型。StrongSearchRecord へ変換して T1 の判定に渡す" },
  "フィールド": {
    "iterations": "探索が開始した順（浅い順）の反復の記録。途中で止まった反復も含めてよい"
  }
}
*/
struct StrongSearchTrace {
    std::vector<StrongSearchTraceIteration> iterations;
};

/*
{
  "責務": { "strong_search_record_from_trace": "探索の深さごとの記録から、T1 の判定に使う StrongSearchRecord を作る（純粋関数）" },
  "処理": [
    "completed が真の反復だけを depths に入れる（PV・最善手・ノード数をそのまま写す）",
    "root_values は最後に完了した反復の値を使う（最終深さの根の値）",
    "完了した反復が無ければ、空の記録を返す（judge_strong_search は NoDepth とする）"
  ],
  "引数": { "trace": "探索が書き出した深さごとの記録" },
  "戻り値": { "StrongSearchRecord": "判定に渡す記録。途中で止まった反復は含まない" },
  "副作用": "なし",
  "補足": ["途中で止まった反復を飛ばしても、前後の完了した反復が連続しなければ judge_strong_search が DepthNotContiguous で拒否する"]
}
*/
[[nodiscard]] StrongSearchRecord strong_search_record_from_trace(const StrongSearchTrace& trace);

/*
{
  "責務": { "build_strong_teacher_label_from_trace": "探索の深さごとの記録から教師ラベルを作る。T1 の条件を満たさなければ T2・T3・T4 へ戻す" },
  "処理": [
    "strong_search_record_from_trace で判定用の記録へ変換する",
    "build_strong_teacher_label に渡し、exact の T0 優先と T1 の判定を既存の規則どおりに行う"
  ],
  "引数": {
    "record": "relabel 記録。exact の完了判定とエンジン結果による T2・T3・T4 に使う",
    "trace": "探索が書き出した深さごとの記録",
    "label_id": "作成するラベルの識別子。空は不可",
    "family_id": "局面の family_id。不明なら空"
  },
  "戻り値": { "TeacherLabel": "T0・T1・T2・T3・T4 のいずれかのラベル" },
  "エラー": "label_id が空なら std::invalid_argument（build_strong_teacher_label と同じ）",
  "副作用": "なし",
  "補足": ["探索の入力経路を1つにまとめるための接続。探索エンジン自体の呼び出しは含まない"]
}
*/
[[nodiscard]] TeacherLabel build_strong_teacher_label_from_trace(
    const RelabelRecord& record,
    const StrongSearchTrace& trace,
    std::string label_id,
    std::optional<std::uint64_t> family_id = std::nullopt);

/*
{
  "責務": { "TeacherLabelSplitArtifact": "family 単位で分割した教師ラベルの書き出し内容を、train と validation の別々の JSON Lines として保持する" },
  "フィールド": {
    "train_jsonl": "train 側のラベルの JSON Lines（teacher_label_to_json の1行ずつ、入力と同じ順）",
    "validation_jsonl": "validation 側のラベルの JSON Lines（同上）",
    "split_manifest": "分割の規則と件数の kadoka.family_split.v1 の1行 JSON",
    "relabel_history_line": "派生 Entry の relabel_history に残す1行（kadoka.family_split.v1 の要点）",
    "train_label_count": "train 側のラベル数",
    "validation_label_count": "validation 側のラベル数",
    "train_family_count": "train 側の family 数（重複を除く）",
    "validation_family_count": "validation 側の family 数（重複を除く）"
  },
  "補足": ["側ごとに別の文字列にするため、学習と評価の混入を文字列の段階で防ぐ"]
}
*/
struct TeacherLabelSplitArtifact {
    std::string train_jsonl;
    std::string validation_jsonl;
    std::string split_manifest;
    std::string relabel_history_line;
    std::size_t train_label_count{};
    std::size_t validation_label_count{};
    std::size_t train_family_count{};
    std::size_t validation_family_count{};
};

/*
{
  "責務": { "build_family_split_teacher_artifact": "局面単位の教師ラベルを family 単位で train と validation に分け、書き出し内容を作る（書き出し経路の既定）" },
  "処理": [
    "assign_teacher_label_splits で各ラベルの側を決める（family_id の無いラベルは拒否する）",
    "require_no_cross_split_families で跨がりが無いことを確認する（あれば拒否する）",
    "各ラベルを teacher_label_to_json で1行にし、その側の JSON Lines へ入力と同じ順に追加する",
    "family_split_to_json で分割の記録を作り、relabel_history 用の1行を作る"
  ],
  "引数": {
    "labels": "書き出すラベル。全件に family_id が必要",
    "rule": "分割規則（seed と validation の比率）"
  },
  "戻り値": { "TeacherLabelSplitArtifact": "側ごとの JSON Lines と分割の記録" },
  "エラー": [
    "family_id の無いラベルが1件でもあれば std::invalid_argument",
    "同じ family が両方の側に現れれば std::runtime_error（書き出し内容は返さない）"
  ],
  "副作用": "なし。ファイルへは書かない（呼び出し側が、結果を確かめてから保存する）",
  "補足": [
    "entry 単位の usage（既存の挙動）は変えない。派生 Entry の usage は呼び出し側が従来どおり決める",
    "空の入力は、両側が空の内容と family 数 0 の記録を返す"
  ]
}
*/
[[nodiscard]] TeacherLabelSplitArtifact build_family_split_teacher_artifact(
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule);

}  // namespace kadoka::othello
