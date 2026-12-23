#pragma once

#include <cstddef>
#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/candidate_coverage.hpp"
#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/engine_benchmark.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/relabel_checkpoint.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "kadoka_othello/teacher_quality.hpp"

namespace kadoka::othello {

// 旧の記録の版（ScoreValue を数値だけで書く）。読み込みのみ受け付け、既定値で変換する（#206）
inline constexpr const char* kRelabelRecordFormatV1 =
    "kadoka.relabel_record.v1";
// 書き出しの版。ScoreValue の意味・視点・確かさ・scale を値と一緒に書く（#206）
inline constexpr const char* kRelabelRecordFormat =
    "kadoka.relabel_record.v2";

enum class RelabelCandidateMode {
    AllLegal,
    TopK,
    // 候補 coverage（full・top-k・policy-top・負例・hard negative）で選んだ手だけを残す
    Coverage,
};

struct RelabelBoardParameters {
    std::size_t board_size{8};
    std::size_t exact_endgame_empty_threshold{12};
};

/*
{
  "責務": { "RelabelCheckpointOptions": "中断再開の設定を保持する。checkpoint_path が空なら無効（既定の挙動は従来どおり）" },
  "フィールド": {
    "checkpoint_path": "checkpoint ファイルのパス。空なら無効。有効な時は work item ごとの上限確認・記録・書き出しを行う",
    "position_limits": "1局面単位の上限（nodes・時間・エンジン数・full-legal の合法手数・exact ノード）",
    "run_limits": "run 単位の上限。既定は kDefaultRunMax* を使う"
  },
  "補足": ["上限値は checkpoint の再開時に変えてよい。run_id は上限値を含まない"]
}
*/
struct RelabelCheckpointOptions {
    std::string checkpoint_path;
    WorkBudgetLimits position_limits{};
    WorkBudgetLimits run_limits{
        kDefaultRunMaxNodes,
        kDefaultRunMaxElapsedMs,
        kDefaultRunMaxEngines,
        kDefaultRunFullLegalCap,
        kDefaultRunExactNodes,
    };
};

/*
{
  "責務": { "RelabelTeacherPlanPolicy": "relabel の実行を計画（plan_relabel_position）で決めるための設定（#205）" },
  "フィールド": {
    "requested_level": "要求する教師レベル。達成できなければ partial として記録する",
    "limits": "1局面の上限（nodes・経過時間・engine 数・full-legal の合法手数・exact ノード）",
    "negative_count": "負例の枠の数（TopKPlusRandomNegatives の見込みに使う）",
    "nodes_per_engine_call": "engine 1 回の呼び出しで見込む nodes",
    "elapsed_ms_per_engine_call": "engine 1 回の呼び出しで見込む経過時間（ミリ秒）",
    "exact_nodes_estimate": "exact 1 局面で見込む nodes"
  },
  "補足": [
    "有効な時は RelabelBudget::candidate_mode を使わず、計画が局面ごとに候補モードを選ぶ",
    "OverBudget の局面は実行せず、抑止した理由（over_budget:上限名）を suppressed_inputs に残す",
    "checkpoint と併用できる。run の指紋に計画の設定と局面ごとの計画（候補モード・教師レベル・見込み）を入れるため、計画が変わった checkpoint は別の run として拒否される（#205）",
    "engine を1つ以上指定する必要がある"
  ]
}
*/
struct RelabelTeacherPlanPolicy {
    TeacherQuality requested_level{TeacherQuality::T2StrongEnsemble};
    WorkBudgetLimits limits{};
    std::size_t negative_count{0};
    std::uint64_t nodes_per_engine_call{1000};
    std::uint64_t elapsed_ms_per_engine_call{1000};
    std::uint64_t exact_nodes_estimate{0};
};

struct RelabelBudget {
    std::size_t max_positions{100};
    std::size_t max_engine_calls{1000};
    std::uint64_t max_exact_nodes{1000000};
    std::uint64_t max_elapsed_ms{30000};
    RelabelCandidateMode candidate_mode{RelabelCandidateMode::AllLegal};
    std::size_t top_k{8};
    // Coverage モードの選択に使う budget。既定の AllLegal・TopK では使わない
    CandidateCoverageBudget coverage_budget{};
    bool enable_exact_endgame{true};
    // 中断再開の設定。既定では無効で、従来どおり動く
    RelabelCheckpointOptions checkpoint{};
    // 再評価計画の理由加点・監査率の設定（#208）。既定値は差替え可能な初期値
    ReanalysisPolicy reanalysis_policy{};
    // source単位・slice単位の件数上限（#208）。既定は無制限
    ReanalysisQuota reanalysis_quota{};
    // 計画（plan_relabel_position）で候補モード・教師レベル・予算を決める設定（#205）。無効（空）なら従来どおり candidate_mode を使う
    std::optional<RelabelTeacherPlanPolicy> teacher_plan{};
    // engine の読み込みと評価の計測（#204）。既定では無効。有効な時は run の前に最初の局面で測る
    bool benchmark_engines{false};
    // 計測で1 engine あたり評価を行う回数（1 以上）
    std::size_t benchmark_repetitions{1};
};

struct RelabelEngineSpec {
    std::string manifest_path;
    std::uint64_t seed{1};
    double rating{1500.0};
    double rating_deviation{350.0};
    std::string search_config;
};

struct RelabelOriginalLabel {
    std::optional<Position> selected_move;
    std::optional<ScoreValue> value;
    std::string source;
};

struct RelabelPosition {
    std::string game_id;
    std::size_t ply{};
    CoreState state;
    RelabelOriginalLabel original_label;
    std::string source_dataset_id;
};

struct RelabelCandidateEvaluation {
    Position move{};
    std::optional<ScoreValue> value;
    std::optional<double> policy;
    std::optional<double> q;
    bool exact{false};
};

struct RelabelEngineResult {
    std::string model_id;
    std::string model_version;
    double rating{1500.0};
    double rating_deviation{350.0};
    std::string search_config;
    std::uint64_t seed{};
    Position selected_move{};
    bool selected_move_legal{false};
    AIMoveMetrics metrics;
    std::vector<RelabelCandidateEvaluation> candidates;
    std::vector<AIDiagnostic> diagnostics;
};

/*
{
  "責務": { "kExactSolverName・kExactSolverVersion": "exact solver の名前と版。provenance と run_id の指紋に入れ、版が違う exact 結果を取り違えないようにする（#207）" },
  "補足": [
    "探索は全幅の alpha-beta minimax（置換表なし）。探索の深さの上限は持たず、ノード上限と締切で打ち切る",
    "版を上げたら kExactSolverVersion を上げる。古い checkpoint の exact 結果は、指紋が変わるため再利用されない"
  ]
}
*/
inline constexpr const char* kExactSolverName = "kadoka-exact-alphabeta";
inline constexpr int kExactSolverVersion = 1;

struct RelabelExactResult {
    bool attempted{false};
    bool completed{false};
    bool budget_exhausted{false};
    std::uint64_t nodes{};
    std::optional<Position> selected_move;
    std::optional<int> final_disc_difference;
    std::vector<RelabelCandidateEvaluation> candidates;
};

/*
{
  "責務": { "exact_wdl_from_difference": "終局の石差（手番側の視点）から勝敗の名前を求める（#207）" },
  "引数": { "final_disc_difference": "手番側の石差（正は勝ち、0 は引き分け、負は負け）" },
  "戻り値": { "string": "win・draw・loss のいずれか" },
  "副作用": "なし",
  "補足": ["記録の exact の wdl は石差から決まる派生値。読み戻し時に石差と照合し、違えば拒否する"]
}
*/
[[nodiscard]] std::string exact_wdl_from_difference(int final_disc_difference);

struct RelabelBoardAnalysis {
    std::size_t legal_move_count{};
    std::size_t opponent_legal_move_count{};
    std::size_t potential_mobility_self{};
    std::size_t potential_mobility_opponent{};
    std::size_t frontier_self{};
    std::size_t frontier_opponent{};
    std::size_t stable_corner_self{};
    std::size_t stable_corner_opponent{};
    std::size_t empty_count{};
    int mobility_difference{};
    int potential_mobility_difference{};
    int frontier_difference{};
    int stable_corner_difference{};
    int corner_availability_difference{};
    int parity{};
};

struct RelabelDisagreement {
    double move_disagreement{};
    double selected_value_stddev{};
    std::size_t distinct_selected_moves{};
};

struct RelabelDerivedLabel {
    std::optional<Position> selected_move;
    std::optional<ScoreValue> value;
    bool exact{false};
    std::string source;
};

/*
{
  "責務": {
    "RelabelRecord": "1局面の再ラベル記録。engine の結果・exact の結果・導出した after label と、その来歴を保持する"
  },
  "フィールド": {
    "engine_set_complete": "全 engine の結果が揃っているか。engine の上限・読み込み失敗などで一部しか揃わない時は false。false の時は通常の after label（engine 由来）を作らない（#51）",
    "disagreement": "engine_set_complete が false の時は一部の engine だけから計算した値で、完全な食い違いではない"
  },
  "補足": [
    "engine_set_complete が false でも、完全読みが完了していれば exact 由来の after label は作る（完全読みは engine 順に依存しない）",
    "engine_set_complete を持たない旧い記録は、読み戻し時に true とみなす（旧い記録が partial かどうかは判定できない）"
  ]
}
*/
struct RelabelRecord {
    std::string game_id;
    std::size_t ply{};
    std::size_t board_size{};
    Player side_to_move{Player::Black};
    std::string source_dataset_id;
    RelabelOriginalLabel before;
    ConfidenceEstimate confidence_before;
    RelabelBoardAnalysis board_analysis;
    std::vector<Position> legal_moves;
    std::vector<RelabelEngineResult> engines;
    // 全 engine の結果が揃っていれば true。上限や読み込み失敗で一部だけなら false（#51）
    bool engine_set_complete{true};
    RelabelDisagreement disagreement;
    RelabelExactResult exact;
    RelabelDerivedLabel after;
    std::vector<std::string> provenance;
};

struct RelabelInput {
    RelabelPosition position;
    ConfidenceSample confidence;
};

/*
{
  "責務": { "RelabelSuppressedInput": "重複などの理由で再評価から外した入力の記録を保持する（#208）" },
  "フィールド": {
    "input_index": "入力配列での位置",
    "game_id": "外した入力の対局識別子",
    "ply": "外した入力の手数",
    "reason": "外した理由（duplicate_game_ply: 同じ (game_id, ply) の2件目以降）"
  },
  "補足": ["同じ (game_id, ply) の入力は最初の1件だけを残し、以降は選ばず本記録に残す"]
}
*/
struct RelabelSuppressedInput {
    std::size_t input_index{};
    std::string game_id;
    std::size_t ply{};
    std::string reason;
};

/*
{
  "責務": { "RelabelEngineFailure": "読み込みに失敗した engine の記録を保持する（#204）" },
  "フィールド": {
    "engine_id": "失敗した engine の manifest の id",
    "engine_version": "失敗した engine の manifest の version",
    "reason": "読み込みに失敗した理由"
  },
  "補足": ["失敗は run 全体を止めず、他の engine の結果は残す"]
}
*/
struct RelabelEngineFailure {
    std::string engine_id;
    std::string engine_version;
    std::string reason;
};

/*
{
  "責務": {
    "RelabelBatchResult": "再ラベルの結果。記録・上限の到達状況と、checkpoint の状態を保持する"
  },
  "フィールド": {
    "records": "今回の run で出力する記録",
    "selected_positions": "選ばれた局面数（サンプラーが選んだ件数。実行できたかは別）",
    "started_positions": "処理に入った局面数（engine・exact の実行を始めた局面。上限で1件も始められなければ含まれない）",
    "completed_positions": "engine の結果が全て揃って記録した局面数（engine_set_complete が true）",
    "partial_positions": "engine の結果が一部しか揃わず、通常の after label を作らずに記録した局面数（engine_set_complete が false）（#51）",
    "engine_calls": "エンジンの呼び出し回数",
    "exact_nodes": "exact に使ったノード数",
    "engine_budget_exhausted": "エンジン呼び出しの上限に達したか",
    "elapsed_budget_exhausted": "経過時間の上限に達したか",
    "exact_node_budget_exhausted": "exact ノードの上限に達したか",
    "checkpoint_status": "disabled・fresh・resumed・restarted_after_invalid_checkpoint のいずれか",
    "checkpoint_run_id": "今回の run の識別子",
    "checkpoint_rejection": "旧 checkpoint を読めなかった理由",
    "skipped_work_items": "再実行しなかった完了済みの work item 数",
    "completed_work_items": "今回完了し記録した work item 数",
    "work_usage": "再開前からの分を含む run 全体の消費量（checkpoint 有効時のみ）",
    "budget_stop_reason": "run 全体の上限で打ち切った時の超過した上限名。無ければ空",
    "engine_failures": "読み込みに失敗した engine の一覧（engine ごとに1件）",
    "engine_package_loads": "engine の package を読み込んだ回数（run 中に engine ごとに1回）",
    "engine_package_reuses": "読み込み済みの package を再利用した回数",
    "suppressed_inputs": "重複などで再評価から外した入力の一覧（#208）",
    "reanalysis_plan_json": "再評価計画の provenance 付き JSON（理由・推定値・枠の段階）（#208）",
    "plan_telemetry": "teacher_plan 有効時の、見込みと実績の合計（無効時は空の値）（#205）",
    "engine_benchmark": "benchmark_engines 有効時の engine ごとの読み込みと評価の計測（無効時は空）（#204）"
  },
  "補足": [
    "checkpoint が無効な時、checkpoint_status は disabled で、他の checkpoint 関連の欄は空または 0"
  ]
}
*/
struct RelabelBatchResult {
    std::vector<RelabelRecord> records;
    std::size_t selected_positions{};
    // 処理に入った局面数・engine の結果が揃った局面数・一部しか揃わなかった局面数（#51）
    std::size_t started_positions{};
    std::size_t completed_positions{};
    std::size_t partial_positions{};
    std::size_t engine_calls{};
    std::uint64_t exact_nodes{};
    bool engine_budget_exhausted{false};
    bool elapsed_budget_exhausted{false};
    bool exact_node_budget_exhausted{false};
    // 以下は checkpoint が有効な時だけ意味を持つ
    // checkpoint の状態: disabled・fresh・resumed・restarted_after_invalid_checkpoint のいずれか
    std::string checkpoint_status{"disabled"};
    std::string checkpoint_run_id;
    // 旧 checkpoint を読めなかった理由（restarted の時のみ）
    std::string checkpoint_rejection;
    // checkpoint に完了として残っていたため、今回は再実行しなかった work item の数
    std::size_t skipped_work_items{};
    // 今回の run で完了し記録した work item の数
    std::size_t completed_work_items{};
    // 再開前からの分を含む、run 全体の消費量
    BudgetUsage work_usage;
    // run 全体の上限に達して打ち切った時の超過した上限名（budget_verdict_name）。打ち切りが無ければ空
    std::string budget_stop_reason;
    // 読み込みに失敗した engine。結果からは除くが、run は続ける（#204）
    std::vector<RelabelEngineFailure> engine_failures;
    // engine の package の読み込みと再利用の回数（#204）
    std::size_t engine_package_loads{};
    std::size_t engine_package_reuses{};
    // 重複などで再評価から外した入力。理由は RelabelSuppressedInput::reason に残す（#208）
    std::vector<RelabelSuppressedInput> suppressed_inputs;
    // 再評価計画の provenance 付き JSON（plan_reanalysis_queue の結果）。計画が空の時は空文字（#208）
    std::string reanalysis_plan_json;
    // teacher_plan を有効にした時の、局面ごとの見込みと実績の合計（#205）
    RelabelCostTelemetry plan_telemetry;
    // benchmark_engines を有効にした時の engine ごとの読み込みと評価の計測（#204）。無効なら空
    EngineBenchmarkReport engine_benchmark;
};

/*
{
  "責務": { "check_relabel_input": "1件の relabel 入力が有効かを検査する（CLI が1件ずつ読む時に使う）（#209）" },
  "引数": { "input": "検査する入力" },
  "戻り値": "なし",
  "エラー": "入力が不正な時は std::invalid_argument"
}
*/
void check_relabel_input(const RelabelInput& input);

[[nodiscard]] RelabelPosition make_relabel_position(
    const BoardStateRecord& state,
    RelabelOriginalLabel original_label = {},
    std::string source_dataset_id = {});

[[nodiscard]] std::vector<RelabelBoardParameters>
default_relabel_board_parameters();

[[nodiscard]] RelabelBoardAnalysis analyze_relabel_position(
    const CoreState& state);

/*
{
  "責務": { "exact_optimal_moves": "完全読みの最善手の集合（最善の exact 値を持つ全ての手）を返す（#207）" },
  "処理": [
    "exact が完了していない時は空を返す",
    "候補の exact 値の最大を求め、その値を持つ全ての手を入力の順に返す"
  ],
  "引数": { "exact": "完全読みの結果" },
  "戻り値": { "vector<Position>": "最善手の集合。複数の最善手があれば全てを含む" },
  "副作用": "なし",
  "補足": ["selected_move は、この集合の中で合法手の順に最初の手（既存の規則）"]
}
*/
[[nodiscard]] std::vector<Position> exact_optimal_moves(
    const RelabelExactResult& exact);

/*
{
  "責務": { "exact_mismatch_reason": "engine の結果が完全読みと食い違う理由を返す（#207）" },
  "処理": [
    "exact が完了していない、または合法手が無い局面では比べず、空を返す",
    "engine が合法な手を選んでいなければ illegal_move",
    "engine の手が候補に無ければ unknown_move",
    "engine の手の exact 値が最善値より小さければ not_optimal:exact=値;best=値 を返す",
    "最善なら食い違い無しとして空を返す"
  ],
  "引数": {
    "engine": "比べる engine の結果",
    "exact": "完全読みの結果",
    "legal_moves": "局面の合法手"
  },
  "戻り値": { "optional<string>": "食い違いの理由コード。食い違いが無ければ空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::string> exact_mismatch_reason(
    const RelabelEngineResult& engine,
    const RelabelExactResult& exact,
    const std::vector<Position>& legal_moves);

[[nodiscard]] RelabelBatchResult relabel_positions(
    const std::vector<RelabelInput>& inputs,
    const std::vector<RelabelEngineSpec>& engines,
    const IConfidenceCalculator& confidence_calculator,
    const std::vector<ConfidenceBoardParameters>& confidence_parameters,
    const std::vector<RelabelBoardParameters>& relabel_parameters,
    const RelabelBudget& budget,
    std::uint64_t sampler_seed);

/*
{
  "責務": { "relabel_selected_positions": "選択済みの局面だけを教師に変換する。入力全体を持たず、選ばれた局面の数に応じたメモリで動く（#209）" },
  "処理": [
    "選択の順に、checkpoint の完了済みは保存結果を戻し、残りの engine・exact を実行して記録する",
    "run_id の指紋には入力全体での番号（input_ordinals）を使い、全入力を渡した時と同じ run_id になる"
  ],
  "引数": {
    "selected_inputs": "選ばれた局面（選択順）",
    "input_ordinals": "選ばれた局面の入力全体での番号（選択順）",
    "selections": "選択。sample_index は selected_inputs の位置",
    "suppressed_inputs": "選択の前に除外した入力",
    "reanalysis_plan_json": "再評価計画の provenance",
    "calculator_id": "推定に使った calculator の識別子",
    "engines": "engine の指定",
    "relabel_parameters": "盤面size別の閾値",
    "budget": "上限・候補モード・checkpoint の設定",
    "sampler_seed": "選択と候補の seed"
  },
  "戻り値": { "RelabelBatchResult": "記録・上限の結果と checkpoint の状態" },
  "エラー": { "std::invalid_argument": "engine の指定・予算が不正な時、または checkpoint が別の run のものな時" },
  "副作用": "checkpoint が有効な時は checkpoint ファイルを書き換える"
}
*/
[[nodiscard]] RelabelBatchResult relabel_selected_positions(
    const std::vector<RelabelInput>& selected_inputs,
    const std::vector<std::size_t>& input_ordinals,
    const std::vector<ReanalysisSelection>& selections,
    std::vector<RelabelSuppressedInput> suppressed_inputs,
    const std::string& reanalysis_plan_json,
    const std::string& calculator_id,
    const std::vector<RelabelEngineSpec>& engines,
    const std::vector<RelabelBoardParameters>& relabel_parameters,
    const RelabelBudget& budget,
    std::uint64_t sampler_seed);

[[nodiscard]] std::string relabel_record_to_json(
    const RelabelRecord& record);

/*
{
  "責務": { "relabel_record_from_json": "relabel_record_to_json で書いた1行の記録を読み戻す（#206）" },
  "処理": [
    "format が kadoka.relabel_record.v2 か v1 でなければ拒否する（未知の版は読まない）。v1 は ScoreValue の既定値で変換して読む（#206）",
    "読み戻した記録は validate_relabel_record_schema と同じ検査を通す",
    "整数は字句から読むため、2^53 を超える seed・nodes も失わない"
  ],
  "引数": { "text": "1行の JSON 文字列" },
  "戻り値": { "RelabelRecord": "読み戻した記録" },
  "エラー": {
    "std::invalid_argument": "JSON が不正、版が違う、形式が違う、または schema 検査に違反する時"
  },
  "副作用": "なし",
  "補足": [
    "v1 の記録は ScoreValue の意味・視点・確かさ・scale を持たないため、読み戻した値は既定値（Heuristic・側番・Estimated）になり、scale_id は空（記録に無い）になる",
    "v2 の記録は値の意味・視点・確かさ・scale_id をすべて読み戻す。書き直すと同じ JSON になる（round-trip）",
    "読み戻して書き直した JSON は元の JSON と一致する（round-trip）"
  ]
}
*/
[[nodiscard]] RelabelRecord relabel_record_from_json(
    std::string_view text);

void write_relabel_jsonl(
    const RelabelBatchResult& result,
    std::ostream& output);

[[nodiscard]] DatasetEntry make_relabelled_dataset_entry(
    const DatasetEntry& parent,
    std::string dataset_id,
    std::string relabel_run_id,
    std::string created_at,
    std::string relabel_artifact,
    const RelabelBatchResult& result);

}  // namespace kadoka::othello
