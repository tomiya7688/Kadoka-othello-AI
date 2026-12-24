#pragma once

#include "kadoka_othello/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kadoka::othello::move_ranker {

// 候補手ランカーの記録の書式の識別子（#165）
inline constexpr const char* kRankerRecordFormat = "kadoka.move_ranker_record.v1";

// 候補手 1 件の入力 feature の数。順序は RankerFeature の並びと一致させる（#165）
inline constexpr std::size_t kRankerFeatureCount = 8;

/*
{
  "責務": { "RankerFeature": "候補手ランカーの入力 feature の位置を表す。学習・推論・ablation で同じ並びを使う（#165）" },
  "補足": [
    "handcrafted・policy・learned value は符号を揃えず、値が大きいほど良い手として入れる",
    "uncertainty・variance・disagreement は大きいほど不確かさが大きい",
    "並びを変えると保存済みのモデルと記録の意味が変わるため、版を上げる"
  ]
}
*/
enum class RankerFeature : std::size_t {
    HandcraftedScore = 0,
    PolicyPrior = 1,
    LearnedValue = 2,
    ModelUncertainty = 3,
    McWinRate = 4,
    McVariance = 5,
    ComponentDisagreement = 6,
    EmptiesRatio = 7,
};

/*
{
  "責務": { "ranker_feature_name": "feature の位置から JSON 用の安定した名前を返す（#165）" },
  "引数": { "feature": "feature の位置" },
  "戻り値": { "string": "feature の名前（例: learned_value）" },
  "エラー": { "std::invalid_argument": "範囲外の値の時" }
}
*/
[[nodiscard]] std::string ranker_feature_name(RankerFeature feature);

/*
{
  "責務": { "TargetSource": "教師 regret の出所を表す。優先順位は exact > strong search > multi-engine > high-budget MC > terminal（#165）" },
  "補足": ["出所が低い教師（terminal など）は学習の重みを下げる判断に使う。現時点では記録に残すだけ"]
}
*/
enum class TargetSource : std::uint8_t {
    Exact = 0,
    StrongSearch = 1,
    MultiEngineAgreement = 2,
    HighBudgetMc = 3,
    Terminal = 4,
};

/*
{
  "責務": { "RankerRecord": "候補手 1 件の学習記録。入力 feature と、教師 regret（最善手との差）を 1 組で保持する（#165）" },
  "フィールド": {
    "group_id": "同一対局・同一対称局面を束ねる ID。train と holdout の分割の単位になる",
    "move": "候補手",
    "features": "入力 feature。raw の値を保存し、正規化は学習側で行う",
    "regret": "教師の regret（最善手の値 - この手の値）。0 以上",
    "source": "教師 regret の出所"
  },
  "補足": ["同じ group_id の候補は、学習と holdout のどちらか一方に必ず入る"]
}
*/
struct RankerRecord {
    std::uint64_t group_id{0};
    Position move{};
    std::array<double, kRankerFeatureCount> features{};
    double regret{0.0};
    TargetSource source{TargetSource::Terminal};
};

/*
{
  "責務": { "validate_ranker_record": "記録の値が学習に使える範囲かを検査する（#165）" },
  "処理": [
    "features の全要素と regret が有限であることを確かめる",
    "regret が 0 未満でないことを確かめる"
  ],
  "引数": { "record": "検査する記録" },
  "戻り値": { "void": "検査に通れば何もしない" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "非有限の値、または regret が負の時" }
}
*/
void validate_ranker_record(const RankerRecord& record);

/*
{
  "責務": { "RankerGroupSplit": "group 単位で分けた train と holdout の記録を保持する（#165）" },
  "フィールド": {
    "train": "学習に使う記録（入力の順を保つ）",
    "holdout": "評価に使う記録（入力の順を保つ）"
  }
}
*/
struct RankerGroupSplit {
    std::vector<RankerRecord> train;
    std::vector<RankerRecord> holdout;
};

/*
{
  "責務": { "split_records_by_group": "同じ group_id の記録を必ず同じ側へ入れて、train と holdout に分ける（#165）" },
  "処理": [
    "各記録の group_id を family_id とみなし、family_split の assign_family_splits で側を決める",
    "同じ seed と同じ group の集合なら、常に同じ分割になる",
    "holdout へ回す割合は validation_permille（千分率）で指定する"
  ],
  "引数": {
    "records": "候補手の記録",
    "seed": "分割の seed",
    "holdout_permille": "holdout 側に回す group の割合（千分率、0 以上 1000 以下）"
  },
  "戻り値": { "RankerGroupSplit": "入力の順を保った train と holdout" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "holdout_permille が 1000 を超える時" },
  "補足": ["同一対局・同一対称局面を group_id にそろえる作業は呼び出し側の責任である"]
}
*/
[[nodiscard]] RankerGroupSplit split_records_by_group(const std::vector<RankerRecord>& records,
                                                      std::uint64_t seed,
                                                      std::uint32_t holdout_permille);

/*
{
  "責務": { "RegretModel": "線形の regret 予測器（ridge 回帰）の学習済みの係数と正規化の統計を保持する（#165）" },
  "フィールド": {
    "weights": "正規化した feature に掛ける係数",
    "feature_mean": "学習時の feature の平均（推論時も同じ値で中心化する）",
    "feature_scale": "学習時の feature の標準偏差（0 の時は 1 として扱う）",
    "bias": "regret の平均",
    "residual_scale": "学習記録上の予測誤差の RMSE。信頼度の分母に使う（0 より大きい）",
    "train_size": "学習に使った記録数"
  }
}
*/
struct RegretModel {
    std::array<double, kRankerFeatureCount> weights{};
    std::array<double, kRankerFeatureCount> feature_mean{};
    std::array<double, kRankerFeatureCount> feature_scale{};
    double bias{0.0};
    double residual_scale{1.0};
    std::size_t train_size{0};
};

/*
{
  "責務": { "RegretFitOptions": "ridge 回帰の設定を保持する（#165）" },
  "フィールド": {
    "ridge_lambda": "正則化の強さ（0 より大きい）。共線な feature でも解けるようにする"
  }
}
*/
struct RegretFitOptions {
    double ridge_lambda{1.0};
};

/*
{
  "責務": { "fit_regret_model": "学習記録から ridge 回帰の regret 予測器を作る（#165）" },
  "処理": [
    "記録を検査し、feature ごとの平均と標準偏差（0 は 1 に置換）で正規化する",
    "regret の平均を bias にし、中心化した regret を正規化 feature で回帰する",
    "(XᵀX + λI)w = Xᵀy を Gauss 消去法（部分ピボット）で解く",
    "学習記録上の RMSE を residual_scale にする（0 の時は 1）"
  ],
  "引数": {
    "train": "学習記録。空は不可",
    "options": "回帰の設定"
  },
  "戻り値": { "RegretModel": "学習済みの予測器" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記録が空、記録が不正、λ が 0 以下の時" }
}
*/
[[nodiscard]] RegretModel fit_regret_model(const std::vector<RankerRecord>& train, const RegretFitOptions& options);

/*
{
  "責務": { "predict_regret": "学習済みの予測器で、候補手 1 件の regret を予測する（#165）" },
  "処理": ["feature を学習時の平均と標準偏差で正規化し、係数との内積に bias を足す"],
  "引数": {
    "model": "学習済みの予測器",
    "features": "候補手の入力 feature"
  },
  "戻り値": { "double": "予測された regret（小さいほど良い）" },
  "副作用": "なし"
}
*/
[[nodiscard]] double predict_regret(const RegretModel& model, const std::array<double, kRankerFeatureCount>& features);

/*
{
  "責務": { "fixed_fusion_score": "固定重みの加重和で候補手の regret 相当の値を作る。学習器との比較用の baseline である（#165）" },
  "処理": ["固定の重み（手で決めた値）と feature の内積を返す。大きいほど悪い手として扱う"],
  "引数": { "features": "候補手の入力 feature" },
  "戻り値": { "double": "固定重みの加重和（小さいほど良い）" },
  "副作用": "なし",
  "補足": ["重みは doc/move-ranker.md の baseline 表と同じ値を持つ。変更時は両方を更新する"]
}
*/
[[nodiscard]] double fixed_fusion_score(const std::array<double, kRankerFeatureCount>& features);

/*
{
  "責務": { "CalibrationBin": "予測値の順に並べた 1 つの区間の、予測の平均と実測の平均を保持する（#165）" },
  "フィールド": {
    "count": "区間に入った記録数",
    "mean_predicted": "予測 regret の平均",
    "mean_observed": "教師 regret の平均"
  }
}
*/
struct CalibrationBin {
    std::size_t count{0};
    double mean_predicted{0.0};
    double mean_observed{0.0};
};

/*
{
  "責務": { "CalibrationCurve": "予測と実測の対応（calibration curve）と、その要約の誤差を保持する（#165）" },
  "フィールド": {
    "bins": "予測の小さい順の区間",
    "expected_calibration_error": "区間ごとの |予測平均 - 実測平均| を記録数で重み付けした平均"
  }
}
*/
struct CalibrationCurve {
    std::vector<CalibrationBin> bins;
    double expected_calibration_error{0.0};
};

/*
{
  "責務": { "calibration_curve": "予測と実測の組から、予測の順に等数の区間を作って calibration curve を作る（#165）" },
  "処理": [
    "予測値を昇順に並べる（同点は入力の順）",
    "先頭から等しい件数の区間に分け、各区間の予測と実測の平均を作る",
    "区間ごとの誤差を件数で重み付けして ECE を作る"
  ],
  "引数": {
    "predicted": "予測 regret",
    "observed": "教師 regret（predicted と同じ長さ）",
    "bin_count": "区間の数（1 以上。件数より多い時は件数に合わせる）"
  },
  "戻り値": { "CalibrationCurve": "区間ごとの対応と ECE" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "長さが違う、空、bin_count が 0、非有限の値の時" }
}
*/
[[nodiscard]] CalibrationCurve calibration_curve(const std::vector<double>& predicted,
                                                 const std::vector<double>& observed,
                                                 std::size_t bin_count);

/*
{
  "責務": { "group_confidence": "同じ局面の候補群について、最善と次善の予測差から信頼度（0〜1）を作る（#165）" },
  "処理": [
    "予測 regret の最小値と次に小さい値の差（gap）を求める",
    "confidence = gap / (gap + residual_scale) とし、0〜1 に収める",
    "候補が 1 件だけなら gap を無限大とみなし、confidence は 1 にする"
  ],
  "引数": {
    "predicted": "同じ局面の候補の予測 regret（空は不可）",
    "residual_scale": "モデルの residual_scale（正の値）"
  },
  "戻り値": { "double": "0 以上 1 以下の信頼度" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "候補が空、または residual_scale が 0 以下の時" }
}
*/
[[nodiscard]] double group_confidence(const std::vector<double>& predicted, double residual_scale);

/*
{
  "責務": { "RouteAction": "信頼度に応じて次に使う計算の経路を表す（#165）" },
  "補足": [
    "CheapPath: 追加の計算をしない（信頼度が高い）",
    "SelectiveMc: 迷う手だけ MC を追加する",
    "DeepVerification: 深い探索で検証する",
    "ExactHandoff: 残りの空きが少なく exact solver へ渡す"
  ]
}
*/
enum class RouteAction : std::uint8_t {
    CheapPath = 0,
    SelectiveMc = 1,
    DeepVerification = 2,
    ExactHandoff = 3,
};

/*
{
  "責務": { "RoutingThresholds": "信頼度から経路を決める閾値を保持する（#165）" },
  "フィールド": {
    "high_confidence": "これ以上なら CheapPath（0〜1）",
    "low_confidence": "これ未満なら迷いがあるとみなす（0〜1、high_confidence 以下）",
    "exact_handoff_max_empties": "迷いがあり、空きマスがこれ以下なら ExactHandoff にする"
  }
}
*/
struct RoutingThresholds {
    double high_confidence{0.8};
    double low_confidence{0.4};
    std::size_t exact_handoff_max_empties{14};
};

/*
{
  "責務": { "route_by_confidence": "信頼度と空きマス数から、次の計算の経路を決める（#165）" },
  "処理": [
    "confidence が high_confidence 以上なら CheapPath",
    "confidence が low_confidence 以上なら SelectiveMc",
    "confidence が low_confidence 未満で、空きマスが exact_handoff_max_empties 以下なら ExactHandoff",
    "それ以外は DeepVerification"
  ],
  "引数": {
    "confidence": "group_confidence の値（0〜1）",
    "empties": "局面の空きマス数",
    "thresholds": "閾値"
  },
  "戻り値": { "RouteAction": "経路" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が 0〜1 の範囲外、または low_confidence が high_confidence を超える時" }
}
*/
[[nodiscard]] RouteAction route_by_confidence(double confidence, std::size_t empties, const RoutingThresholds& thresholds);

/*
{
  "責務": { "GroupSelectionReport": "holdout の局面群で、予測の最小 regret の手を選んだ時の成績を保持する（#165）" },
  "フィールド": {
    "groups": "評価した局面（group）の数",
    "mean_chosen_regret": "選んだ手の教師 regret の平均（小さいほど良い）",
    "top1_agreement": "教師 regret が 0 の手を選べた局面の割合（0〜1）"
  }
}
*/
struct GroupSelectionReport {
    std::size_t groups{0};
    double mean_chosen_regret{0.0};
    double top1_agreement{0.0};
};

/*
{
  "責務": { "evaluate_selection": "group ごとに score の最小の手を選び、その教師 regret の平均を出す（#165）" },
  "処理": [
    "group_id ごとに候補をまとめ、group_id の昇順に処理する",
    "score が最小の候補（同点は入力の先頭）を選ぶ",
    "選んだ候補の教師 regret を平均し、0 の割合を top1_agreement とする"
  ],
  "引数": {
    "records": "holdout の記録",
    "score": "候補の score（小さいほど良い）を返す関数"
  },
  "戻り値": { "GroupSelectionReport": "局面群の成績" },
  "副作用": "なし"
}
*/
[[nodiscard]] GroupSelectionReport evaluate_selection(
    const std::vector<RankerRecord>& records,
    const std::function<double(const RankerRecord&)>& score);

/*
{
  "責務": { "FeatureAblation": "1 つの feature を 0 にして学習と評価をやり直した時の誤差の変化を保持する（#165）" },
  "フィールド": {
    "feature": "ablation した feature",
    "holdout_mae_full": "全 feature で学習した時の holdout の平均絶対誤差",
    "holdout_mae_without": "その feature を除いて学習した時の holdout の平均絶対誤差",
    "mae_increase": "without - full。正なら feature が予測に効いている"
  }
}
*/
struct FeatureAblation {
    RankerFeature feature{RankerFeature::HandcraftedScore};
    double holdout_mae_full{0.0};
    double holdout_mae_without{0.0};
    double mae_increase{0.0};
};

/*
{
  "責務": { "ablate_feature": "1 つの feature を除いて学習し直し、holdout の誤差の増減を測る（#165）" },
  "処理": [
    "全 feature で学習した予測器の holdout 平均絶対誤差を求める",
    "学習と holdout の記録で、その feature の値を 0 に置き換えて学習し直す",
    "置き換えた holdout で誤差を求め、差を mae_increase にする"
  ],
  "引数": {
    "train": "学習記録",
    "holdout": "holdout 記録",
    "feature": "ablation する feature",
    "options": "回帰の設定"
  },
  "戻り値": { "FeatureAblation": "誤差の変化" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "学習・holdout が空の時" }
}
*/
[[nodiscard]] FeatureAblation ablate_feature(const std::vector<RankerRecord>& train,
                                             const std::vector<RankerRecord>& holdout,
                                             RankerFeature feature,
                                             const RegretFitOptions& options);

/*
{
  "責務": { "holdout_mae": "予測器の holdout 上の平均絶対誤差を求める（#165）" },
  "引数": { "model": "予測器", "records": "記録（空は不可）" },
  "戻り値": { "double": "平均絶対誤差（0 以上）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記録が空の時" }
}
*/
[[nodiscard]] double holdout_mae(const RegretModel& model, const std::vector<RankerRecord>& records);

/*
{
  "責務": { "ranker_record_to_json": "候補手の記録を kadoka.move_ranker_record.v1 の JSON 文字列にする（#165）" },
  "引数": { "record": "記録" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "validate_ranker_record が拒否する記録の時" }
}
*/
[[nodiscard]] std::string ranker_record_to_json(const RankerRecord& record);

}  // namespace kadoka::othello::move_ranker
