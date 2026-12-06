#pragma once

// exact holdout による teacher 精度評価の純粋規則。
// 対局単位の分割・残り空き範囲・厳密読み（合法手ごとの最終石差）・教師の手との照合を含む。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::holdout {

/*
{
  "責務": { "HoldoutSide": "1局を train と holdout のどちらに入れるかを表す" },
  "処理": [
    "Train: 学習用。holdout 評価には使わない",
    "Holdout: 評価用。学習には使わない"
  ]
}
*/
enum class HoldoutSide : std::uint8_t {
    Train,
    Holdout,
};

/*
{
  "責務": { "HoldoutSplitRule": "対局単位の分割規則を保持する" },
  "フィールド": {
    "seed": "分割の鍵。同じ seed・同じ対局IDなら常に同じ側になる",
    "holdout_permille": "holdout に入れる割合（1000分率、0〜1000）"
  },
  "補足": ["局面ではなく対局ID（game_id）で決めるため、同一対局の局面は train と holdout に混ざらない"]
}
*/
struct HoldoutSplitRule {
    std::uint64_t seed{1};
    std::uint32_t holdout_permille{100};
};

/*
{
  "責務": { "EmptyRange": "評価する残り空きマス数の範囲（両端を含む）を表す" },
  "フィールド": {
    "min_empties": "残り空きマス数の下限",
    "max_empties": "残り空きマス数の上限"
  }
}
*/
struct EmptyRange {
    std::size_t min_empties{};
    std::size_t max_empties{};
};

/*
{
  "責務": { "ExactMoveValue": "合法手1つの厳密読みの結果を保持する" },
  "フィールド": {
    "move": "指した手",
    "disc_difference": "手を指した後の厳密読みの最終石差（手番側視点。手番側の石数マイナス相手の石数）"
  }
}
*/
struct ExactMoveValue {
    Position move{};
    int disc_difference{};
};

/*
{
  "責務": { "ExactRootResult": "根の局面の厳密読みの結果を保持する。部分結果は completed を偽にして exact として扱わない" },
  "フィールド": {
    "completed": "全ての合法手の厳密値が求まったか",
    "budget_exhausted": "ノード上限に達して打ち切ったか",
    "nodes": "使ったノード数の合計（全ての合法手の合計）",
    "moves": "求まった合法手の厳密値。completed が偽の時は空になる"
  },
  "補足": ["厳密値は終局時の石数差（空きマスは数えない）で、relabel の exact と同じ規約"]
}
*/
struct ExactRootResult {
    bool completed{false};
    bool budget_exhausted{false};
    std::uint64_t nodes{};
    std::vector<ExactMoveValue> moves;
};

/*
{
  "責務": { "TeacherScore": "教師の手1つを厳密値と照合した結果を保持する" },
  "フィールド": {
    "best_match": "教師の手が厳密な最善手（最善値と同点の手を含む）と一致したか",
    "wdl_match": "教師の手の厳密値の符号（勝ち・引き分け・負け）と、最善手の符号が一致したか",
    "regret": "最善値マイナス教師の手の厳密値。0 以上"
  }
}
*/
struct TeacherScore {
    bool best_match{false};
    bool wdl_match{false};
    int regret{};
};

/*
{
  "責務": { "HoldoutSummary": "評価した局面の件数と、教師の精度の集計を保持する" },
  "フィールド": {
    "positions": "入力の局面数",
    "excluded_budget": "厳密読みがノード上限に達して評価から外した局面数",
    "excluded_no_move": "合法手が無く評価できなかった局面数",
    "evaluated": "教師の手と照合した局面数",
    "illegal_teacher": "教師の手が合法手に無かった局面数（照合できない）",
    "best_match": "最善手と一致した局面数",
    "wdl_match": "勝敗の符号が一致した局面数",
    "regret_sum": "regret の合計",
    "regret_max": "regret の最大値",
    "exact_nodes": "厳密読みのノード数の合計",
    "exact_ms_total": "厳密読みの経過時間の合計（ミリ秒。呼び出し側が測って加える）",
    "exact_ms_max": "1局面の厳密読みの経過時間の最大値（ミリ秒）"
  },
  "補足": ["率と平均は evaluated を分母にする。evaluated が0なら 0 を返す"]
}
*/
struct HoldoutSummary {
    std::size_t positions{};
    std::size_t excluded_budget{};
    std::size_t excluded_no_move{};
    std::size_t evaluated{};
    std::size_t illegal_teacher{};
    std::size_t best_match{};
    std::size_t wdl_match{};
    std::uint64_t regret_sum{};
    int regret_max{};
    std::uint64_t exact_nodes{};
    double exact_ms_total{};
    double exact_ms_max{};

    /*
    {
      "責務": { "best_match_rate": "最善手一致率を返す" },
      "戻り値": { "double": "best_match / evaluated。evaluated が0なら 0" }
    }
    */
    [[nodiscard]] double best_match_rate() const;

    /*
    {
      "責務": { "wdl_match_rate": "勝敗の符号の一致率を返す" },
      "戻り値": { "double": "wdl_match / evaluated。evaluated が0なら 0" }
    }
    */
    [[nodiscard]] double wdl_match_rate() const;

    /*
    {
      "責務": { "regret_mean": "regret の平均を返す" },
      "戻り値": { "double": "regret_sum / evaluated。evaluated が0なら 0" }
    }
    */
    [[nodiscard]] double regret_mean() const;
};

/*
{
  "責務": { "assign_game_split": "対局IDから train・holdout のどちらに入れるかを決める" },
  "処理": [
    "game_id を FNV-1a 64 bit で畳み込み、seed と合わせて splitmix64 で混ぜる",
    "混ぜた値を 1000 で割った余りが holdout_permille 未満なら holdout、それ以外は train"
  ],
  "引数": {
    "game_id": "対局の識別子（局面の識別子ではない）",
    "rule": "分割規則"
  },
  "戻り値": { "HoldoutSide": "その対局の側" },
  "エラー": { "std::invalid_argument": "holdout_permille が 1000 を超える" },
  "補足": ["同じ対局の全局面は同じ側に入る。規則は決定的で、乱数の状態を持たない"]
}
*/
[[nodiscard]] HoldoutSide assign_game_split(
    std::string_view game_id,
    const HoldoutSplitRule& rule);

/*
{
  "責務": { "replay_game_states": "変換済みの局の初期局面から手順を再生し、各事象の後の局面を並べる" },
  "処理": [
    "先頭の BoardState（初期局面）を最初の要素にする",
    "aux_events を順に読み、move は手を指し、pass は手番だけを相手に替える",
    "指した後の手番は相手。各局面の ply は、その事象の ply に1を足した値",
    "terminal で止める。event_type が未知の時は読み進めず、そこまでの局面を返す"
  ],
  "引数": { "record": "PGN 変換で得た GameRecord（board_states は初期局面の1件を持つ）" },
  "戻り値": { "vector<BoardStateRecord>": "初期局面を含む、事象ごとの局面の並び" },
  "エラー": { "std::runtime_error": "合法性の確認済みでない手が再生できない（記録の不整合）" },
  "補足": ["GameRecord の board_states は初期局面だけなので、途中の局面はこの関数で作る"]
}
*/
[[nodiscard]] std::vector<BoardStateRecord> replay_game_states(const GameRecord& record);

/*
{
  "責務": { "count_empties": "盤面の空きマス数を数える" },
  "引数": { "state": "数える局面" },
  "戻り値": { "size_t": "Cell::Empty のマス数" }
}
*/
[[nodiscard]] std::size_t count_empties(const CoreState& state);

/*
{
  "責務": { "in_empty_range": "局面の残り空きマス数が範囲に入るかを判定する" },
  "引数": {
    "state": "判定する局面",
    "range": "残り空きマス数の範囲"
  },
  "戻り値": { "bool": "min_empties 以上 max_empties 以下なら true" }
}
*/
[[nodiscard]] bool in_empty_range(
    const CoreState& state,
    EmptyRange range);

/*
{
  "責務": { "solve_exact_root_reference": "配列版の完全読み。ビットボード版の一致検査に使う参照実装である（#207）" },
  "処理": [
    "合法手ごとに、その手を指した後の局面を完全読み（全窓の alpha-beta）する",
    "両者とも打てない時だけ終局とし、手番側視点の石数差を返す",
    "ノード数の合計が max_nodes に達したら打ち切り、completed を偽にする"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "max_nodes": "全合法手の合計ノード上限。0 なら直ちに打ち切る"
  },
  "戻り値": { "ExactRootResult": "厳密値の結果" },
  "補足": ["盤の大きさに制限は無いが遅い。通常の呼び出しは solve_exact_root を使う"]
}
*/
[[nodiscard]] ExactRootResult solve_exact_root_reference(
    const CoreState& state,
    std::uint64_t max_nodes);

/*
{
  "責務": { "solve_exact_root": "手番側の全合法手について、終局までの厳密な石差を求める（一辺 8 以下はビットボード版）" },
  "処理": [
    "一辺が 8 以下の盤は bitboard_exact の完全読みで求める（6x6 と 8x8）",
    "それより大きい盤は solve_exact_root_reference で求める",
    "合法手ごとに、その手を指した後の局面を完全読み（全窓の alpha-beta）する",
    "両者とも打てない時だけ終局とし、手番側視点の石数差を返す",
    "ノード数の合計が max_nodes に達したら打ち切り、completed を偽にする"
  ],
  "引数": {
    "state": "根の局面（手番側が指す）",
    "max_nodes": "全合法手の合計ノード上限。0 なら直ちに打ち切る"
  },
  "戻り値": { "ExactRootResult": "厳密値の結果。合法手が無い時は completed を真にし moves を空にする（評価からは excluded_no_move として外す）" },
  "補足": [
    "時間は使わない。ノード数だけで打ち切るため、同じ入力なら結果は再現する",
    "空きマスが多い局面では上限に達しやすいため、呼び出し側が空きマス範囲で制限する"
  ]
}
*/
[[nodiscard]] ExactRootResult solve_exact_root(
    const CoreState& state,
    std::uint64_t max_nodes);

/*
{
  "責務": { "reference_teacher_move": "非 exact の参照教師として、固定深さの探索で手を1つ選ぶ" },
  "処理": [
    "合法手を順に、1手指した後の固定深さ alpha-beta で評価する",
    "葉は重み付きの盤面評価（標準の 8x8 重み。他の盤面サイズは全マス1）で評価する",
    "同点は合法手の並びで先に出た手を選ぶ（決定的）"
  ],
  "引数": {
    "state": "根の局面",
    "depth": "根の手を指した後に探索する深さ（手数）。0 なら指した後の葉評価だけで選ぶ"
  },
  "戻り値": { "optional<Position>": "選んだ手。合法手が無い時は空" },
  "補足": ["これは評価の基準線であり、relabel の強い教師の代わりではない"]
}
*/
[[nodiscard]] std::optional<Position> reference_teacher_move(
    const CoreState& state,
    std::size_t depth);

/*
{
  "責務": { "score_teacher_move": "教師の手を厳密値と照合し、一致・符号・regret を求める" },
  "処理": [
    "最善値を全合法手の厳密値の最大として求める",
    "教師の手が合法手に無ければ空を返す（照合できない）",
    "regret は最善値マイナス教師の手の厳密値、best_match は両者が同じ値、wdl_match は符号の一致"
  ],
  "引数": {
    "exact": "completed の厳密読みの結果（moves が空なら空を返す）",
    "teacher_move": "教師の手"
  },
  "戻り値": { "optional<TeacherScore>": "照合結果。照合できない時は空" }
}
*/
[[nodiscard]] std::optional<TeacherScore> score_teacher_move(
    const ExactRootResult& exact,
    Position teacher_move);

/*
{
  "責務": { "add_to_summary": "1局面の照合結果を集計へ足す" },
  "処理": [
    "positions を1増やす",
    "厳密読みが完了していなければ excluded_budget、合法手が無ければ excluded_no_move を増やして終える",
    "教師の手が無い・照合できない時は illegal_teacher を増やす",
    "照合できた時は evaluated と一致件数・regret を足す"
  ],
  "引数": {
    "summary": "足す先の集計",
    "exact": "厳密読みの結果",
    "teacher_move": "教師の手。無ければ空",
    "exact_ms": "厳密読みの経過時間（ミリ秒）"
  },
  "副作用": { "summary": "各件数と合計が増える" }
}
*/
void add_to_summary(
    HoldoutSummary& summary,
    const ExactRootResult& exact,
    std::optional<Position> teacher_move,
    double exact_ms);

}  // namespace kadoka::othello::holdout
