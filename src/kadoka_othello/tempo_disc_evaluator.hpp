#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::tempo_disc {

/*
{
  "責務": { "TempoDiscWeights": "終盤の tempo・石差・空きマス数の各 feature の weight を保持する。初期値であり、最終値は #333 の評価で決める" },
  "フィールド": {
    "last_owner": "着手後に手番側が隣接する奇数領域の最後の手を持つと推定される時の加点（奇数 1 つにつき +1、偶数 1 つにつき -1 を掛ける）",
    "tempo": "相手が即時 pass になり、手番側がもう一度打てる時の加点（tempo_effect に掛ける）",
    "disc": "late_weight を掛けた石差（手番側の石数 - 相手の石数を 64 で割った値）への加点",
    "empty_count": "着手後の空きマス数（64 で割った値）への加点。既定は 0（診断用。調整は #333）"
  },
  "補足": ["全て有限であること（validate_tempo_disc_config で検査する）"]
}
*/
struct TempoDiscWeights {
    double last_owner{0.5};
    double tempo{1.0};
    double disc{1.0};
    double empty_count{0.0};
};

/*
{
  "責務": { "TempoDiscConfig": "tempo・石差の評価器の識別子と weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "weights": "各 feature の weight"
  }
}
*/
struct TempoDiscConfig {
    std::string profile_id{"tempo_disc_v1"};
    std::uint32_t profile_version{1};
    TempoDiscWeights weights{};
};

/*
{
  "責務": { "TempoDiscCandidate": "候補手 1 手について、空きマス数・石差・tempo・最後の手の推定と score を保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "empty_count_after": "着手後の空きマス数",
    "odd_region_count_after": "着手後の奇数の空き領域の数（empty-region parity の診断用）",
    "even_region_count_after": "着手後の偶数の空き領域の数（診断用）",
    "adjacent_odd_region_count": "着手後、候補のマスに 4 近傍で接する奇数領域の数",
    "adjacent_even_region_count": "着手後、候補のマスに 4 近傍で接する偶数領域の数",
    "last_move_ownership": "隣接する領域の最後の手の推定（奇数 1 つにつき +1、偶数 1 つにつき -1 の合計。手番側から見た値）",
    "disc_difference_after": "着手後の手番側の石数 - 相手の石数",
    "opponent_has_move": "着手後に相手が合法手を持つか",
    "tempo_effect": "相手が即時 pass で、手番側がもう一度打てる時は 1。それ以外は 0",
    "late_weight": "呼び出し側が渡した終盤の石差の重み（0 ～ 1）",
    "contributions": "項目ごとの寄与（last_owner・tempo・disc・empty_count）",
    "tempo_disc_score": "寄与の合計。大きいほど手番側に良い",
    "score": "tempo_disc_score を ScoreValue として表した値（Heuristic・SideToMove・Estimated）"
  },
  "補足": ["全て手番側から見た値。石差・空きマス数は 64 で割って正規化する"]
}
*/
struct TempoDiscCandidate {
    Position move{};
    std::size_t empty_count_after{0};
    std::size_t odd_region_count_after{0};
    std::size_t even_region_count_after{0};
    std::size_t adjacent_odd_region_count{0};
    std::size_t adjacent_even_region_count{0};
    int last_move_ownership{0};
    int disc_difference_after{0};
    bool opponent_has_move{false};
    double tempo_effect{0.0};
    double late_weight{0.0};
    double last_owner_contribution{0.0};
    double tempo_contribution{0.0};
    double disc_contribution{0.0};
    double empty_count_contribution{0.0};
    double tempo_disc_score{0.0};
    ScoreValue score{};
};

/*
{
  "責務": { "validate_tempo_disc_config": "tempo・石差の評価設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "全 weight が有限であることを確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_tempo_disc_config(const TempoDiscConfig& config);

/*
{
  "責務": { "evaluate_tempo_disc_candidate": "指定した合法手 1 手を、着手後の空き・石差・tempo から評価する" },
  "処理": [
    "設定と盤面を検査し、late_weight が 0 ～ 1 の有限値かを確かめる",
    "手が合法かを rules::is_legal_move で確かめる",
    "board の copy に手を適用し、空きマス数・石差・相手の合法手の有無を取る",
    "着手後の空き領域を分解し、候補のマスに 4 近傍で接する領域の偶奇から last_move_ownership を決める",
    "相手に合法手が無く手番側に合法手がある時は tempo_effect を 1 にする",
    "寄与を weight で作り、合計を ScoreValue にする"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "late_weight": "終盤の石差の重み（0 ～ 1。呼び出し側が phase から決める）",
    "config": "評価の設定"
  },
  "戻り値": { "TempoDiscCandidate": "空き・石差・tempo・寄与・score" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面・設定・late_weight が不正な時、または move が合法手でない時",
    "std::domain_error": "tempo_disc_score が有限でない時"
  },
  "補足": ["探索はしない。相手の応手は 1 手分の合法手の有無だけを見る"]
}
*/
[[nodiscard]] TempoDiscCandidate evaluate_tempo_disc_candidate(
    const Board& board,
    Player side,
    Position move,
    double late_weight,
    const TempoDiscConfig& config);

/*
{
  "責務": { "evaluate_tempo_disc": "手番側の全合法手を tempo・石差の観点で評価し、候補ごとの結果を返す" },
  "処理": ["合法手の順序のまま、候補ごとに evaluate_tempo_disc_candidate を呼ぶ"],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "late_weight": "終盤の石差の重み（0 ～ 1）",
    "config": "評価の設定"
  },
  "戻り値": { "vector<TempoDiscCandidate>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定・late_weight が不正な時", "std::domain_error": "score が有限でない時" }
}
*/
[[nodiscard]] std::vector<TempoDiscCandidate> evaluate_tempo_disc(
    const Board& board,
    Player side,
    double late_weight,
    const TempoDiscConfig& config);

/*
{
  "責務": { "select_best_tempo_disc_candidate": "評価結果のうち tempo_disc_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、tempo_disc_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_tempo_disc の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_best_tempo_disc_candidate(
    const std::vector<TempoDiscCandidate>& candidates);

/*
{
  "責務": { "tempo_disc_diagnostics": "候補 1 手の tempo・石差の診断を、inspect 用のキーと文字列の組にする（tempo.* の名前）" },
  "処理": [
    "空きマス数・領域の偶奇の数・隣接領域・last_move_ownership・石差・相手の合法手の有無を tempo.* の名前で並べる",
    "tempo_effect と寄与（tempo.contribution.*）を並べる",
    "数値は小数点以下 6 桁の固定書式にする",
    "最後に tempo.score を付ける"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> tempo_disc_diagnostics(const TempoDiscCandidate& evaluation);

}  // namespace kadoka::othello::tempo_disc
