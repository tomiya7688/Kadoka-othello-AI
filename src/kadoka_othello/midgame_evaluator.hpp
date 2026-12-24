#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::midgame {

/*
{
  "責務": { "MidgameWeights": "中盤評価の各 feature の weight を保持する。各 weight の単位は feature ごとに下の補足に書く" },
  "フィールド": {
    "openness": "openness_unique_post 1 マスあたりの減点（解放度を第一判断にする）",
    "opp_mobility": "相手の合法手 1 手あたりの減点（小さいほど良い）",
    "pass_pressure": "相手の合法手が 0 の時だけ与える加点（即時 pass 圧力）",
    "reply_openness": "opp_best_openness 1 マスあたりの加点（相手の最も小さい応手でも解放度が大きい手を好む）",
    "potential": "potential_delta 1 単位あたりの加点",
    "frontier": "frontier_delta（自分の frontier 増加数）1 つあたりの減点",
    "corner": "corner_gain（今回の手で隅を取った数）1 つあたりの加点",
    "corner_concession": "新たに相手の隅の合法手が出た数 1 つあたりの減点",
    "x_risk": "隅が空の X（隣接隅が空の X 打ち）1 つあたりの減点（soft。禁止しない）",
    "c_risk": "隅が空の C（隣接隅が空の C 打ち）1 つあたりの減点（soft。禁止しない）",
    "edge": "安全な辺の石 1 つあたりの小さな加点（隅と C を除く辺）",
    "stable": "stable_delta 1 つあたりの加点（隅の石のみ。重複加点を避けるため小さい）",
    "forced_pressure": "相手の合法手が 1 手の時の加点（強制圧力の補助）",
    "quiet": "is_zero_openness（中割りで解放度 0）の時の加点",
    "disc_gain": "返した石の数 1 つあたりの加点。中盤では 0（石数で選ばない）",
    "disc_difference": "着手後の石差 1 つあたりの加点。中盤では 0",
    "frontier_normalized": "frontier_normalized_difference 1 単位あたりの減点（板面積で正規化した自分の frontier 過多。既定 0 は観測のみ）",
    "exposure": "exposure_normalized 1 単位あたりの減点（新たに露出した自分の石。既定 0 は観測のみ）",
    "flip_cost": "flip_cost 1 単位あたりの減点（大量返し × 露出の交互作用。既定 0 は観測のみ）"
  },
  "補足": [
    "既定値は初期値であり、最終値は評価による調整（#441 系）で決める。ここでは weight を魔法の数で隠さず、この構造体に明示する",
    "全ての値は有限の実数であること（validate_midgame_config で検査する）"
  ]
}
*/
struct MidgameWeights {
    double openness{1.0};
    double opp_mobility{1.0};
    double pass_pressure{6.0};
    double reply_openness{0.5};
    double potential{0.5};
    double frontier{0.7};
    double corner{8.0};
    double corner_concession{10.0};
    double x_risk{6.0};
    double c_risk{3.0};
    double edge{0.3};
    double stable{0.5};
    double forced_pressure{1.0};
    double quiet{1.0};
    double disc_gain{0.0};
    double disc_difference{0.0};
    double frontier_normalized{0.0};
    double exposure{0.0};
    double flip_cost{0.0};
};

/*
{
  "責務": { "MidgameConfig": "中盤評価器の識別子・計算の有効無効・weight を保持する。評価結果の再現に必要な設定をまとめる" },
  "フィールド": {
    "profile_id": "評価 profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "評価 profile の版（1 以上）",
    "enable_sum_pre_metric": "true なら互換の openness_sum_pre も計算して診断に出す。標準の判断には使わない",
    "enable_reply_openness": "true なら 1 応答分析（opp_best_openness）を計算する。計算 budget が厳しい時は false にする",
    "weights": "各 feature の weight"
  }
}
*/
struct MidgameConfig {
    std::string profile_id{"midgame_openness_v1"};
    std::uint32_t profile_version{1};
    bool enable_sum_pre_metric{false};
    bool enable_reply_openness{true};
    MidgameWeights weights{};
};

/*
{
  "責務": { "CandidateFeatures": "候補手 1 手について、適用後の盤面から得た raw feature（重み付け前の値）を保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "flipped_count": "返した石の数（中割り・大量返しの判定に使う。加点は disc_gain の weight で決める）",
    "openness_unique_post": "標準の解放度。返った石に 8 近傍で接する、着手後も空いているマスの unique 数（小さいほど良い）",
    "openness_normalized": "openness_unique_post / 板面積（一辺の 2 乗）。盤の大きさに依らない比で、判断には既定で使わず観測のみ",
    "openness_sum_pre": "互換の解放度。着手前盤面で各返却石の周囲の空きを個別に数えた和。enable_sum_pre_metric が false の時は空",
    "is_zero_openness": "openness_unique_post が 0 か（標準解放度 0 の中割り）",
    "opp_mobility": "着手後の相手の合法手数（0 は pass 圧力、1 は強制圧力）",
    "own_potential_mobility": "着手後、相手の石に接する空きマスの unique 数（自分の潜在 mobility）",
    "opp_potential_mobility": "着手後、自分の石に接する空きマスの unique 数（相手の潜在 mobility）",
    "potential_delta": "own_potential_mobility - opp_potential_mobility",
    "own_frontier": "着手後の自分の frontier 石の数（8 近傍に空きを 1 つ以上持つ石）",
    "opp_frontier": "着手後の相手の frontier 石の数",
    "frontier_delta": "自分の frontier の増加数（着手後 - 着手前）。増えるほど不利",
    "own_frontier_before": "着手前の自分の frontier 石の数",
    "opp_frontier_before": "着手前の相手の frontier 石の数",
    "opp_frontier_delta": "相手の frontier の増加数（着手後 - 着手前）。増えるほど相手に前線が増えた",
    "frontier_ratio": "自分の石のうち frontier 石の割合（自分の石が無い時は 0）",
    "frontier_normalized_difference": "(自分の frontier - 相手の frontier) / (両者の合計)。両者 0 の時は 0。盤面の大きさに依らない",
    "frontier_delta_normalized": "frontier_delta / 板面積（一辺の 2 乗）",
    "exposed_new": "着手後の自分の石のうち、新たに frontier になった数（返した石と置いた石を含む）",
    "exposure_normalized": "exposed_new / 板面積",
    "flip_cost": "返した石の数 × exposed_new / 板面積（大量返しと露出の交互作用。中盤では weight 0 の既定で観測のみ）",
    "board_area": "板面積（一辺の 2 乗）。正規化の分母",
    "opp_best_openness": "相手の各合法手の後の解放度の最小値。enable_reply_openness が false か相手に合法手が無い時は空",
    "corner_gain": "今回の手で隅を取った数（0 か 1）",
    "opponent_corner_count": "着手後に相手が隅へ打てる合法手の数（診断用）",
    "corner_concession": "着手前には相手が打てず、着手後に相手が打てるようになった隅の数",
    "unsafe_x": "自分の X 石のうち、隣接隅が空のもの（隅を取られる危険）の数",
    "unsafe_c": "自分の C 石のうち、隣接隅が空のもの（隅を取られる危険）の数",
    "safe_edge": "自分の辺の石のうち、隅と C を除いたものの数",
    "stable_delta": "自分の隅の石数の増加（隅の石は反転しないため確実に安定）",
    "forced_pressure": "相手の合法手が 1 手か",
    "disc_gain": "返した石の数（weight は既定で 0）",
    "disc_difference": "着手後の自分の石数 - 相手の石数（weight は既定で 0）"
  },
  "補足": [
    "全て手番側（side_to_move）から見た値。相手の値は相手の手番で反転して扱う",
    "stable は本リポジトリに #394 の proven stable primitive が無いため、隅のみを確実な安定石として数える（推測の安定石は使わない）"
  ]
}
*/
struct CandidateFeatures {
    Position move{};
    std::size_t flipped_count{0};
    std::size_t openness_unique_post{0};
    double openness_normalized{0.0};
    std::optional<std::size_t> openness_sum_pre;
    bool is_zero_openness{false};
    std::size_t opp_mobility{0};
    std::size_t own_potential_mobility{0};
    std::size_t opp_potential_mobility{0};
    int potential_delta{0};
    std::size_t own_frontier{0};
    std::size_t opp_frontier{0};
    int frontier_delta{0};
    std::size_t own_frontier_before{0};
    std::size_t opp_frontier_before{0};
    int opp_frontier_delta{0};
    double frontier_ratio{0.0};
    double frontier_normalized_difference{0.0};
    double frontier_delta_normalized{0.0};
    std::size_t exposed_new{0};
    double exposure_normalized{0.0};
    double flip_cost{0.0};
    std::size_t board_area{0};
    std::optional<std::size_t> opp_best_openness;
    int corner_gain{0};
    std::size_t opponent_corner_count{0};
    std::size_t corner_concession{0};
    std::size_t unsafe_x{0};
    std::size_t unsafe_c{0};
    std::size_t safe_edge{0};
    int stable_delta{0};
    bool forced_pressure{false};
    int disc_gain{0};
    int disc_difference{0};
};

/*
{
  "責務": { "CandidateContributions": "raw feature に weight を掛けた寄与を feature ごとに保持する。合計が mid_score になる" },
  "フィールド": {
    "openness": "解放度の寄与（負の値）",
    "opp_mobility": "相手の合法手数の寄与（負の値）",
    "pass_pressure": "相手の合法手 0 の時の寄与（正の値）",
    "reply_openness": "1 応答分析の寄与（正の値）",
    "potential": "潜在 mobility 差の寄与",
    "frontier": "frontier 増加の寄与（負の値）",
    "corner": "隅を取った寄与（正の値）",
    "corner_concession": "相手に隅を渡した寄与（負の値）",
    "x_risk": "X 石の危険の寄与（負の値）",
    "c_risk": "C 石の危険の寄与（負の値）",
    "edge": "安全な辺の寄与（正の値）",
    "stable": "安定石の寄与（正の値）",
    "forced_pressure": "強制圧力の寄与（正の値）",
    "quiet": "中割り（解放度 0）の寄与（正の値）",
    "disc_gain": "返し数の寄与（既定では 0）",
    "disc_difference": "石差の寄与（既定では 0）",
    "frontier_normalized": "正規化した frontier 差の寄与（負の値。既定では 0）",
    "exposure": "正規化した新規露出の寄与（負の値。既定では 0）",
    "flip_cost": "大量返し × 露出の寄与（負の値。既定では 0）"
  }
}
*/
struct CandidateContributions {
    double openness{0.0};
    double opp_mobility{0.0};
    double pass_pressure{0.0};
    double reply_openness{0.0};
    double potential{0.0};
    double frontier{0.0};
    double corner{0.0};
    double corner_concession{0.0};
    double x_risk{0.0};
    double c_risk{0.0};
    double edge{0.0};
    double stable{0.0};
    double forced_pressure{0.0};
    double quiet{0.0};
    double disc_gain{0.0};
    double disc_difference{0.0};
    double frontier_normalized{0.0};
    double exposure{0.0};
    double flip_cost{0.0};

    /*
    {
      "責務": { "total": "全寄与の合計を返す" },
      "戻り値": { "double": "全 feature の寄与の和（mid_score と同じ値）" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] double total() const noexcept;
};

/*
{
  "責務": { "CandidateEvaluation": "候補手 1 手の評価結果。raw feature・寄与・mid_score を診断用にまとめて保持する" },
  "フィールド": {
    "features": "raw feature（重み付け前）",
    "contributions": "weight 付きの寄与",
    "mid_score": "中盤評価の合計。手番側から見て大きいほど良い",
    "score": "mid_score を ScoreValue として表した値（Heuristic・SideToMove・Estimated）"
  },
  "補足": ["mid_score は contributions.total() と一致する"]
}
*/
struct CandidateEvaluation {
    CandidateFeatures features{};
    CandidateContributions contributions{};
    double mid_score{0.0};
    ScoreValue score{};
};

/*
{
  "責務": { "validate_midgame_config": "中盤評価の設定を検査し、不正なら例外にする（fail closed）" },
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
void validate_midgame_config(const MidgameConfig& config);

/*
{
  "責務": { "validate_midgame_board": "評価に使う盤面が 8x8 で、全マスが有効な Cell であることを検査する" },
  "引数": { "board": "検査する盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面のサイズが 8 でない時、または不正な Cell の値がある時" }
}
*/
void validate_midgame_board(const Board& board);

/*
{
  "責務": { "count_openness_unique_post": "着手後の盤面と返した石から、標準の解放度（unique 数）を数える" },
  "処理": [
    "返した石ごとに 8 近傍を調べ、着手後に空きのマスを重複なく集める",
    "集めたマスの数を返す"
  ],
  "引数": {
    "after": "着手後の盤面（返した石と置いた石は既に反映されている）",
    "flips": "返した石の位置の列"
  },
  "戻り値": { "size_t": "重複を除いた空きマスの数。小さいほど解放度が低い" },
  "副作用": "なし",
  "補足": ["着手したマスは着手後は埋まっているため数えない"]
}
*/
[[nodiscard]] std::size_t count_openness_unique_post(const Board& after, const std::vector<Position>& flips);

/*
{
  "責務": { "count_openness_sum_pre": "着手前の盤面で、返す石ごとの周囲の空きを個別に数えた和（互換 metric）を求める" },
  "処理": [
    "返した石ごとに 8 近傍の空きを着手前の盤面で数える",
    "重複する空きも数えるため、unique 数より大きくなり得る"
  ],
  "引数": {
    "before": "着手前の盤面",
    "flips": "返した石の位置の列"
  },
  "戻り値": { "size_t": "各返却石の周囲の空きの和" },
  "副作用": "なし",
  "補足": ["着手するマスは着手前は空きなので、返した石の周囲にあれば数える（互換の定義どおり）"]
}
*/
[[nodiscard]] std::size_t count_openness_sum_pre(const Board& before, const std::vector<Position>& flips);

/*
{
  "責務": { "normalize_by_board_area": "値を板面積（一辺の 2 乗）で割り、盤面の大きさに依らない比にする" },
  "処理": [
    "板面積 board_size * board_size を求める",
    "value を板面積で割って返す"
  ],
  "引数": {
    "value": "正規化する値（負の値も可）",
    "board_size": "一辺のマス数（1 以上）"
  },
  "戻り値": { "double": "value / (board_size * board_size)" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "board_size が 0 の時" },
  "補足": ["評価本体は 8x8 専用だが、正規化の式は 6・8・10 など任意の一辺で同じに働く"]
}
*/
[[nodiscard]] double normalize_by_board_area(double value, std::size_t board_size);

/*
{
  "責務": { "evaluate_midgame_candidate": "指定した合法手 1 手を、中盤評価の raw feature と寄与に分けて評価する" },
  "処理": [
    "盤面・設定を検査する",
    "手が合法かを rules::flips_for_move で確かめる",
    "board の copy に手を適用し、適用後の盤面から feature を作る",
    "enable_reply_openness が true なら、相手の各合法手の後の解放度の最小値を 1 応答分だけ求める",
    "weight を掛けて寄与を作り、合計を mid_score とする"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "move": "評価する候補手",
    "config": "評価の設定"
  },
  "戻り値": { "CandidateEvaluation": "raw feature・寄与・mid_score・ScoreValue" },
  "副作用": "なし（board は変更しない）",
  "エラー": {
    "std::invalid_argument": "盤面・設定が不正な時、または move が合法手でない時",
    "std::domain_error": "mid_score が有限でない時"
  },
  "補足": ["探索はしない。相手の応手は 1 手分だけ見る"]
}
*/
[[nodiscard]] CandidateEvaluation evaluate_midgame_candidate(
    const Board& board,
    Player side,
    Position move,
    const MidgameConfig& config);

/*
{
  "責務": { "evaluate_midgame": "手番側の全合法手を中盤評価し、候補ごとの結果を返す" },
  "処理": [
    "盤面・設定を検査する",
    "rules::legal_moves で board と side から合法手を派生する（呼び出し側から候補を受け取らない）",
    "候補ごとに evaluate_midgame_candidate と同じ計算をする（合法手の順序を保つ）"
  ],
  "引数": {
    "board": "評価する局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "config": "評価の設定"
  },
  "戻り値": { "vector<CandidateEvaluation>": "合法手ごとの評価。合法手が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面・設定が不正な時", "std::domain_error": "mid_score が有限でない時" }
}
*/
[[nodiscard]] std::vector<CandidateEvaluation> evaluate_midgame(
    const Board& board,
    Player side,
    const MidgameConfig& config);

/*
{
  "責務": { "select_best_midgame_candidate": "評価結果のうち mid_score が最大の候補の添字を返す" },
  "処理": ["先頭から見て、mid_score が最大で最初に現れた候補を選ぶ（同点は先頭を優先する）"],
  "引数": { "candidates": "evaluate_midgame の結果" },
  "戻り値": { "optional<size_t>": "候補の添字。候補が無い時は空" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::optional<std::size_t> select_best_midgame_candidate(
    const std::vector<CandidateEvaluation>& candidates);

/*
{
  "責務": { "CandidateDelta": "候補 1 手を、最善の候補との差分として表す。順位付けと診断に使う" },
  "フィールド": {
    "index": "evaluate_midgame の結果での候補の添字（元の合法手の順序）",
    "mid_score": "この候補の mid_score",
    "delta_from_best": "mid_score - 最善候補の mid_score。最善候補は 0、他は 0 以下",
    "contribution_delta_from_best": "この候補の寄与 - 最善候補の寄与（feature ごと）。delta_from_best と合計が一致する"
  },
  "補足": ["候補の差分は既に計算した寄与の差だけで求める。盤面の再計算や探索はしない"]
}
*/
struct CandidateDelta {
    std::size_t index{0};
    double mid_score{0.0};
    double delta_from_best{0.0};
    CandidateContributions contribution_delta_from_best{};
};

/*
{
  "責務": { "contribution_difference": "2 つの寄与の feature ごとの差（lhs - rhs）を作る" },
  "処理": ["各 feature について lhs の値から rhs の値を引く"],
  "引数": {
    "lhs": "引かれる側の寄与",
    "rhs": "引く側の寄与"
  },
  "戻り値": { "CandidateContributions": "feature ごとの差。total() は lhs.total() - rhs.total() と一致する" },
  "副作用": "なし"
}
*/
[[nodiscard]] CandidateContributions contribution_difference(
    const CandidateContributions& lhs,
    const CandidateContributions& rhs);

/*
{
  "責務": { "rank_midgame_candidates": "評価結果を mid_score の大きい順に並べ、最善手との差分を付ける" },
  "処理": [
    "mid_score が最大の候補を最善とする（同点は元の添字が小さい方を先にする）",
    "各候補について最善との差（mid_score と feature ごとの寄与）を求める",
    "mid_score の大きい順に並べて返す"
  ],
  "引数": { "candidates": "evaluate_midgame の結果（mid_score は有限であること）" },
  "戻り値": { "vector<CandidateDelta>": "順位順の差分の列。候補が無い時は空" },
  "副作用": "なし",
  "エラー": { "std::domain_error": "候補の mid_score が有限でない時（念のための検査）" },
  "補足": ["先頭の要素の index は select_best_midgame_candidate と一致する"]
}
*/
[[nodiscard]] std::vector<CandidateDelta> rank_midgame_candidates(
    const std::vector<CandidateEvaluation>& candidates);

/*
{
  "責務": { "phase_weighted_midgame_score": "mid_score に phase の中盤 weight を掛け、phase の重み付きの中盤スコアにする" },
  "処理": [
    "blend の各 weight が 0 以上 1 以下で有限であることを検査する",
    "mid_score に blend.midgame_weight を掛けて返す"
  ],
  "引数": {
    "mid_score": "中盤評価の合計（有限であること）",
    "blend": "局面の phase の weight（PhaseBlend）"
  },
  "戻り値": { "double": "midgame_weight * mid_score" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "blend の weight が範囲外・非有限の時",
    "std::domain_error": "mid_score または結果が有限でない時"
  },
  "補足": ["同じ局面の候補はすべて同じ係数で掛かるため、候補の順位は変わらない（phase は比較の尺度を決めるだけ）"]
}
*/
[[nodiscard]] double phase_weighted_midgame_score(double mid_score, const phase::PhaseBlend& blend);

/*
{
  "責務": { "midgame_diagnostic_fields": "候補 1 手の診断値を、名前付きの数値の列として並べる（ログや inspect 用）" },
  "処理": [
    "raw feature を midgame.raw.* の名前で並べる（無効な任意項目は含めない）",
    "寄与を midgame.contribution.* の名前で並べる",
    "midgame.mid_score を最後に付ける"
  ],
  "引数": { "evaluation": "診断する候補の評価結果" },
  "戻り値": { "vector<pair<string,double>>": "名前と数値の組" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::pair<std::string, double>> midgame_diagnostic_fields(
    const CandidateEvaluation& evaluation);

}  // namespace kadoka::othello::midgame
