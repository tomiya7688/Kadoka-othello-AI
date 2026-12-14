#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>

#include "kadoka_othello/board.hpp"
#include "misere/runtime.hpp"
#include "misere/selfplay.hpp"

namespace kadoka::othello::misere {

// 強さゲートに必要な最小対局数（学習済み候補と固定基準の比較で統計的な余裕を確保する）
inline constexpr std::size_t kMinGatedGames = 200;

/*
{
  "責務": { "MovePicker": "局面と手番側から 1 手を選ぶ方策（#325）" },
  "引数": {
    "board": "現在の盤面",
    "side": "手番側",
    "rng": "方策が使う乱数源"
  },
  "戻り値": { "optional": "選んだ合法手。合法手が無い時は空" }
}
*/
using MovePicker = std::function<std::optional<Position>(const Board&, Player, DeterministicRng&)>;

/*
{
  "責務": { "MatchConfig": "対戦の条件（盤面・局数・seed）を保持する（#325）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "games": "対局数（偶数推奨。色の入れ替えで 2 局を 1 組にする）",
    "base_seed": "組ごとの seed の基点",
    "opening_plies": "先頭からこの手数までは、組ごとの seed で決まる乱択の手を両者が指す（決定的な方策の重複対局を避ける）"
  }
}
*/
struct MatchConfig {
    std::size_t board_size{8};
    std::size_t games{20};
    std::uint64_t base_seed{1};
    std::size_t opening_plies{6};
};

/*
{
  "責務": { "MatchResult": "方策 A の対戦成績を保持する（#325）" },
  "フィールド": {
    "games": "対局数",
    "a_wins": "A の勝ち数（負けオセロの規則）",
    "draws": "引き分け数",
    "a_losses": "A の負け数",
    "score_rate": "(勝ち + 引き分けの半分) / 対局数",
    "wilson_lower": "得点率の 95% Wilson 下限（引き分けの半分を成功として扱う近似）",
    "avg_move_micros_a": "A の 1 手あたりの平均時間（マイクロ秒。計測値なので再現性は無い）"
  }
}
*/
struct MatchResult {
    std::size_t games{0};
    std::size_t a_wins{0};
    std::size_t draws{0};
    std::size_t a_losses{0};
    double score_rate{0.0};
    double wilson_lower{0.0};
    double avg_move_micros_a{0.0};
};

/*
{
  "責務": { "make_random_picker": "合法手から一様に選ぶ方策を作る（#325 の Random 基準）" },
  "戻り値": { "MovePicker": "Random 方策" }
}
*/
[[nodiscard]] MovePicker make_random_picker();

/*
{
  "責務": { "make_disc_only_picker": "着手後の自分の石数が最も少なくなる手を選ぶ方策を作る（#325 の石数基準）" },
  "処理": ["各合法手の子局面の自分の石数を比べ、最小の手を選ぶ（同点は並び順で先のもの）"],
  "戻り値": { "MovePicker": "石数基準の方策" }
}
*/
[[nodiscard]] MovePicker make_disc_only_picker();

/*
{
  "責務": { "make_standard_negation_picker": "標準オセロの評価（石数差・角差を正とする）を単純に負号で使う方策を作る（#325 の単純反転基準）" },
  "処理": [
    "標準評価 S は石数差・角差を正とする固定値で、子局面を手番側視点に計算する",
    "負号を取った −S が最大の手、すなわち S が最小の手を選ぶ（同点は並び順で先のもの）"
  ],
  "戻り値": { "MovePicker": "標準評価の単純反転方策" },
  "補足": "負けオセロ専用の評価を使わない比較対象。学習の効果を見るための弱い基準として使う"
}
*/
[[nodiscard]] MovePicker make_standard_negation_picker();

/*
{
  "責務": { "make_runtime_picker": "負けオセロ Runtime（手作り基準のみ、または学習済み値を含む）を方策として包む（#325）" },
  "引数": { "runtime": "包む Runtime（寿命は呼び出し側が保証する）" },
  "戻り値": { "MovePicker": "Runtime の choose_move を使う方策" }
}
*/
[[nodiscard]] MovePicker make_runtime_picker(const MisereRuntime& runtime);

/*
{
  "責務": { "play_gate_match": "2 つの方策を色の入れ替えで対戦させ、A の成績を集計する（#325）" },
  "処理": [
    "2 局を 1 組にし、組内で A の手番色を入れ替える（先後の偏りを消す）",
    "組の seed は同じにして、同じ条件で比べる",
    "各局は負けオセロの Game で進め、合法手が無ければパスする",
    "A の 1 手あたりの時間を計測する"
  ],
  "引数": {
    "a": "方策 A",
    "b": "方策 B",
    "config": "対戦条件"
  },
  "戻り値": { "MatchResult": "A の成績" },
  "エラー": { "logic_error": "方策が不正な手（非合法手）を返した時" }
}
*/
[[nodiscard]] MatchResult play_gate_match(
    const MovePicker& a,
    const MovePicker& b,
    const MatchConfig& config);

/*
{
  "責務": { "passes_strength_gate": "対戦成績が強さゲート（十分な局数と 95% 下限が 0.5 超）を満たすかを判定する（#325）" },
  "引数": {
    "result": "学習済み候補と固定基準の対戦成績",
    "min_games": "必要な最小対局数"
  },
  "戻り値": { "bool": "局数が足り、得点率の 95% Wilson 下限が 0.5 を超えれば真" }
}
*/
[[nodiscard]] bool passes_strength_gate(const MatchResult& result, std::size_t min_games);

}  // namespace kadoka::othello::misere
