#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kRelabelCheckpointFormat = "kadoka.relabel_checkpoint.v2";

// work item の既定の上限（安全側）。position 単位と run 単位で別々に使う
inline constexpr std::uint64_t kDefaultPositionMaxNodes = 1000000;
inline constexpr std::uint64_t kDefaultPositionMaxElapsedMs = 30000;
inline constexpr std::size_t kDefaultPositionMaxEngines = 4;
inline constexpr std::size_t kDefaultPositionFullLegalCap = 32;
inline constexpr std::uint64_t kDefaultPositionExactNodes = 200000;
inline constexpr std::uint64_t kDefaultRunMaxNodes = 100000000;
inline constexpr std::uint64_t kDefaultRunMaxElapsedMs = 3600000;
inline constexpr std::size_t kDefaultRunMaxEngines = 4;
inline constexpr std::size_t kDefaultRunFullLegalCap = 1000;
inline constexpr std::uint64_t kDefaultRunExactNodes = 10000000;

/*
{
  "責務": { "WorkKind": "work item の種類を表す。完全読み（exact）とエンジン評価（engine）の2つ" },
  "補足": [
    "exact: 完全読み。消費したノードは exact_nodes にも数える",
    "engine: エンジンによる評価。消費したエンジンは使ったエンジン数に数える"
  ]
}
*/
enum class WorkKind {
    Exact,
    Engine,
};

/*
{
  "責務": { "WorkItem": "再ラベルで1局面に対して行う1件の作業を識別する" },
  "フィールド": {
    "family_id": "局面の正準 family_id（D4 対称の同じ局面は同じ値）",
    "engine_id": "作業に使うエンジン・ソルバーの識別子。'/' と制御文字を含めない",
    "kind": "作業の種類"
  }
}
*/
struct WorkItem {
    std::uint64_t family_id{};
    std::string engine_id;
    WorkKind kind{WorkKind::Engine};
};

/*
{
  "責務": { "WorkItemUsage": "完了した work item が消費した量（ノード数と経過時間）を保持する" },
  "フィールド": {
    "nodes": "消費した累計ノード数",
    "elapsed_ms": "消費した経過時間（ミリ秒）"
  }
}
*/
struct WorkItemUsage {
    std::uint64_t nodes{};
    std::uint64_t elapsed_ms{};
};

/*
{
  "責務": { "WorkBudgetLimits": "position 単位または run 単位の上限を保持する。単位は使う側の範囲で決まる" },
  "フィールド": {
    "max_nodes": "累計ノード数の上限（0 は不可）",
    "max_elapsed_ms": "累計経過時間の上限（ミリ秒・0 は不可）",
    "max_engines": "使ってよいエンジン数の上限（0 は不可）。position 単位は1局面で評価するエンジン数、run 単位は run 全体で使うエンジンの種類数",
    "full_legal_cap": "full-legal（全合法手）を使ってよい上限。position 単位は合法手数の上限、run 単位は full-legal を使う局面数の上限（0 は不可）",
    "exact_nodes": "exact に使うノード数の上限（0 は不可・max_nodes 以下）"
  },
  "補足": ["既定値は安全側の小さめの値。無制限を表す 0 や未設定は受け付けない"]
}
*/
struct WorkBudgetLimits {
    std::uint64_t max_nodes{kDefaultPositionMaxNodes};
    std::uint64_t max_elapsed_ms{kDefaultPositionMaxElapsedMs};
    std::size_t max_engines{kDefaultPositionMaxEngines};
    std::size_t full_legal_cap{kDefaultPositionFullLegalCap};
    std::uint64_t exact_nodes{kDefaultPositionExactNodes};
};

/*
{
  "責務": { "BudgetUsage": "1つの範囲（position か run）で、ここまでに消費した量を保持する" },
  "フィールド": {
    "nodes": "累計ノード数（exact の分を含む）",
    "elapsed_ms": "累計経過時間",
    "engine_ids": "評価に使ったエンジンの識別子の集合（exact は含めない）",
    "exact_nodes": "exact に使った累計ノード数",
    "full_legal_uses": "full-legal を使った回数（position 単位では 0 か 1、run 単位では局面数）"
  }
}
*/
struct BudgetUsage {
    std::uint64_t nodes{};
    std::uint64_t elapsed_ms{};
    std::set<std::string> engine_ids;
    std::uint64_t exact_nodes{};
    std::size_t full_legal_uses{};
};

/*
{
  "責務": { "BudgetVerdict": "予算判定の結果。Allowed 以外は超過した上限の種類を表す" },
  "補足": ["判定は nodes → elapsed → engines → exact → full-legal の順に行い、最初に超えたものを返す"]
}
*/
enum class BudgetVerdict {
    Allowed,
    NodesExceeded,
    ElapsedExceeded,
    EnginesExceeded,
    ExactNodesExceeded,
    FullLegalCapExceeded,
};

/*
{
  "責務": { "CompletedWorkItem": "checkpoint に記録された完了済みの work item と、その消費量・結果の組" },
  "フィールド": {
    "item": "完了した work item",
    "usage": "その work item が消費した量",
    "result_json": "その work item の結果（JSON オブジェクトの文字列）。再開時に記録へ戻すために使う。checkpoint は中身の意味を解釈しない"
  },
  "補足": ["結果を持たない完了は拒否する。結果が無いと、再開側の記録に engine 結果が欠けるため"]
}
*/
struct CompletedWorkItem {
    WorkItem item;
    WorkItemUsage usage;
    std::string result_json;
};

/*
{
  "責務": { "RelabelCheckpoint": "中断再開用の checkpoint。完了済み work item の集合と各消費量を保持する" },
  "フィールド": {
    "run_id": "この checkpoint が属する run の識別子。再開時に一致を確かめる",
    "completed": "完了済みの work item。work item key の昇順で、key は重複しない。各項目は結果（result_json）を持つ"
  },
  "補足": ["同じ work item を2回記録すると拒否する。これにより消費量を二重計上しない"]
}
*/
struct RelabelCheckpoint {
    std::string run_id;
    std::vector<CompletedWorkItem> completed;
};

/*
{
  "責務": { "ResumePlan": "再開時に、実行する work item と再実行しない work item、既に消費した量を分けて保持する" },
  "フィールド": {
    "pending": "未完了で、これから実行する work item（計画の入力順）",
    "skipped": "checkpoint に完了として記録済みで、再実行しない work item（計画の入力順）",
    "carried_usage": "checkpoint の完了済み分の消費量の合計。pending の消費はここに含まれない"
  }
}
*/
struct ResumePlan {
    std::vector<WorkItem> pending;
    std::vector<WorkItem> skipped;
    BudgetUsage carried_usage;
};

/*
{
  "責務": { "validate_work_budget_limits": "上限の値が安全かを確かめる（0 や exact_nodes > max_nodes を拒否する）" },
  "引数": { "limits": "確かめる上限" },
  "エラー": { "std::invalid_argument": "0 の項目がある時、または exact_nodes が max_nodes を超える時" },
  "副作用": "なし"
}
*/
void validate_work_budget_limits(const WorkBudgetLimits& limits);

/*
{
  "責務": { "work_kind_name": "作業の種類を JSON 用の固定文字列へ変換する" },
  "引数": { "kind": "変換する種類" },
  "戻り値": { "string_view": "exact または engine" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string_view work_kind_name(WorkKind kind) noexcept;

/*
{
  "責務": { "budget_verdict_name": "予算判定の結果を表示用の固定文字列へ変換する" },
  "引数": { "verdict": "変換する判定" },
  "戻り値": { "string_view": "allowed・nodes_exceeded・elapsed_exceeded・engines_exceeded・exact_nodes_exceeded・full_legal_cap_exceeded のいずれか" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string_view budget_verdict_name(BudgetVerdict verdict) noexcept;

/*
{
  "責務": { "work_item_key": "work item を一意に識別する決定的な文字列を作る。同じ入力は必ず同じ値になる" },
  "処理": [
    "family_id を10進数で書く",
    "engine_id を続け、区切りの '/' と種類名（exact・engine）を付ける",
    "形式は <family_id>/<engine_id>/<kind>"
  ],
  "引数": { "item": "識別する work item" },
  "戻り値": { "string": "work item key" },
  "エラー": { "std::invalid_argument": "engine_id が空・長すぎる・'/' や制御文字を含む時" },
  "副作用": "なし",
  "補足": ["同じ局面（D4 対称の同じ family）・同じエンジン・同じ種類は同じ key になる"]
}
*/
[[nodiscard]] std::string work_item_key(const WorkItem& item);

/*
{
  "責務": { "charge_work_item": "完了した1件の消費量を、累計（BudgetUsage）へ加える純粋関数" },
  "処理": [
    "nodes と elapsed_ms を加える",
    "kind が exact なら nodes を exact_nodes にも加える",
    "kind が engine なら engine_id を engine_ids に加える"
  ],
  "引数": {
    "usage": "加える前の累計",
    "item": "完了した work item",
    "consumed": "その work item が消費した量"
  },
  "戻り値": { "BudgetUsage": "加えた後の累計" },
  "副作用": "なし",
  "補足": ["この関数は重複を見ない。二重計上を防ぐのは checkpoint の記録と plan_resume の役目"]
}
*/
[[nodiscard]] BudgetUsage charge_work_item(const BudgetUsage& usage, const WorkItem& item, const WorkItemUsage& consumed);

/*
{
  "責務": { "check_budget_usage": "累計の消費量が上限内かを判定する（超過した最初の上限を返す）" },
  "処理": [
    "nodes が max_nodes を超えたら NodesExceeded",
    "elapsed_ms が max_elapsed_ms を超えたら ElapsedExceeded",
    "engine_ids の数が max_engines を超えたら EnginesExceeded",
    "exact_nodes が exact_nodes の上限を超えたら ExactNodesExceeded"
  ],
  "引数": {
    "limits": "上限",
    "usage": "判定する累計"
  },
  "戻り値": { "BudgetVerdict": "Allowed、または超過した上限" },
  "エラー": { "std::invalid_argument": "limits が validate_work_budget_limits で拒否される時" },
  "副作用": "なし"
}
*/
[[nodiscard]] BudgetVerdict check_budget_usage(const WorkBudgetLimits& limits, const BudgetUsage& usage);

/*
{
  "責務": { "check_full_legal_admission": "full-legal（全合法手）を使ってよいかを判定する" },
  "処理": [
    "position 単位の判定として、legal_move_count が full_legal_cap を超えたら FullLegalCapExceeded",
    "run 単位の判定として、full_legal_uses + 1 が run_limits.full_legal_cap を超えたら FullLegalCapExceeded"
  ],
  "引数": {
    "position_limits": "position 単位の上限（full_legal_cap は合法手数の上限）",
    "run_limits": "run 単位の上限（full_legal_cap は局面数の上限）",
    "run_usage": "run 単位のここまでの累計",
    "legal_move_count": "この局面の合法手数"
  },
  "戻り値": { "BudgetVerdict": "Allowed、または FullLegalCapExceeded" },
  "副作用": "なし",
  "補足": ["full-legal は超過時に拒否し、上限を超えたら他の候補モードへ切り替えるかは呼び出し側が決める"]
}
*/
[[nodiscard]] BudgetVerdict check_full_legal_admission(
    const WorkBudgetLimits& position_limits,
    const WorkBudgetLimits& run_limits,
    const BudgetUsage& run_usage,
    std::size_t legal_move_count);

/*
{
  "責務": { "relabel_checkpoint_to_json": "checkpoint を kadoka.relabel_checkpoint.v1 の JSON 文字列にする" },
  "処理": [
    "format・run_id・completed を書く",
    "nodes と elapsed_ms は精度を失わないよう10進数の文字列で書く",
    "family_id も10進数の文字列で書く"
  ],
  "引数": { "checkpoint": "書き出す checkpoint" },
  "戻り値": { "string": "JSON 文字列" },
  "エラー": { "std::invalid_argument": "checkpoint の内容が不正な時（validate_relabel_checkpoint と同じ）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string relabel_checkpoint_to_json(const RelabelCheckpoint& checkpoint);

/*
{
  "責務": { "relabel_checkpoint_from_json": "kadoka.relabel_checkpoint.v1 の JSON 文字列を checkpoint に読む" },
  "処理": [
    "厳密な JSON として読む",
    "format が kadoka.relabel_checkpoint.v1 と一致しなければ拒否する（旧形式・未知の形式を取り違えない）",
    "読んだ内容を validate_relabel_checkpoint で確かめる"
  ],
  "引数": { "text": "読む JSON 文字列" },
  "戻り値": { "RelabelCheckpoint": "読んだ checkpoint" },
  "エラー": { "std::invalid_argument": "JSON が不正、format が違う、項目が欠ける、または内容が不正な時" },
  "副作用": "なし"
}
*/
[[nodiscard]] RelabelCheckpoint relabel_checkpoint_from_json(std::string_view text);

/*
{
  "責務": { "validate_relabel_checkpoint": "checkpoint の内容が再開に使える形かを確かめる" },
  "処理": [
    "run_id が空・長すぎる・制御文字を含むなら拒否する",
    "各 work item の engine_id を work_item_key の規則で確かめる",
    "work item key が重複していれば拒否する（二重計上の原因になるため）",
    "key の昇順に並んでいなければ拒否する"
  ],
  "引数": { "checkpoint": "確かめる checkpoint" },
  "エラー": { "std::invalid_argument": "上の規則に反する時" },
  "副作用": "なし"
}
*/
void validate_relabel_checkpoint(const RelabelCheckpoint& checkpoint);

/*
{
  "責務": { "record_completed_work_item": "完了した work item を checkpoint に記録した新しい checkpoint を返す" },
  "処理": [
    "run_id が checkpoint と一致しなければ拒否する",
    "同じ key が既に記録されていれば拒否する（二重計上を防ぐ）",
    "key の昇順になるよう挿入する"
  ],
  "引数": {
    "checkpoint": "記録する前の checkpoint",
    "run_id": "この work item を実行した run の識別子",
    "item": "完了した work item",
    "usage": "その消費量",
    "result_json": "その work item の結果（JSON オブジェクトの文字列）。空や JSON として不正なら拒否する"
  },
  "戻り値": { "RelabelCheckpoint": "記録した後の checkpoint" },
  "エラー": { "std::invalid_argument": "run_id が違う、既に記録済み、結果が不正、または入力が不正な時" },
  "副作用": "なし（引数は変更しない）"
}
*/
[[nodiscard]] RelabelCheckpoint record_completed_work_item(
    const RelabelCheckpoint& checkpoint,
    std::string_view run_id,
    const WorkItem& item,
    const WorkItemUsage& usage,
    std::string_view result_json);

/*
{
  "責務": { "plan_resume": "再開時に、完了済みを再実行せず、未完了だけを実行する計画と既消費量を求める純粋関数" },
  "処理": [
    "checkpoint の run_id が run_id と一致しなければ拒否する（別の run の checkpoint を混ぜない）",
    "計画の入力（planned）に同じ key が2件あれば拒否する",
    "planned の各 item について、key が checkpoint の完了済みに有れば skipped、無ければ pending に入れる",
    "carried_usage は checkpoint の完了済み分だけを charge_work_item で加えた値にする（pending 分は含めない）"
  ],
  "引数": {
    "checkpoint": "再開に使う checkpoint",
    "run_id": "今回の run の識別子",
    "planned": "今回の run で行う work item の一覧（入力順）"
  },
  "戻り値": { "ResumePlan": "実行する work item・再実行しない work item・既消費量" },
  "エラー": { "std::invalid_argument": "run_id が違う、planned に重複がある、または checkpoint が不正な時" },
  "副作用": "なし",
  "補足": [
    "旧形式や別の run の checkpoint は読み替えず拒否する（安全側）。拒否された時は呼び出し側が checkpoint を使わずに最初から実行する",
    "pending の消費量は実行後に record_completed_work_item で記録されてから計上される"
  ]
}
*/
[[nodiscard]] ResumePlan plan_resume(
    const RelabelCheckpoint& checkpoint,
    std::string_view run_id,
    const std::vector<WorkItem>& planned);

}  // namespace kadoka::othello
