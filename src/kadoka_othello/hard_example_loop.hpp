#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/relabel_planner.hpp"

namespace kadoka::othello {

inline constexpr const char* kHardExampleCycleFormat = "kadoka.hard_example_cycle.v1";

/*
{
  "責務": { "HardExampleReason": "局面が hard example として選ばれた理由を表す（Issue #140）" },
  "値": {
    "kUncertainty": "モデルの不確実性（confidence の低さ）",
    "kTeacherDisagreement": "教師・engine どうしの不一致",
    "kHighRegret": "最善手との差（regret）が大きい",
    "kModelSearchMismatch": "モデルの最善手と探索の最善手が違う",
    "kValueError": "モデルの値と教師の値の誤差が大きい",
    "kRareRoute": "出現の少ない経路（rare route）",
    "kRecentFailure": "直近の対局で失敗した局面"
  },
  "補足": ["1件の局面が複数の理由を持てる。理由は provenance として残す"]
}
*/
enum class HardExampleReason : std::uint8_t {
    kUncertainty = 0,
    kTeacherDisagreement = 1,
    kHighRegret = 2,
    kModelSearchMismatch = 3,
    kValueError = 4,
    kRareRoute = 5,
    kRecentFailure = 6,
};

/*
{
  "責務": { "RelabelBudgetTier": "hard example を再評価する時の強さの段階（#136 の計画器へ接続する）" },
  "値": {
    "kNone": "再評価しない（予算を使わない）",
    "kMedium": "単一 engine で再評価する（T3）",
    "kDeep": "強い ensemble で再評価する（T2）",
    "kExact": "exact で再評価する（T0。exact の対象の局面だけ）"
  }
}
*/
enum class RelabelBudgetTier : std::uint8_t {
    kNone = 0,
    kMedium = 1,
    kDeep = 2,
    kExact = 3,
};

/*
{
  "責務": { "HardExampleSignals": "1局面の hard example の入力シグナルを保持する。値は呼び出し側が既存の評価から作る" },
  "フィールド": {
    "source_id": "データ源の識別子（quota の単位）",
    "game_id": "対局の識別子。holdout の分割と乱数の単位に使う",
    "ply": "手数",
    "slice_id": "盤面size と段階の区分（例: 8x8/midgame）。学習器の単位",
    "board_size": "盤面の一辺（6・8・10）",
    "legal_move_count": "合法手の数（relabel 計画の入力）",
    "uncertainty": "モデルの不確実性（0〜1）",
    "teacher_disagreement": "教師どうしの不一致（0〜1）",
    "regret": "最善手との差（0以上。教師の値の単位）",
    "model_search_mismatch": "モデルの最善手と探索の最善手が違うか",
    "value_error": "モデルの値と教師の値の差の絶対値（0以上）",
    "rare_route": "出現の少ない経路か",
    "recent_failure": "直近の対局で失敗したか",
    "exact_eligible": "exact の対象（空きマスが閾値以下）か"
  }
}
*/
struct HardExampleSignals {
    std::string source_id;
    std::string game_id;
    std::size_t ply{0};
    std::string slice_id;
    std::size_t board_size{8};
    std::size_t legal_move_count{8};
    double uncertainty{0.0};
    double teacher_disagreement{0.0};
    double regret{0.0};
    bool model_search_mismatch{false};
    double value_error{0.0};
    bool rare_route{false};
    bool recent_failure{false};
    bool exact_eligible{false};
};

/*
{
  "責務": { "HardExampleWeights": "各理由の重みと、理由を成立させる閾値を定める差替え可能な設定" },
  "フィールド": {
    "*_weight": "各シグナルの重み（0以上の有限値）。score は各シグナルの 0〜1 の値に重みを掛けた和",
    "regret_scale": "regret をこの値で割って 0〜1 へ丸める（正の値）",
    "value_error_scale": "value_error をこの値で割って 0〜1 へ丸める（正の値）",
    "reason_threshold": "0〜1 の値がこれ以上なら理由として記録する（0超1以下）"
  },
  "補足": ["既定値は差替え可能な初期値で、正しい定義ではない（#140 の検証で見直す）"]
}
*/
struct HardExampleWeights {
    double uncertainty_weight{1.0};
    double teacher_disagreement_weight{1.0};
    double regret_weight{1.0};
    double model_search_mismatch_weight{0.5};
    double value_error_weight{1.0};
    double rare_route_weight{0.25};
    double recent_failure_weight{0.25};
    double regret_scale{1.0};
    double value_error_scale{1.0};
    double reason_threshold{0.5};
};

/*
{
  "責務": { "HardExampleRecipe": "学習に入れる時の混合比率（base・hard・rare・recent）を定める" },
  "フィールド": {
    "base_ratio": "一般の局面（base pool）の比率",
    "hard_ratio": "hard pool（score が medium 以上）の比率",
    "rare_ratio": "rare route pool の比率",
    "recent_ratio": "recent failure pool の比率"
  },
  "補足": ["4つの比率は 0 以上で、合計が 1（誤差 1e-9 以内）でなければならない。hard だけへ偏るのを防ぐ"]
}
*/
struct HardExampleRecipe {
    double base_ratio{0.5};
    double hard_ratio{0.3};
    double rare_ratio{0.1};
    double recent_ratio{0.1};
};

/*
{
  "責務": { "HardExampleEntry": "データセットの1局面。教師の値・世代・holdout の印を持つ" },
  "フィールド": {
    "sample_id": "局面の識別子（game_id@ply）。重複の上限の単位",
    "signals": "hard example の入力シグナル",
    "label_value": "現在の教師の値",
    "label_generation": "この値を付けた世代（再評価のたびに増える）",
    "holdout": "固定 holdout か。真なら学習・再評価・選択へ入れない",
    "last_tier": "直近の再評価の段階"
  }
}
*/
struct HardExampleEntry {
    std::string sample_id;
    HardExampleSignals signals;
    double label_value{0.0};
    std::uint64_t label_generation{0};
    bool holdout{false};
    RelabelBudgetTier last_tier{RelabelBudgetTier::kNone};
};

/*
{
  "責務": { "HardExampleScore": "1局面の hard example の得点と成立した理由を返す" },
  "フィールド": {
    "score": "各シグナルの 0〜1 の値に重みを掛けた和（0 以上）",
    "reasons": "閾値以上だったシグナルの理由（順序は HardExampleReason の値順）"
  }
}
*/
struct HardExampleScore {
    double score{0.0};
    std::vector<HardExampleReason> reasons;
};

/*
{
  "責務": { "HardExampleOptions": "1周の選択・予算・gate の設定を定める" },
  "フィールド": {
    "weights": "理由の重みと閾値",
    "recipe": "混合比率",
    "max_selected": "1周で選ぶ最大件数",
    "max_duplicates_per_position": "同じ sample_id を選ぶ最大件数（同じ局面の大量重複を防ぐ）",
    "medium_threshold": "この score 以上を hard pool とし、再評価の対象にする",
    "deep_threshold": "この score 以上を deep 以上の段階にする（deep_threshold ≥ medium_threshold）",
    "relabel_unit_budget": "1周で使う再評価の予算（relabel 計画の見込み engine 呼び出し・nodes の合計単位）",
    "exact_nodes_estimate": "exact 1局面の nodes の見込み（exact 段階の計画の入力）",
    "holdout_modulus": "holdout の分割（game_id の hash を この値で割った余りが 0 の game を holdout）",
    "gate_min_improvement": "候補の holdout 誤差が champion よりこの値を超えて小さい時だけ昇格する（0以上。0 の時は厳密に小さい時だけ）",
    "seed": "混合の抽選の seed。同じ入力・seed からは同じ選択を返す"
  }
}
*/
struct HardExampleOptions {
    HardExampleWeights weights;
    HardExampleRecipe recipe;
    std::size_t max_selected{16};
    std::size_t max_duplicates_per_position{1};
    double medium_threshold{0.5};
    double deep_threshold{1.2};
    double relabel_unit_budget{100.0};
    std::uint64_t exact_nodes_estimate{4000};
    std::size_t holdout_modulus{5};
    double gate_min_improvement{0.0};
    std::uint64_t seed{1};
};

/*
{
  "責務": { "IHardExampleReevaluator": "選ばれた局面を強い教師で再評価する差替え可能な口。実際の engine 呼び出しは実装側が持つ" },
  "メソッド": {
    "reevaluate": "局面と段階を受け取り、再評価した教師の値を返す（副作用は実装側に任せる）"
  },
  "補足": ["テストと合成検証では決定的な実装を使う。学習データは使わない"]
}
*/
class IHardExampleReevaluator {
public:
    virtual ~IHardExampleReevaluator() = default;

    /*
    {
      "責務": { "reevaluate": "1局面を指定の段階で再評価し、新しい教師の値を返す" },
      "引数": {
        "entry": "再評価する局面（holdout ではない）",
        "tier": "再評価の段階（kNone 以外）"
      },
      "戻り値": { "double": "再評価後の教師の値" },
      "副作用": "実装が決める（外部の engine を呼ぶなら、その呼び出しを含む）"
    }
    */
    [[nodiscard]] virtual double reevaluate(const HardExampleEntry& entry, RelabelBudgetTier tier) = 0;
};

/*
{
  "責務": { "SliceMeanModel": "slice 別の平均値で予測する単純な学習器。合成検証の候補・champion として使う" },
  "フィールド": {
    "generation": "この学習器の世代",
    "mean_by_slice": "slice_id ごとの教師の平均値",
    "global_mean": "未知の slice に使う全体の平均値"
  },
  "補足": ["実際の NN の再学習ではない。ループの gate と世代管理を検証するための代用品"]
}
*/
struct SliceMeanModel {
    std::uint64_t generation{0};
    std::map<std::string, double> mean_by_slice;
    double global_mean{0.0};
};

/*
{
  "責務": { "HardExampleSelectedItem": "選ばれた1局面と、再評価の結果（provenance）を表す" },
  "フィールド": {
    "entry_index": "入力配列での位置",
    "score": "hard example の得点",
    "reasons": "成立した理由",
    "bucket": "選ばれた混合の pool（hard・recent・rare・base のいずれか）",
    "tier": "再評価の段階（予算の判定前に決めた段階）",
    "relabel_units": "再評価の見込みの予算単位",
    "relabeled": "予算内で実際に再評価したか"
  }
}
*/
struct HardExampleSelectedItem {
    std::size_t entry_index{0};
    double score{0.0};
    std::vector<HardExampleReason> reasons;
    std::string bucket;
    RelabelBudgetTier tier{RelabelBudgetTier::kNone};
    double relabel_units{0.0};
    bool relabeled{false};
};

/*
{
  "責務": { "HardExampleCycleReport": "1周（選ぶ→再評価→データ更新→候補→gate）の結果と provenance を表す" },
  "フィールド": {
    "generation": "この周で作った候補の世代",
    "pool_size": "データセットの局面数",
    "holdout_size": "固定 holdout の局面数",
    "mined_count": "理由が1つ以上ある（学習に使う側の）局面数",
    "reason_counts": "理由ごとの件数（理由名 → 件数）",
    "selected": "選ばれた局面の一覧（provenance）",
    "relabeled_count": "実際に再評価した件数",
    "relabel_units_used": "使った再評価の予算単位",
    "holdout_error_before": "昇格前の champion の holdout 平均絶対誤差",
    "holdout_error_after": "候補の holdout 平均絶対誤差",
    "promoted": "候補を champion へ昇格したか",
    "champion_generation": "周の終了後の champion の世代"
  }
}
*/
struct HardExampleCycleReport {
    std::uint64_t generation{0};
    std::size_t pool_size{0};
    std::size_t holdout_size{0};
    std::size_t mined_count{0};
    std::map<std::string, std::size_t> reason_counts;
    std::vector<HardExampleSelectedItem> selected;
    std::size_t relabeled_count{0};
    double relabel_units_used{0.0};
    double holdout_error_before{0.0};
    double holdout_error_after{0.0};
    bool promoted{false};
    std::uint64_t champion_generation{0};
};

/*
{
  "責務": { "hard_example_reason_name": "理由の JSON 用の名前を返す（Issue #140）" },
  "引数": { "reason": "名前を返す理由" },
  "戻り値": { "string_view": "uncertainty・teacher_disagreement・high_regret・model_search_mismatch・value_error・rare_route・recent_failure のいずれか" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string_view hard_example_reason_name(HardExampleReason reason) noexcept;

/*
{
  "責務": { "relabel_budget_tier_name": "再評価の段階の JSON 用の名前を返す（Issue #140）" },
  "引数": { "tier": "名前を返す段階" },
  "戻り値": { "string_view": "none・medium・deep・exact のいずれか" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string_view relabel_budget_tier_name(RelabelBudgetTier tier) noexcept;

/*
{
  "責務": { "score_hard_example": "1局面のシグナルから hard example の得点と理由を求める純粋関数（Issue #140）" },
  "処理": [
    "重みと閾値の値を検査する（有限・0以上・閾値は0超1以下・scale は正）",
    "uncertainty と teacher_disagreement は 0〜1 に丸め、regret と value_error は scale で割って 0〜1 に丸める",
    "mismatch・rare_route・recent_failure は真なら 1、偽なら 0",
    "各 0〜1 の値に重みを掛けた和を score にする。閾値以上の値の理由を記録する"
  ],
  "引数": {
    "signals": "1局面のシグナル",
    "weights": "重みと閾値"
  },
  "戻り値": { "HardExampleScore": "得点と成立した理由" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "シグナルの値が有限でない・負、または重みや閾値が範囲外" }
}
*/
[[nodiscard]] HardExampleScore score_hard_example(
    const HardExampleSignals& signals,
    const HardExampleWeights& weights);

/*
{
  "責務": { "choose_relabel_tier": "得点から再評価の段階を決める（適応的な予算。Issue #140）" },
  "処理": [
    "score が medium_threshold 未満なら kNone（再評価しない）",
    "score が deep_threshold 以上で exact の対象なら kExact",
    "score が deep_threshold 以上なら kDeep",
    "それ以外は kMedium"
  ],
  "引数": {
    "score": "hard example の得点",
    "exact_eligible": "exact の対象か",
    "options": "閾値を含む設定"
  },
  "戻り値": { "RelabelBudgetTier": "選んだ段階" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が有限でない、または deep_threshold が medium_threshold 未満" }
}
*/
[[nodiscard]] RelabelBudgetTier choose_relabel_tier(
    double score,
    bool exact_eligible,
    const HardExampleOptions& options);

/*
{
  "責務": { "relabel_units_for_tier": "段階の再評価の予算単位を、#136 の relabel 計画器で見積もる（Issue #140）" },
  "処理": [
    "kNone は 0 を返す",
    "段階ごとに RelabelPlanRequest を作る（kExact: T0・exact 有効、kDeep: T2・engine 2、kMedium: T3・engine 1）",
    "plan_relabel_position の見込み nodes と exact nodes の合計を 1000 で割った値を返す",
    "計画が OverBudget の時は無限大を返し、呼び出し側は実行しない"
  ],
  "引数": {
    "tier": "見積もる段階",
    "signals": "局面のシグナル（盤面size・合法手数）",
    "exact_nodes_estimate": "exact 1局面の nodes の見込み"
  },
  "戻り値": { "double": "予算単位（0以上。OverBudget の時は無限大）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "計画器が盤面size・合法手数を受け付けない時（そのまま伝える）" }
}
*/
[[nodiscard]] double relabel_units_for_tier(
    RelabelBudgetTier tier,
    const HardExampleSignals& signals,
    std::uint64_t exact_nodes_estimate);

/*
{
  "責務": { "assign_holdout": "game_id の hash で固定 holdout の印を付ける（学習へ混ぜない集合）" },
  "処理": [
    "各局面の holdout を、game_id の FNV-1a hash を modulus で割った余りが 0 かで決める",
    "同じ game は必ず同じ側に入る（局面単位の漏れを防ぐ）"
  ],
  "引数": {
    "entries": "印を付けるデータセット（書き換える）",
    "modulus": "分割の法（2以上）"
  },
  "戻り値": { "size_t": "holdout になった局面数" },
  "副作用": "entries の holdout の印を書き換える",
  "エラー": { "std::invalid_argument": "modulus が 2 未満" }
}
*/
std::size_t assign_holdout(std::vector<HardExampleEntry>& entries, std::size_t modulus);

/*
{
  "責務": { "select_hard_examples": "予算内で、混合比率に従って再評価する局面を選ぶ（Issue #140）" },
  "処理": [
    "holdout を除く各局面の得点を求め、hard（score が medium 以上）・recent・rare・base の pool に入れる（hard・recent・rare の優先順で1つに決める）",
    "hard・recent・rare は得点の降順（同点は sample_id 順）、base は seed と sample_id の hash の順で並べる",
    "recipe の比率で各 pool の枠を決める（端数は base へ）。空の pool の枠は hard・recent・rare・base の順に残りで埋める",
    "同じ sample_id は max_duplicates_per_position 件まで選ぶ",
    "選んだ局面を pool の順・得点の順に並べ、tier と見込みの予算単位を付ける（実行の判定は呼び出し側）"
  ],
  "引数": {
    "entries": "データセット（読むだけ）",
    "options": "選択の設定"
  },
  "戻り値": { "vector<HardExampleSelectedItem>": "選ばれた局面の一覧（relabeled は false のまま）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "recipe の比率が 0 未満・有限でない・合計が 1 でない、または max_duplicates_per_position が 0" },
  "補足": ["同じ入力と seed からは同じ一覧を返す"]
}
*/
[[nodiscard]] std::vector<HardExampleSelectedItem> select_hard_examples(
    const std::vector<HardExampleEntry>& entries,
    const HardExampleOptions& options);

/*
{
  "責務": { "fit_slice_mean_model": "holdout を除いた局面から slice 別の平均値の学習器を作る（合成検証用）" },
  "処理": [
    "holdout でない局面の教師の値を slice_id ごとに平均する",
    "全体の平均も求める（局面が無い時は 0）"
  ],
  "引数": {
    "entries": "データセット。holdout の局面は使わない",
    "generation": "作る学習器の世代"
  },
  "戻り値": { "SliceMeanModel": "学習器" },
  "副作用": "なし"
}
*/
[[nodiscard]] SliceMeanModel fit_slice_mean_model(
    const std::vector<HardExampleEntry>& entries,
    std::uint64_t generation);

/*
{
  "責務": { "holdout_mean_absolute_error": "固定 holdout で学習器の平均絶対誤差を測る" },
  "処理": [
    "holdout の局面だけを使い、slice の平均値（未知の slice は全体平均）と教師の値の差の絶対値を平均する",
    "holdout が無い時は 0 を返す（昇格の判定は holdout_size が 0 の時に行わない）"
  ],
  "引数": {
    "model": "測る学習器",
    "entries": "データセット（holdout の印を使う）"
  },
  "戻り値": { "double": "平均絶対誤差" },
  "副作用": "なし"
}
*/
[[nodiscard]] double holdout_mean_absolute_error(
    const SliceMeanModel& model,
    const std::vector<HardExampleEntry>& entries);

/*
{
  "責務": { "run_hard_example_cycle": "選ぶ→再評価→データ更新→候補学習→holdout gate の1周を実行する（Issue #140）" },
  "処理": [
    "champion の holdout 誤差を測る。理由別の件数を数える",
    "select_hard_examples で局面を選ぶ",
    "選んだ局面を段階ごとに見積もり、relabel_unit_budget に収まるものだけ reevaluate を呼ぶ。holdout は選ばれないので再評価されない",
    "再評価の値で局面の教師の値・世代・段階を更新する（データ更新）",
    "holdout を除いた局面から候補の学習器（世代は champion の世代 + 1）を作り、holdout 誤差を測る",
    "候補の誤差が champion より gate_min_improvement を超えて小さく、holdout が1件以上の時だけ champion を候補へ置き換える。それ以外は champion を変えない"
  ],
  "引数": {
    "entries": "データセット。再評価の値で書き換える",
    "champion": "現在の champion。昇格した時だけ書き換える",
    "reevaluator": "再評価の実装",
    "options": "1周の設定"
  },
  "戻り値": { "HardExampleCycleReport": "1周の結果と provenance" },
  "副作用": "entries の教師の値・世代・段階を書き換える。昇格した時だけ champion を書き換える",
  "エラー": { "std::invalid_argument": "選択・予算・gate の設定が不正な時" },
  "補足": [
    "候補の学習器は合成検証用の slice 平均であり、実際の NN の再学習は行わない（大規模な再学習は未了）",
    "gate 失敗時も entries の更新は残る（データの改善は保持し、champion の差し替えだけを止める）"
  ]
}
*/
[[nodiscard]] HardExampleCycleReport run_hard_example_cycle(
    std::vector<HardExampleEntry>& entries,
    SliceMeanModel& champion,
    IHardExampleReevaluator& reevaluator,
    const HardExampleOptions& options);

/*
{
  "責務": { "hard_example_cycle_to_json": "1周の報告を provenance 付きの JSON 1行にする（Issue #140）" },
  "引数": { "report": "書き出す報告" },
  "戻り値": { "string": "キーの順序を固定した JSON 文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string hard_example_cycle_to_json(const HardExampleCycleReport& report);

}  // namespace kadoka::othello
