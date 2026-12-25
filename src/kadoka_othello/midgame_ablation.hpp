#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/midgame_evaluator.hpp"
#include "kadoka_othello/types.hpp"

// 中盤評価器（#328）の feature ablation と採否の判定（Issue #105）。
// 各 feature の weight を 0 にした設定（ablation）と、既定の設定（full）を同じ中盤の局面集合で比べる。
// 局面ごとに「full が参照手（reference）を選んだか」「ablation が選んだか」の対を数え、符号検定で採否を決める。
// 解放度（openness）の ablation は openness を使わない control を兼ねる。
// 実対局は行わない。参照手は呼び出し側が与える合成データの正解（外部の棋譜・学習データは読まない）。
namespace kadoka::othello::midgame_ablation {

// 判定規則の版。判定の閾値・手順を変えたら上げる
inline constexpr const char* kMidgameAblationProfileVersion = "midgame_ablation.v1";

/*
{
  "責務": { "MidgameAblationPosition": "ablation に使う 1 局面（中盤の局面・手番・参照手・slice）を保持する" },
  "フィールド": {
    "slice": "局面の区分名（例: early_midgame・late_midgame）。slice ごとの成績を見る時に使う",
    "board": "局面の盤面（8x8）",
    "side": "手番のプレイヤー",
    "reference_move": "参照手（合法手であること）。full と ablation が一致したかを数える基準"
  }
}
*/
struct MidgameAblationPosition {
    std::string slice;
    Board board{8};
    Player side{Player::Black};
    Position reference_move{};
};

/*
{
  "責務": { "MidgameAblationOptions": "判定の条件（最小局面数・slice の最小数・全体の有意水準）を保持する" },
  "フィールド": {
    "min_positions": "判定に必要な局面数の最小値（全体）。足りなければ insufficient_evidence",
    "min_positions_per_slice": "slice ごとの局面数の最小値。足りない slice は通過数に数えない",
    "required_passing_slices": "有意に正方向だった slice の最小数。1 slice だけで採用されるのを防ぐ",
    "family_alpha": "feature 全体の有意水準。feature 数で Bonferroni 補正して 1 回の比較に使う"
  }
}
*/
struct MidgameAblationOptions {
    std::size_t min_positions{200};
    std::size_t min_positions_per_slice{60};
    std::size_t required_passing_slices{2};
    double family_alpha{0.05};
};

/*
{
  "責務": { "MidgameFeatureSpec": "ablation の対象 1 つ（feature 名と、対応する weight の場所）を保持する" },
  "フィールド": {
    "name": "feature の名前（MidgameWeights のフィールド名と同じ）",
    "weight": "対応する weight へのメンバポインタ。ablation では 0 にする"
  }
}
*/
struct MidgameFeatureSpec {
    std::string name;
    double midgame::MidgameWeights::* weight;
};

/*
{
  "責務": { "SliceOutcome": "1 つの slice での、full と ablation の対の内訳を保持する" },
  "フィールド": {
    "slice": "slice の名前",
    "positions": "slice の局面数",
    "wins": "full は参照手を選び、ablation は選ばなかった局面数",
    "losses": "ablation は参照手を選び、full は選ばなかった局面数"
  }
}
*/
struct SliceOutcome {
    std::string slice;
    std::size_t positions{0};
    std::size_t wins{0};
    std::size_t losses{0};
};

/*
{
  "責務": { "FeatureOutcome": "1 つの feature の ablation の結果と採否を保持する" },
  "フィールド": {
    "feature": "feature の名前",
    "baseline_weight": "既定の設定での weight（0 なら既定では効いていない）",
    "positions": "局面数（全体）",
    "wins": "full だけが参照手を選んだ局面数（feature が正方向に効いた数）",
    "losses": "ablation だけが参照手を選んだ局面数（feature が負方向に効いた数）",
    "p_value": "符号検定（両側・正確）の p 値。対が無ければ 1",
    "passing_slices": "wins が losses より多く、局面数が min_positions_per_slice 以上の slice の数",
    "slices": "slice ごとの内訳（slice の名前の昇順）",
    "verdict": "採否。adopt（採用）・reject_negative（外すと改善＝害）・reject_no_effect（差が有意でない・対が無い）・reject_slice_dependency（有意だが正方向の slice が足りない）・insufficient_evidence（局面数不足）",
    "reason": "判定の根拠を短く書いた文字列（人が読むため）"
  }
}
*/
struct FeatureOutcome {
    std::string feature;
    double baseline_weight{0.0};
    std::size_t positions{0};
    std::size_t wins{0};
    std::size_t losses{0};
    double p_value{1.0};
    std::size_t passing_slices{0};
    std::vector<SliceOutcome> slices;
    std::string verdict;
    std::string reason;
};

/*
{
  "責務": { "MidgameAblationReport": "中盤 ablation の結果全体（判定の版・局面数・full の一致率・feature ごとの結果）を保持する" },
  "フィールド": {
    "profile_version": "判定規則の版（kMidgameAblationProfileVersion）",
    "position_count": "局面数",
    "full_agreement": "full が参照手を選んだ局面の割合（0 から 1）",
    "per_comparison_alpha": "1 feature あたりの有意水準（family_alpha を feature 数で割った値）",
    "options": "判定に使った条件",
    "features": "feature ごとの結果（MidgameFeatureSpec の順）"
  }
}
*/
struct MidgameAblationReport {
    std::string profile_version{kMidgameAblationProfileVersion};
    std::size_t position_count{0};
    double full_agreement{0.0};
    double per_comparison_alpha{0.0};
    MidgameAblationOptions options;
    std::vector<FeatureOutcome> features;
};

/*
{
  "責務": { "midgame_feature_specs": "中盤評価の全 feature（MidgameWeights の 19 項目）の ablation 対象の一覧を作る" },
  "処理": ["MidgameWeights の全フィールドを、宣言の順に 1 つずつ MidgameFeatureSpec にする"],
  "戻り値": { "vector<MidgameFeatureSpec>": "feature の一覧（名前は一意）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<MidgameFeatureSpec> midgame_feature_specs();

/*
{
  "責務": { "binomial_sign_p_value": "対の不一致数（wins と losses）から、両側・正確な符号検定の p 値を求める" },
  "処理": [
    "wins と losses の合計 n が 0 なら p 値は 1",
    "少ない方の数 k について、二項分布 B(n, 1/2) で k 以下の確率の和を 2 倍し、1 で切り上げる",
    "二項係数は対数（lgamma）で求め、桁あふれを防ぐ"
  ],
  "引数": {
    "wins": "正方向の対の数",
    "losses": "負方向の対の数"
  },
  "戻り値": { "double": "両側の p 値（0 から 1）" },
  "副作用": "なし"
}
*/
[[nodiscard]] double binomial_sign_p_value(std::size_t wins, std::size_t losses);

/*
{
  "責務": { "validate_midgame_ablation_options": "判定の条件を検査する（fail closed）" },
  "処理": [
    "min_positions と min_positions_per_slice が 1 以上であること",
    "required_passing_slices が 1 以上であること",
    "family_alpha が 0 より大きく 1 未満で有限であること"
  ],
  "引数": { "options": "検査する条件" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件に反する時" }
}
*/
void validate_midgame_ablation_options(const MidgameAblationOptions& options);

/*
{
  "責務": { "decide_feature_outcome": "1 つの feature の対の内訳から採否と根拠を決める（純粋な判定。局面は見ない）" },
  "処理": [
    "positions が min_positions 未満なら insufficient_evidence",
    "wins と losses の両方が 0 なら reject_no_effect（対が無い）",
    "p_value が per_comparison_alpha 以下でなければ reject_no_effect（有意でない）",
    "losses が wins より多ければ reject_negative（外すと改善する＝害）",
    "passing_slices が required_passing_slices 未満なら reject_slice_dependency",
    "それ以外は adopt"
  ],
  "引数": {
    "outcome": "判定する feature の内訳（verdict・reason・p_value・passing_slices を書き換える）",
    "options": "判定の条件",
    "per_comparison_alpha": "1 feature あたりの有意水準"
  },
  "戻り値": { "void": "outcome の verdict と reason を書き換える" },
  "副作用": "outcome を書き換える",
  "エラー": { "std::invalid_argument": "条件が不正な時、または wins・losses が positions と矛盾する時" }
}
*/
void decide_feature_outcome(
    FeatureOutcome& outcome,
    const MidgameAblationOptions& options,
    double per_comparison_alpha);

/*
{
  "責務": { "run_midgame_feature_ablation": "局面集合と既定の設定で、各 feature を 0 にした ablation を行い、採否つきの report を作る（決定的）" },
  "処理": [
    "条件と局面を検査する（参照手が合法手であること、盤面が 8x8 であること）",
    "baseline で局面ごとに mid_score の最大手を選び、参照手と一致したかを記録する（full）",
    "feature ごとに weight を 0 にした設定で同じ選択をし、full との対を slice ごとに数える（ablation）",
    "per_comparison_alpha = family_alpha / feature 数（dan_gate の multiple_comparison_alpha）",
    "各 feature を decide_feature_outcome で判定する"
  ],
  "引数": {
    "positions": "局面集合（空は不可）",
    "baseline": "既定の中盤設定（weight は full の値）",
    "options": "判定の条件"
  },
  "戻り値": { "MidgameAblationReport": "判定結果を含む report" },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "局面が空・参照手が合法手でない・盤面が 8x8 でない・条件が不正な時",
    "std::domain_error": "mid_score が有限でない時"
  }
}
*/
[[nodiscard]] MidgameAblationReport run_midgame_feature_ablation(
    const std::vector<MidgameAblationPosition>& positions,
    const midgame::MidgameConfig& baseline,
    const MidgameAblationOptions& options);

}  // namespace kadoka::othello::midgame_ablation
