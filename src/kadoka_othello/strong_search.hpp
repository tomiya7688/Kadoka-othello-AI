#pragma once

// 決定的な反復深化探索（強い教師 T1 の探索側）と、その探索が使う共有部品。
// 固定深さ alpha-beta と重み付き盤評価は holdout の参照教師と共有する（重複させない）。
// 打ち切りは時間では決めず、ノード上限だけで決めるため、同じ入力なら結果は再現する。

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/move_ordering.hpp"
#include "kadoka_othello/probcut_config.hpp"
#include "kadoka_othello/search_budget.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/transposition_table.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::strong_search {

// ノード上限を持たない時に使う値（参照教師の固定深さ探索は上限なしで呼ぶ）
inline constexpr std::uint64_t kUnlimitedNodes = std::numeric_limits<std::uint64_t>::max();

// 終局の評価を葉の評価より十分大きくして、勝敗を優先させる係数
inline constexpr int kTerminalScale = 1000;

// 重み付き盤評価の尺度の識別子（根の値の ScoreValue.scale_id に入れる）
inline constexpr const char* kWeightedScaleId = "kadoka.weighted_disc.v1";

/*
{
  "責務": { "SearchCounter": "探索中のノード数と、ノード上限・上限に達した記録を保持する" },
  "フィールド": {
    "max_nodes": "ノード数の上限。kUnlimitedNodes なら無制限",
    "nodes": "これまでに使ったノード数（探索の関数を呼ぶたびに1増える）",
    "exhausted": "上限・期限・キャンセルのどれかで探索を打ち切ったか",
    "deadline": "期限とキャンセルの状態。null なら期限を見ない（#181）",
    "now_fn": "現在時刻を返す関数。null なら steady_clock を使う（テストで偽の時計を渡す）",
    "deadline_hit": "打ち切りの原因が期限だったか",
    "cancel_hit": "打ち切りの原因がキャンセルだったか",
    "ordering": "非学習の手の並べ替えの設定。null や無効なら従来の並び",
    "heuristics": "探索中の history・killer の状態（1回の探索の中だけで持つ。既定は空で、設定が有効な時だけ使う）",
    "probcut":"校正済み MPC の設定。null や無効なら切りを試さない（既定、#162）",
    "probcut_stats": "MPC の試行・採用・監査の件数の書き出し先。null なら書かない"
  },
  "補足": [
    "同じ counter を複数の探索で共有すると、合計のノード数で上限を判定する",
    "deadline が null の時の挙動は従来と同じ（参照教師の結果は変わらない）",
    "期限の判定は kDeadlineCheckInterval ノードごと、キャンセルは毎ノードで見る"
  ]
}
*/
struct SearchCounter {
    std::uint64_t max_nodes{kUnlimitedNodes};
    std::uint64_t nodes{0};
    bool exhausted{false};
    const SearchDeadline* deadline{nullptr};
    SearchDeadline::Clock::time_point (*now_fn)(){nullptr};
    // 非学習の手の並べ替えの設定と統計（null や無効なら従来の並び）
    const move_ordering::MoveOrderingConfig* ordering{nullptr};
    move_ordering::OrderingStats* ordering_stats{nullptr};
    // 探索中の history・killer の状態（並べ替えが有効で、その設定を使う時だけ更新する）
    move_ordering::SearchHeuristics heuristics{};
    // 校正済み MPC の設定と統計（null や無効なら従来の探索と同じ。#162）
    const probcut::ProbCutConfig* probcut{nullptr};
    probcut::ProbCutStats* probcut_stats{nullptr};
    bool deadline_hit{false};
    bool cancel_hit{false};
};

// 期限の時刻判定を行うノード間隔（2のべき乗）
inline constexpr std::uint64_t kDeadlineCheckInterval = 64;

/*
{
  "責務": { "StrongSearchOptions": "反復深化探索の打ち切り条件を保持する" },
  "フィールド": {
    "max_depth": "反復の最大の深さ（根の手を含む手数）。0 なら反復を1つも行わない",
    "max_nodes": "探索全体のノード数の上限。0 なら最初の反復から直ちに打ち切る",
    "use_pvs": "真なら子を PVS（null-window と必要な時の再探索）で読む。根も窓つきで読み、値の境界を根の候補に書く",
    "aspiration_window": "0 なら窓を使わない。正なら前に完了した反復の値の前後この幅の窓で根を読み、外れたら全窓で読み直す",
    "deadline": "期限・キャンセルの状態。null なら見ない。期限切れ・キャンセルで止まった反復は完了として書かない（#181）",
    "now_fn": "期限判定に使う現在時刻の関数。null なら steady_clock を使う（テストで偽の時計を渡す）",
    "root_threads": "根の手を並列に読むスレッド数。1 なら逐次（既定）。並列は全窓・置換表なし・ノード上限なし・期限なしの時だけ有効（#164）"
  },
  "補足": [
    "時間は使わない。深さと、ノード数の上限だけで止まる（deadline を渡した時だけ期限でも止まる）",
    "root_threads を 2 以上にした時の根の値・最善手・PV・完了した反復は、逐次探索と一致する（並列は根の手ごとに独立に読み、順序どおりに畳む）",
    "use_pvs と aspiration_window は既定では無効。既定の探索は従来どおり、根の全候補の値を厳密に書く",
    "use_pvs か aspiration_window が有効な時は、根の値のうち窓の外のものは境界（lower_bound・upper_bound）だけを書く。根の最善手と根の値は窓なしの探索と一致する"
  ]
}
*/
struct StrongSearchOptions {
    std::uint32_t max_depth{8};
    std::uint64_t max_nodes{1000000};
    bool use_pvs{false};
    std::uint32_t aspiration_window{0};
    const SearchDeadline* deadline{nullptr};
    SearchDeadline::Clock::time_point (*now_fn)(){nullptr};
    move_ordering::MoveOrderingConfig ordering{};
    // 根の手を並列に読むスレッド数（1 なら逐次。既定は逐次。#164）
    std::uint32_t root_threads{1};
};

/*
{
  "責務": { "weighted_static_evaluation": "盤面を、視点の側の重み付き石の合計で評価する（葉の評価）" },
  "処理": [
    "8x8 は標準の重み、それ以外の盤面は全マス1の重みを使う",
    "視点の側の石は加算し、相手の石は減算する"
  ],
  "引数": {
    "board": "評価する盤面",
    "perspective": "視点の側"
  },
  "戻り値": { "int": "評価値。大きいほど視点の側が有利" }
}
*/
[[nodiscard]] int weighted_static_evaluation(const Board& board, Player perspective);

/*
{
  "責務": { "negamax_fixed_depth": "手番側視点で、固定深さの alpha-beta による値を求める。PV と上限つきの探索の共有部品" },
  "処理": [
    "ノード数を1増やし、上限に達していれば打ち切りを記録して空を返す",
    "両者とも打てない時は終局とし、石数差に kTerminalScale を掛けた値を返す（直前がパスなら終局扱い）",
    "手番側に合法手が無ければパスして相手番にする（深さは減らさない）",
    "深さが0なら weighted_static_evaluation で葉の値を返す",
    "合法手を順に指し、alpha-beta で枝を刈る。最善を更新した手の後ろの PV を pv に書く"
  ],
  "引数": {
    "board": "盤面",
    "side_to_move": "手番",
    "depth": "残りの深さ（根の手を指した後の手数）",
    "alpha": "下限の窓",
    "beta": "上限の窓",
    "previous_pass": "直前の手がパスだったか",
    "counter": "ノード数と上限。上限に達すると打ち切りを記録する",
    "pv": "主要変化の書き出し先。null なら書かない。パスは含まない",
    "table": "置換表。null なら置換表を使わない。使う時は残り深さが一致する件だけで値を打ち切る"
  },
  "戻り値": { "optional<int>": "手番側視点の値。打ち切られた時は空" },
  "副作用": { "counter": "ノード数が増え、上限に達したら exhausted が真になる", "pv": "呼ぶたびに内容を置き換える", "table": "結果を格納し、統計を増やす（打ち切られた節は格納しない）" },
  "補足": [
    "窓を全窓（kFullLow・kFullHigh）にした根の値は、その深さの厳密な値になる",
    "pv は枝刈りの後の最善の筋で、窓の内側の値に対してだけ正確である",
    "置換表で打ち切った節の pv は、その節の最善手1手だけになる（節の続きは格納していない）"
  ]
}
*/
[[nodiscard]] std::optional<int> negamax_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table = nullptr,
    const std::vector<Position>* pv_hint = nullptr);

/*
{
  "責務": { "negamax_pvs_fixed_depth": "negamax_fixed_depth と同じ値を、PVS（null-window と再探索）で求める" },
  "処理": [
    "最初の子は窓のまま読み、2つ目以降の子はまず null-window（alpha, alpha+1）で読む",
    "null-window の結果が窓の内側で上がった時だけ、窓を広げて読み直す",
    "それ以外は negamax_fixed_depth と同じ（置換表・PV・ノード上限・期限の扱いも同じ）"
  ],
  "引数": "negamax_fixed_depth と同じ",
  "戻り値": { "optional<int>": "手番側視点の値。打ち切られた時は空" },
  "副作用": "negamax_fixed_depth と同じ",
  "補足": [
    "窓の内側の値は厳密で、窓の外側は境界になる（fail-soft）。全窓の根の値は negamax_fixed_depth と一致する",
    "PV は最善の手の筋で、窓の内側の値に対してだけ正確である"
  ]
}
*/
[[nodiscard]] std::optional<int> negamax_pvs_fixed_depth(
    const Board& board,
    Player side_to_move,
    std::size_t depth,
    int alpha,
    int beta,
    bool previous_pass,
    SearchCounter& counter,
    std::vector<Position>* pv,
    TranspositionTable* table = nullptr);

/*
{
  "責務": { "run_iterative_deepening": "決定的な反復深化探索を深さ1から行い、深さごとの結果を StrongSearchTrace に書き出す" },
  "処理": [
    "深さ d ごとに、根の全合法手を d 手まで読み、各手の値（その深さの値）と PV を求める。既定では全窓で厳密な値を求める",
    "use_pvs か aspiration_window が有効なら、根も alpha-beta の窓で読む。窓の外の値は境界として書く",
    "aspiration_window が有効で前の反復が完了していれば、前の値の周りの窓で読む。最善手の値が窓の外に出たら全窓で読み直す",
    "期限（deadline）が切れた・キャンセルされた反復は完了として書かず、そこで止める",
    "最善手は値の最大の手。同点は反復の並びで先に出た手（前の反復の最善手を先頭にする）",
    "反復が最後まで終わったら completed を真にして書き、次の深さへ進む",
    "ノード上限に達した反復は completed を偽にして書き、そこで止める",
    "max_depth まで完了したら止める"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "options": "打ち切り条件（最大の深さ・ノード上限）",
    "table": "置換表。null なら使わない。使う時は探索の開始時に世代を進め、結果は値を変えずに探索量だけを減らす"
  },
  "戻り値": { "StrongSearchTrace": "開始した順（浅い順）の反復の記録。根に合法手が無い時は反復を書かない" },
  "副作用": "なし",
  "補足": [
    "根の値は手番側視点の重み付き評価（kWeightedScaleId）で、境界は下限・上限とも値そのものにする",
    "table が null の時は置換表を使わない。使う時も根の値・根の最善手は使わない時と同じになる（置換表は探索量だけを変える）",
    "完了した反復は StrongSearchRecord へ変換して judge_strong_search に渡せる"
  ]
}
*/
[[nodiscard]] StrongSearchTrace run_iterative_deepening(
    const CoreState& state,
    const StrongSearchOptions& options,
    TranspositionTable* table = nullptr,
    move_ordering::OrderingStats* ordering_stats = nullptr);

/*
{
  "責務": { "last_completed_best_move": "探索の記録から、最後に完了した反復の最善手を返す（強い教師の手）" },
  "処理": ["completed が真の反復のうち最後のものの best_move を返す"],
  "引数": { "trace": "探索の深さごとの記録" },
  "戻り値": { "optional<Position>": "完了した反復の最善手。完了した反復が無ければ空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<Position> last_completed_best_move(const StrongSearchTrace& trace);

}  // namespace kadoka::othello::strong_search
