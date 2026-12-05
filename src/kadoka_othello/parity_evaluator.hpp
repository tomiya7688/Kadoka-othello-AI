#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/empty_region.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::parity {

/*
{
  "責務": { "ParityWeights": "偶数理論の各 feature の weight を保持する。初期値であり、最終値は #333 の評価で決める" },
  "フィールド": {
    "enter_odd": "自分が奇数の空き領域へ入る時の加点（entry 領域が奇数の時だけ）",
    "enter_even": "自分が偶数の空き領域へ入る時の減点（entry 領域が偶数の時だけ。値は正の大きさ）",
    "odd_after": "着手後の奇数領域 1 つあたりの減点",
    "even_control": "着手後に空きマスのうち偶数領域に属する割合への加点（0 ～ 1 の値に掛ける）",
    "same_region": "相手の合法手のうち、候補で触れた領域へ返せる手 1 手あたりの加点（reply pairability）",
    "pass_flip": "候補の着手で相手が即時 pass になり、自分がもう一度打てる時の加点（pass_effect に掛ける）",
    "reverse_confidence_penalty": "逆 parity リスク 1（全部の奇数領域が相手に入れない）の時に parity_confidence を下げる量。0 なら逆 parity を無視する。0 ～ 1"
  },
  "補足": [
    "逆 parity リスクは weight の減点ではなく parity_confidence へ反映する（二重に数えないため）",
    "全 weight は有限であること（validate_parity_config で検査する）"
  ]
}
*/
struct ParityWeights {
    double enter_odd{1.0};
    double enter_even{1.0};
    double odd_after{0.5};
    double even_control{1.0};
    double same_region{0.5};
    double pass_flip{2.0};
    double reverse_confidence_penalty{1.0};
};

/*
{
  "責務": { "ParityConfig": "偶数理論の評価器の識別子・計算の有効条件・weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "min_parity_weight": "phase の parity weight がこの値以下の時は計算を省略する対象にする（0 ～ 1。既定の 0.01 は 0 に近いという意味）",
    "weights": "各 feature の weight"
  }
}
*/
struct ParityConfig {
    std::string profile_id{"parity_v1"};
    std::uint32_t profile_version{1};
    double min_parity_weight{0.01};
    ParityWeights weights{};
};

/*
{
  "責務": { "ParityContributions": "weight を掛けた寄与を項目ごとに保持する。classic 部分の合計に parity_confidence を掛けたものが classic_parity_score になる" },
  "フィールド": {
    "enter_odd": "奇数領域へ入る寄与（正）",
    "enter_even": "偶数領域へ入る寄与（負）",
    "odd_after": "着手後の奇数領域数による寄与（負）",
    "even_control": "着手後の偶数支配の寄与（正）",
    "same_region": "同じ領域への返しの寄与（正）",
    "pass_flip": "即時 pass で自分が続けて打てる寄与（正。classic とは別に加算する）"
  },
  "補足": ["即時 pass の時は classic の 5 項目を 0 にする（交互着手の前提が崩れるため）"]
}
*/
struct ParityContributions {
    double enter_odd{0.0};
    double enter_even{0.0};
    double odd_after{0.0};
    double even_control{0.0};
    double same_region{0.0};
    double pass_flip{0.0};
};

/*
{
  "責務": { "CandidateParity": "候補手 1 手について、着手前後の領域分解・反転リスク・寄与・score を保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "entry_region_id": "着手前に候補が属していた空き領域の id",
    "entry_region_size": "その領域の空きマス数（着手前）",
    "entry_region_parity": "その領域の偶奇（着手前）",
    "entry_region_contains_corner": "その領域が隅を含むか（metadata）",
    "region_count_after": "着手後の空き領域の数",
    "odd_region_count_after": "着手後の奇数領域の数",
    "even_region_count_after": "着手後の偶数領域の数",
    "region_sizes_after": "着手後の領域の大きさの昇順の列（size histogram の元）",
    "odd_mask_after": "着手後の奇数領域のマスの bit 集合",
    "even_mask_after": "着手後の偶数領域のマスの bit 集合",
    "even_control": "着手後の空きマスのうち偶数領域に属する割合（0 ～ 1）",
    "opponent_accessible_region_ids": "着手後に相手が合法手を持つ領域 id の昇順の列",
    "current_accessible_region_ids": "着手後に手番側が合法手を持つ領域 id の昇順の列（近似。相手の応手を挟まない）",
    "accessibility_asymmetry": "手番側の到達可能領域数 - 相手の到達可能領域数（診断用。weight は持たない）",
    "reply_pairability": "相手の合法手のうち、候補で触れた領域へ返せる手の数",
    "small_region_reply_count": "相手の合法手のうち、大きさ 2 以下の領域へ入る手の数（診断用）",
    "two_square_region_count": "着手後の大きさ 2 の領域の数（診断用）",
    "immediate_pass": "着手後に相手の合法手が 0 か",
    "pass_effect": "即時 pass で手番側がもう一度打てる時は 1、それ以外は 0",
    "reverse_parity_risk": "着手後の奇数領域のうち、相手が入れないものの割合（0 ～ 1）",
    "parity_confidence": "classic 項の信頼度（0 ～ 1）。1 - reverse_confidence_penalty * reverse_parity_risk を 0 ～ 1 に収めた値",
    "contributions": "項目ごとの寄与",
    "classic_parity_score": "classic 項（即時 pass の時は 0）の合計",
    "parity_score": "parity_confidence * classic_parity_score + pass_flip の寄与。大きいほど手番側に良い",
    "score": "parity_score を ScoreValue として表した値（Heuristic・SideToMove・Estimated）"
  },
  "補足": ["全て手番側から見た値。候補ごとに着手後の領域を分解し直す（元の size - 1 では判断しない）"]
}
*/
struct CandidateParity {
    Position move{};
    std::size_t entry_region_id{0};
    std::size_t entry_region_size{0};
    region::RegionParity entry_region_parity{region::RegionParity::Even};
    bool entry_region_contains_corner{false};
    std::size_t region_count_after{0};
    std::size_t odd_region_count_after{0};
    std::size_t even_region_count_after{0};
    std::vector<std::size_t> region_sizes_after;
    std::uint64_t odd_mask_after{0};
    std::uint64_t even_mask_after{0};
    double even_control{0.0};
    std::vector<std::size_t> opponent_accessible_region_ids;
    std::vector<std::size_t> current_accessible_region_ids;
    int accessibility_asymmetry{0};
    std::size_t reply_pairability{0};
    std::size_t small_region_reply_count{0};
    std::size_t two_square_region_count{0};
    bool immediate_pass{false};
    double pass_effect{0.0};
    double reverse_parity_risk{0.0};
    double parity_confidence{1.0};
    ParityContributions contributions{};
    double classic_parity_score{0.0};
    double parity_score{0.0};
    ScoreValue score{};
};

/*
{
  "責務": { "validate_parity_config": "偶数理論の評価設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "min_parity_weight が 0 以上 1 以下で有限であることを確認する",
    "全 weight が有限であることを確認する。reverse_confidence_penalty は 0 以上 1 以下"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_parity_config(const ParityConfig& config);

/*
{
  "責務": { "parity_evaluation_enabled": "phase の parity weight から、偶数理論の計算を行うかを決める（phase-gated compute）" },
  "処理": ["parity_weight が min_parity_weight を超える時だけ true にする"],
  "引数": {
    "parity_weight": "phase（#327）の parity weight（0 ～ 1）",
    "config": "評価の設定"
  },
  "戻り値": { "bool": "計算するなら true。parity_weight が 0 に近い中盤では false" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "parity_weight が有限でない、または 0 ～ 1 の外の時" },
  "補足": ["hot path では呼び出し側がこの関数で判定し、false の時は evaluate_parity を呼ばない"]
}
*/
[[nodiscard]] bool parity_evaluation_enabled(double parity_weight, const ParityConfig& config);

/*
{
  "責務": { "evaluate_parity_candidate": "指定した合法手 1 手を、着手前後の空き領域から偶数理論として評価する" },
  "処理": [
    "設定と盤面を検査し、手が合法かを rules::is_legal_move で確かめる",
    "着手前の領域分解から entry 領域の大きさ・偶奇・隅の有無を取る",
    "board の copy に手を適用し、着手後の領域を分解し直す",
    "相手の合法手が 0 なら immediate_pass とし、classic 項を 0 にして pass_effect を立てる",
    "相手の合法手を着手後の領域 id へ割り当て、到達可能領域・同領域への返し・小領域への手を数える",
    "着手後の奇数領域が相手に入れない割合から reverse_parity_risk と parity_confidence を決める",
    "classic 項を weight で合計し、parity_confidence を掛けて、pass_flip の寄与を足す"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定"
  },
  "戻り値": { "CandidateParity": "領域・反転リスク・寄与・score" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面・設定が不正な時、または move が合法手でない時",
    "std::domain_error": "parity_score が有限でない時"
  },
  "補足": ["探索はしない。相手の応手は 1 手分の到達可能性だけを見る"]
}
*/
[[nodiscard]] CandidateParity evaluate_parity_candidate(
    const Board& board,
    Player side,
    Position move,
    const ParityConfig& config);

/*
{
  "責務": { "evaluate_parity": "手番側の全合法手を偶数理論で評価し、候補ごとの結果を返す" },
  "処理": [
    "設定と盤面を検査する",
    "着手前の領域分解を 1 回だけ作り、各候補の entry 領域の参照に使う",
    "rules::legal_moves で合法手を派生し、合法手の順序のまま候補ごとに評価する"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "config": "評価の設定"
  },
  "戻り値": { "vector<CandidateParity>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定が不正な時", "std::domain_error": "parity_score が有限でない時" }
}
*/
[[nodiscard]] std::vector<CandidateParity> evaluate_parity(
    const Board& board,
    Player side,
    const ParityConfig& config);

/*
{
  "責務": { "select_best_parity_candidate": "評価結果のうち parity_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、parity_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_parity の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_best_parity_candidate(
    const std::vector<CandidateParity>& candidates);

/*
{
  "責務": { "parity_diagnostics": "候補 1 手の偶数理論の診断を、inspect 用のキーと文字列の組にする（parity.* の名前）" },
  "処理": [
    "entry・領域数・奇偶の数・region_sizes・mask・到達可能領域の id 列を parity.* の名前で並べる",
    "reply・pass・reverse の値と寄与（parity.contribution.*）を並べる",
    "数値は小数点以下 6 桁の固定書式、id の列はカンマ区切りにする",
    "最後に parity.score を付ける"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<AIDiagnostic>": "キーと値の組（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> parity_diagnostics(const CandidateParity& evaluation);

}  // namespace kadoka::othello::parity
