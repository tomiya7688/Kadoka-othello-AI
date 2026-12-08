#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/calibration_eval.hpp"
#include "kadoka_othello/confidence.hpp"

namespace kadoka::othello {

inline constexpr const char* kRiskCalibrationModelFormat = "kadoka.risk_calibration_model.v1";
inline constexpr const char* kRiskThresholdProfileFormat = "kadoka.risk_threshold_profile.v1";
inline constexpr const char* kRiskCalibrationReportFormat = "kadoka.risk_calibration_report.v1";

/*
{
  "責務": { "RiskRawScore": "学習済みモデルが出す未校正の確率的 risk 出力を保持する（#280）" },
  "フィールド": {
    "p_catastrophic": "壊滅的な手である確率の生値（0〜1）",
    "p_safe_within_regret": "regret 閾値内に収まる安全な手である確率の生値（0〜1）"
  },
  "補足": [
    "未校正値であり、routingや hard reject へ直接渡してはならない",
    "校正前の値は診断と比較のために RiskScoreRecord で別に保存する"
  ]
}
*/
struct RiskRawScore {
    double p_catastrophic{};
    double p_safe_within_regret{};
};

/*
{
  "責務": { "CalibratedRiskScore": "校正済みの risk 確率だけを保持し、閾値判定へ渡せる型とする（#280）" },
  "フィールド": {
    "p_catastrophic": "校正後の壊滅的な手の確率（有限かつ0〜1）",
    "p_safe_within_regret": "校正後の regret 閾値内に収まる確率（有限かつ0〜1）"
  },
  "補足": [
    "aggregateで暗黙変換を持たない。未校正の RiskRawScore から直接作れない",
    "作成は calibrate_risk_score() と校正器の適用だけが行う"
  ]
}
*/
struct CalibratedRiskScore {
    double p_catastrophic{};
    double p_safe_within_regret{};
};

/*
{
  "責務": { "RiskScoreRecord": "1件の raw と calibrated の risk 出力を分けて保存する（#280）" },
  "フィールド": {
    "raw": "校正前の出力（診断・比較用）",
    "calibrated": "校正後の出力（閾値判定に使う）",
    "catastrophic_bucket・safe_bucket": "各 target で使った校正器の名前（board=8;phase=midgame の形式。bucket が無ければ global）"
  },
  "補足": [
    "raw と calibrated は別フィールドで、raw を閾値判定に使わないための分離である",
    "target ごとに bucket が無い場合の fallback が違い得るため、bucket も target ごとに持つ"
  ]
}
*/
struct RiskScoreRecord {
    RiskRawScore raw;
    CalibratedRiskScore calibrated;
    std::string catastrophic_bucket;
    std::string safe_bucket;
};

/*
{
  "責務": { "RiskLabeledSample": "校正の fit と評価に使う教師付きの1件を表す（#280）" },
  "フィールド": {
    "sample_id": "dataset 内で一意な識別子（重複は拒否する）",
    "raw": "校正前の risk 出力",
    "catastrophic": "実際に壊滅的な手だった時 true",
    "safe_within_regret": "実際に regret 閾値内の安全な手だった時 true",
    "board_size": "盤面サイズ（6・8・10）",
    "phase": "opening・midgame・endgame のいずれか",
    "teacher_level": "この正解の教師品質（holdout 評価で下限未満は除外する）",
    "tags": "dataset slice の名前。無ければ空",
    "routing": "校正済みの総合信頼度（hard reject の信頼ガードに使う。評価でだけ使う）"
  }
}
*/
struct RiskLabeledSample {
    std::string sample_id;
    RiskRawScore raw;
    bool catastrophic{};
    bool safe_within_regret{};
    std::size_t board_size{8};
    std::string phase;
    TeacherLevel teacher_level{TeacherLevel::kStrongSearch};
    std::vector<std::string> tags;
    CalibratedRoutingScore routing;
};

/*
{
  "責務": { "RiskCalibrationMethod": "校正器の方式を表す。比較可能な3方式を並べる（#280）" },
  "処理": [
    "kPlatt は logit 空間の線形変換（LogisticCalibrator）",
    "kTemperature は logit を温度で割る（TemperatureCalibrator）",
    "kIsotonic は単調増加の階段関数（pool adjacent violators で fit する）"
  ]
}
*/
enum class RiskCalibrationMethod {
    kPlatt,
    kTemperature,
    kIsotonic,
};

/*
{
  "責務": { "risk_calibration_method_name": "校正方式の名前を JSON・provenance 用の snake_case 文字列で返す" },
  "引数": { "method": "名前を返す校正方式" },
  "戻り値": { "name": "platt・temperature・isotonic のいずれか" },
  "エラー": { "std::invalid_argument": "未知の校正方式の時" }
}
*/
[[nodiscard]] std::string risk_calibration_method_name(RiskCalibrationMethod method);

/*
{
  "責務": { "IsotonicStep": "isotonic 校正器の階段1段分（上端の入力と出力値）を表す" },
  "フィールド": {
    "upper": "この段が担当する入力の上端（含む）",
    "value": "この段の出力値（0〜1）"
  }
}
*/
struct IsotonicStep {
    double upper{};
    double value{};
};

/*
{
  "責務": { "FittedCalibrator": "fit で得た1つの校正器の parameter を保持し、方式に応じて校正を行う（#280）" },
  "フィールド": {
    "method": "校正方式",
    "slope・intercept": "kPlatt の傾きと切片",
    "temperature": "kTemperature の温度",
    "steps": "kIsotonic の階段（上端の昇順。最後の段より大きい入力は最後の値を返す）",
    "fit_count": "fit に使った件数"
  },
  "補足": [
    "kPlatt と kTemperature は既存の LogisticCalibrator と TemperatureCalibrator に委譲し、式を二重実装しない"
  ]
}
*/
struct FittedCalibrator {
    RiskCalibrationMethod method{RiskCalibrationMethod::kPlatt};
    double slope{1.0};
    double intercept{0.0};
    double temperature{1.0};
    std::vector<IsotonicStep> steps;
    std::size_t fit_count{};
};

/*
{
  "責務": { "RiskCalibrationOptions": "校正の fit 方式と bucket 分けの設定を保持する（#280）" },
  "フィールド": {
    "method": "校正方式",
    "use_buckets": "true なら board_size と phase の bucket ごとに別の校正器を fit する",
    "min_bucket_samples": "bucket の校正器を作るのに必要な最小件数。未満の bucket は global を使う"
  },
  "補足": [
    "bucket の fit は両方の正誤が含まれる時だけ行う。片方だけの bucket は global に落とす"
  ]
}
*/
struct RiskCalibrationOptions {
    RiskCalibrationMethod method{RiskCalibrationMethod::kPlatt};
    bool use_buckets{false};
    std::size_t min_bucket_samples{30};
};

/*
{
  "責務": { "RiskCalibratorBook": "1つの target（壊滅的・安全）について global と bucket 別の校正器をまとめる" },
  "フィールド": {
    "global": "全件から fit した校正器",
    "buckets": "bucket 名（board=8;phase=midgame の形式）から bucket 別の校正器への対応。決定的な順序の map"
  }
}
*/
struct RiskCalibratorBook {
    FittedCalibrator global;
    std::map<std::string, FittedCalibrator> buckets;
};

/*
{
  "責務": { "RiskCalibrationModel": "calibration dataset から fit した risk 校正モデルの全体を表す（#280）" },
  "フィールド": {
    "model_id・model_version": "校正モデルの識別子と版",
    "calibration_dataset_id": "校正に使った dataset の版（training dataset とは別）",
    "training_dataset_id": "raw モデルの学習に使った dataset の版（校正には使わない）",
    "options": "fit の方式と bucket 設定",
    "catastrophic・safe_within_regret": "各 target の校正器の集合"
  },
  "補足": [
    "校正 dataset と training dataset の分離は fit_risk_calibration_model() が検証する"
  ]
}
*/
struct RiskCalibrationModel {
    std::string model_id;
    std::string model_version;
    std::string calibration_dataset_id;
    std::string training_dataset_id;
    RiskCalibrationOptions options;
    RiskCalibratorBook catastrophic;
    RiskCalibratorBook safe_within_regret;
};

/*
{
  "責務": { "RiskFitContext": "校正 fit の版と、校正 dataset と training dataset の分離条件を保持する（#280）" },
  "フィールド": {
    "model_id・model_version": "作る校正モデルの識別子と版（空不可）",
    "calibration_dataset_id": "校正用 dataset の版（空不可。training と同じ値は拒否する）",
    "training_dataset_id": "raw モデルの学習 dataset の版（空不可）",
    "training_sample_ids": "学習に使った sample_id の一覧。校正 sample と重なれば拒否する"
  }
}
*/
struct RiskFitContext {
    std::string model_id;
    std::string model_version;
    std::string calibration_dataset_id;
    std::string training_dataset_id;
    std::vector<std::string> training_sample_ids;
};

/*
{
  "責務": { "RiskThresholdProfile": "hard reject・soft penalty・信頼ガード・安全手の最低数を1つの profile として保持する（#280）" },
  "フィールド": {
    "profile_id": "profile の識別子（空不可）",
    "hard_reject_threshold": "校正済み p_catastrophic がこれ以上なら hard reject の候補にする（0〜1）",
    "soft_penalty_threshold": "校正済み p_catastrophic がこれ以上なら soft penalty を付ける（0〜1。hard 以下）",
    "minimum_confidence": "routing の校正済み総合信頼度がこれ未満なら、hard reject せず soft penalty に留める（0〜1）",
    "safe_probability_threshold": "校正済み p_safe_within_regret がこれ以上の手を安全手とみなす（0〜1）",
    "minimum_safe_moves": "hard reject 後に残すべき安全手の最低数。未満なら least_bad fallback を使う",
    "least_bad_fallback": "安全手が足りない時の選び方"
  },
  "補足": [
    "既定値は差替え可能な初期値であり、正しい定義ではない"
  ]
}
*/
struct RiskThresholdProfile {
    std::string profile_id{"default"};
    double hard_reject_threshold{0.9};
    double soft_penalty_threshold{0.5};
    double minimum_confidence{0.5};
    double safe_probability_threshold{0.5};
    std::size_t minimum_safe_moves{1};
    std::string least_bad_fallback{"lowest_catastrophic"};
};

/*
{
  "責務": { "RiskThresholdProfileSet": "既定 profile と、盤面サイズ・段階ごとの上書きをまとめる（#280）" },
  "フィールド": {
    "fallback": "上書きが無い時に使う既定 profile",
    "overrides": "キー（board=8;phase=midgame・board=8・phase=endgame の形式）から profile への対応"
  },
  "補足": [
    "選択は board と phase の両方一致、board のみ、phase のみ、既定の順に最も具体的なものを使う"
  ]
}
*/
struct RiskThresholdProfileSet {
    RiskThresholdProfile fallback;
    std::map<std::string, RiskThresholdProfile> overrides;
};

/*
{
  "責務": { "RiskCandidateMove": "手の選択に使う1候補の校正済み risk と校正済み総合信頼度を持つ" },
  "フィールド": {
    "move_id": "候補の識別子（診断用）",
    "risk": "校正済みの risk 出力",
    "routing": "校正済みの総合信頼度"
  },
  "補足": [
    "未校正の値を渡せないよう、校正済みの型だけを受け取る"
  ]
}
*/
struct RiskCandidateMove {
    std::string move_id;
    CalibratedRiskScore risk;
    CalibratedRoutingScore routing;
};

/*
{
  "責務": { "RiskMoveVerdict": "1候補に対する閾値判定の結果を表す" },
  "フィールド": {
    "trusted": "routing が minimum_confidence 以上で、hard reject の判定を信頼できる時 true",
    "hard_rejected": "信頼済みで p_catastrophic が hard_reject_threshold 以上の時 true",
    "soft_penalized": "p_catastrophic が soft_penalty_threshold 以上の時 true（hard のものも含む）",
    "safe": "hard reject されず、p_safe_within_regret が safe_probability_threshold 以上の時 true"
  }
}
*/
struct RiskMoveVerdict {
    bool trusted{false};
    bool hard_rejected{false};
    bool soft_penalized{false};
    bool safe{false};
};

/*
{
  "責務": { "RiskMoveDecision": "候補の選択結果と、各候補の判定・fallback の有無を表す" },
  "フィールド": {
    "chosen_index": "選んだ候補の添字",
    "least_bad_used": "安全手が足りず least_bad fallback で選んだ時 true",
    "verdicts": "候補ごとの判定（入力と同じ順）",
    "safe_count": "安全手の件数",
    "hard_rejected_count": "hard reject された件数（coverage の分子）"
  }
}
*/
struct RiskMoveDecision {
    std::size_t chosen_index{};
    bool least_bad_used{false};
    std::vector<RiskMoveVerdict> verdicts;
    std::size_t safe_count{};
    std::size_t hard_rejected_count{};
};

/*
{
  "責務": { "RiskHardMetrics": "hard reject の閾値での precision・recall・coverage・false-safe・false-risk を表す（#280）" },
  "フィールド": {
    "count": "評価に使った件数（教師条件を満たすもの）",
    "catastrophic_count": "実際に壊滅的だった件数",
    "hard_rejected_count": "hard reject された件数",
    "true_reject_count": "hard reject され、かつ実際に壊滅的だった件数",
    "precision・recall": "hard reject の精度と再現率（分母が0の時は0）",
    "coverage": "hard filter された手の割合（件数0なら0）",
    "false_safe_count・false_safe_rate": "壊滅的なのに hard reject されず残った件数と、全件数に対する割合（最も危険な誤り）",
    "false_risk_count・false_risk_rate": "hard reject されたのに壊滅的でなかった件数と、全件数に対する割合（安全手の損失）"
  }
}
*/
struct RiskHardMetrics {
    std::size_t count{};
    std::size_t catastrophic_count{};
    std::size_t hard_rejected_count{};
    std::size_t true_reject_count{};
    double precision{};
    double recall{};
    double coverage{};
    std::size_t false_safe_count{};
    double false_safe_rate{};
    std::size_t false_risk_count{};
    double false_risk_rate{};
};

/*
{
  "責務": { "RiskEvalContext": "risk 校正の holdout 評価の版と教師の下限を保持する（#280）" },
  "フィールド": {
    "dataset_version": "holdout dataset の版（空不可）",
    "min_teacher_level": "holdout に使う教師品質の下限。既定は strong search"
  }
}
*/
struct RiskEvalContext {
    std::string dataset_version;
    TeacherLevel min_teacher_level{TeacherLevel::kStrongSearch};
};

/*
{
  "責務": { "RiskCalibrationReport": "holdout での risk 校正の評価結果を、raw と calibrated の比較とともに表す（#280）" },
  "フィールド": {
    "model_id・model_version・method": "評価した校正モデルの識別子・版・方式",
    "calibration_dataset_id・dataset_version": "校正 dataset と holdout の版",
    "input_count・excluded_low_teacher_count": "入力件数と教師条件で除外した件数",
    "catastrophic_calibrated・catastrophic_raw": "壊滅的 target の校正後・校正前の指標（CalibrationEvalReport）",
    "safe_calibrated・safe_raw": "安全 target の校正後・校正前の指標（CalibrationEvalReport）",
    "hard": "校正後の p_catastrophic と閾値 profile による hard reject の指標"
  },
  "補足": [
    "reliability artifact は calibration_eval の reliability bin を含む",
    "校正前の値は比較用であり、閾値判定には使わない"
  ]
}
*/
struct RiskCalibrationReport {
    std::string model_id;
    std::string model_version;
    std::string method;
    std::string calibration_dataset_id;
    std::string dataset_version;
    std::size_t input_count{};
    std::size_t excluded_low_teacher_count{};
    CalibrationEvalReport catastrophic_calibrated;
    CalibrationEvalReport catastrophic_raw;
    CalibrationEvalReport safe_calibrated;
    CalibrationEvalReport safe_raw;
    RiskHardMetrics hard;
};

/*
{
  "責務": { "RiskMethodComparison": "校正方式ごとの holdout 指標を比べられるように並べた1行" },
  "フィールド": {
    "method": "比較した校正方式の名前",
    "catastrophic_brier・catastrophic_ece・catastrophic_nll": "壊滅的 target の holdout 指標（校正後）",
    "safe_brier・safe_ece・safe_nll": "安全 target の holdout 指標（校正後）"
  }
}
*/
struct RiskMethodComparison {
    std::string method;
    double catastrophic_brier{};
    double catastrophic_ece{};
    double catastrophic_nll{};
    double safe_brier{};
    double safe_ece{};
    double safe_nll{};
};

/*
{
  "責務": { "risk_bucket_key": "盤面サイズと段階から bucket 名を作る" },
  "引数": {
    "board_size": "盤面サイズ",
    "phase": "段階の名前"
  },
  "戻り値": { "key": "board=8;phase=midgame の形式の bucket 名" },
  "補足": [
    "board_size と phase の順序を固定し、同じ入力から同じ名前を返す"
  ]
}
*/
[[nodiscard]] std::string risk_bucket_key(std::size_t board_size, const std::string& phase);

/*
{
  "責務": { "fit_calibrator": "1 target・1 集合の教師付き sample から1つの校正器を fit する" },
  "処理": [
    "方式に応じて Platt（Newton 法）・温度（黄金分割探索）・isotonic（PAV）の parameter を求める",
    "fit した parameter を FittedCalibrator に入れて返す"
  ],
  "引数": {
    "raw": "各 sample の校正前確率（0〜1）",
    "label": "各 sample の正解（target が起きた時 true）",
    "method": "校正方式"
  },
  "戻り値": { "calibrator": "fit した校正器" },
  "エラー": {
    "std::invalid_argument": "件数0、raw が非有限・範囲外、raw と label の件数が違う、正解か不正解の片方しかない時"
  },
  "補足": [
    "同じ入力からは同じ parameter を返す（反復回数と探索範囲は固定）"
  ]
}
*/
[[nodiscard]] FittedCalibrator fit_calibrator(const std::vector<double>& raw, const std::vector<bool>& label,
                                              RiskCalibrationMethod method);

/*
{
  "責務": { "apply_fitted_calibrator": "fit 済みの校正器で校正前確率を校正済み確率へ写す" },
  "処理": [
    "kPlatt・kTemperature は既存の LogisticCalibrator・TemperatureCalibrator へ委譲する",
    "kIsotonic は入力以下で最初の階段の値を返し、超えたら最後の値を返す"
  ],
  "引数": {
    "calibrator": "fit 済みの校正器",
    "raw": "校正前確率（0〜1）"
  },
  "戻り値": { "value": "校正済み確率（有限かつ0〜1に丸めた値）" },
  "エラー": { "std::invalid_argument": "raw が非有限・範囲外の時、または校正器の parameter が不正な時" }
}
*/
[[nodiscard]] double apply_fitted_calibrator(const FittedCalibrator& calibrator, double raw);

/*
{
  "責務": { "fit_risk_calibration_model": "calibration dataset から壊滅的・安全の両 target の校正モデルを fit する" },
  "処理": [
    "context の版が空でないか、校正 dataset と training dataset が別の版か検証する",
    "sample_id の重複と、training_sample_ids との重なりを拒否する",
    "raw の値域と board_size・phase を検証する",
    "全件から global の校正器を両 target で fit する",
    "use_buckets が真なら bucket 別に、件数と両正誤の条件を満たすものだけ fit する"
  ],
  "引数": {
    "samples": "校正用の教師付き sample（training dataset とは別）",
    "options": "校正方式と bucket 設定",
    "context": "モデルの版と dataset の分離条件"
  },
  "戻り値": { "model": "fit した校正モデル" },
  "副作用": { "なし": "入力を変更せず、同じ入力から同じモデルを返す" },
  "エラー": {
    "std::invalid_argument": "版の空、校正 dataset と training dataset の同一、sample_id の重複、training との重なり、sample が空、値の不正、片方の正誤しか無い時"
  },
  "補足": [
    "未校正 score を hard reject に使わないための前提として、校正 dataset を training から分離する"
  ]
}
*/
[[nodiscard]] RiskCalibrationModel fit_risk_calibration_model(const std::vector<RiskLabeledSample>& samples,
                                                              const RiskCalibrationOptions& options,
                                                              const RiskFitContext& context);

/*
{
  "責務": { "calibrate_risk_score": "校正モデルで1件の raw risk 出力を校正し、raw と分けた record を返す" },
  "処理": [
    "raw の値域を検証する",
    "board_size と phase から bucket を選び、無ければ global の校正器を使う",
    "両 target を校正し、結果が有限かつ0〜1か検証する"
  ],
  "引数": {
    "model": "fit 済みの校正モデル",
    "raw": "校正前の risk 出力",
    "board_size": "盤面サイズ",
    "phase": "段階の名前"
  },
  "戻り値": { "record": "raw と calibrated と使った bucket を分けて持つ record" },
  "エラー": { "std::invalid_argument": "raw が非有限・範囲外、段階や盤面サイズが不正、出力が不正な時" }
}
*/
[[nodiscard]] RiskScoreRecord calibrate_risk_score(const RiskCalibrationModel& model, const RiskRawScore& raw,
                                                   std::size_t board_size, const std::string& phase);

/*
{
  "責務": { "select_risk_profile": "盤面サイズと段階から使う threshold profile を選ぶ" },
  "処理": [
    "board=N;phase=P、board=N、phase=P の順に上書きを探す",
    "無ければ fallback を返す"
  ],
  "引数": {
    "profiles": "既定と上書きの profile 集合",
    "board_size": "盤面サイズ",
    "phase": "段階の名前"
  },
  "戻り値": { "profile": "選ばれた profile への参照" },
  "エラー": { "std::invalid_argument": "段階の名前が不正な時" }
}
*/
[[nodiscard]] const RiskThresholdProfile& select_risk_profile(const RiskThresholdProfileSet& profiles,
                                                              std::size_t board_size, const std::string& phase);

/*
{
  "責務": { "validate_risk_threshold_profile": "profile の閾値と既定値が有効な範囲にあるか検証する" },
  "処理": [
    "profile_id が空でないか確かめる",
    "各閾値が有限かつ0〜1か確かめる",
    "soft_penalty_threshold が hard_reject_threshold 以下か確かめる",
    "least_bad_fallback が既知の名前か確かめる"
  ],
  "引数": { "profile": "検証する profile" },
  "エラー": { "std::invalid_argument": "上の条件のどれかに違反する時" }
}
*/
void validate_risk_threshold_profile(const RiskThresholdProfile& profile);

/*
{
  "責務": { "decide_risk_filter": "校正済みの候補群から hard reject・soft penalty・least_bad fallback を適用して1手を選ぶ" },
  "処理": [
    "routing の校正済み総合信頼度が minimum_confidence 以上の候補だけ hard reject の判定を信頼する",
    "信頼済みで p_catastrophic が hard_reject_threshold 以上の候補を hard reject する",
    "hard reject されず p_safe が閾値以上の候補を安全手とする",
    "安全手が minimum_safe_moves 以上あれば、残った候補から安全手を優先し、soft penalty・p_safe・p_catastrophic の順で選ぶ",
    "足りなければ least_bad fallback として全候補の中で p_catastrophic が最小の手を選ぶ"
  ],
  "引数": {
    "moves": "校正済みの候補群（1件以上）",
    "profile": "適用する threshold profile"
  },
  "戻り値": { "decision": "選んだ手と各候補の判定・fallback の有無" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": { "std::invalid_argument": "候補が空、profile が不正な時" },
  "補足": [
    "未校正の値はこの関数へ渡せない型になっている",
    "同点は添字の小さい方を選ぶため決定的である"
  ]
}
*/
[[nodiscard]] RiskMoveDecision decide_risk_filter(const std::vector<RiskCandidateMove>& moves,
                                                  const RiskThresholdProfile& profile);

/*
{
  "責務": { "evaluate_risk_calibration": "holdout で校正前後の risk 指標と hard reject の指標を計算する" },
  "処理": [
    "教師品質が min_teacher_level 未満の sample を除外して件数を数える",
    "壊滅的・安全の各 target について、校正前後の確率から CalibrationEvalReport を作る",
    "各 sample の盤面サイズ・段階に応じた profile で hard reject を判定し、precision・recall・coverage・false-safe・false-risk を数える"
  ],
  "引数": {
    "samples": "holdout の教師付き sample（校正 dataset とは別）",
    "model": "評価する校正モデル",
    "profiles": "hard reject に使う profile 集合",
    "context": "holdout の版と教師の下限"
  },
  "戻り値": { "report": "校正前後の指標と hard reject の指標" },
  "副作用": { "なし": "入力を変更しない" },
  "エラー": {
    "std::invalid_argument": "dataset_version が空、sample_id の重複、教師条件を満たす sample が0件、その他の検証の失敗"
  },
  "補足": [
    "holdout の件数が無い時は報告を作らない（評価しないまま信頼レーンへ進めないため）"
  ]
}
*/
[[nodiscard]] RiskCalibrationReport evaluate_risk_calibration(const std::vector<RiskLabeledSample>& samples,
                                                              const RiskCalibrationModel& model,
                                                              const RiskThresholdProfileSet& profiles,
                                                              const RiskEvalContext& context);

/*
{
  "責務": { "compare_risk_calibration_methods": "3方式を同じ calibration・holdout で fit・評価し、指標を並べて比べられるようにする" },
  "処理": [
    "Platt・温度・isotonic の順に、同じ options（bucket 設定を除く）で校正モデルを fit する",
    "同じ holdout で評価し、校正後の Brier・ECE・NLL を方式ごとに並べる"
  ],
  "引数": {
    "calibration_samples": "校正用 sample",
    "holdout_samples": "holdout sample",
    "options": "bucket 設定（method は3方式で上書きする）",
    "fit_context": "モデルの版と dataset の分離条件",
    "profiles": "hard reject 用の profile 集合",
    "eval_context": "holdout の版と教師の下限"
  },
  "戻り値": { "rows": "方式ごとの比較行（Platt・temperature・isotonic の順）" },
  "エラー": { "std::invalid_argument": "fit または評価の検証が失敗した時" }
}
*/
[[nodiscard]] std::vector<RiskMethodComparison> compare_risk_calibration_methods(
    const std::vector<RiskLabeledSample>& calibration_samples,
    const std::vector<RiskLabeledSample>& holdout_samples,
    const RiskCalibrationOptions& options,
    const RiskFitContext& fit_context,
    const RiskThresholdProfileSet& profiles,
    const RiskEvalContext& eval_context);

/*
{
  "責務": { "risk_calibration_model_to_json": "校正モデルを round-trip 可能な JSON 文字列へ書き出す" },
  "処理": [
    "format・版・dataset の分離情報・方式を先頭に書く",
    "各 target の global と bucket の parameter を書く",
    "数値は 17 桁で書き、読み直しても同じ値になるようにする"
  ],
  "引数": { "model": "書き出す校正モデル" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "エラー": { "std::invalid_argument": "非有限の parameter が含まれる時" },
  "補足": [
    "保存先は呼び出し側が決める。この関数はファイルを書かない"
  ]
}
*/
[[nodiscard]] std::string risk_calibration_model_to_json(const RiskCalibrationModel& model);

/*
{
  "責務": { "parse_risk_calibration_model": "risk_calibration_model_to_json() の出力を厳密に読み、校正モデルへ戻す" },
  "処理": [
    "parse_json_strict() で読み、format を検証する",
    "各 parameter の型と値域を検証して FittedCalibrator を作る"
  ],
  "引数": { "json": "読む JSON 文字列" },
  "戻り値": { "model": "読み直した校正モデル" },
  "エラー": { "std::invalid_argument": "JSON として不正、format が違う、欠けた項目・型違い・値域外の時" }
}
*/
[[nodiscard]] RiskCalibrationModel parse_risk_calibration_model(std::string_view json);

/*
{
  "責務": { "risk_threshold_profiles_to_json": "profile 集合を round-trip 可能な JSON 文字列へ書き出す" },
  "引数": { "profiles": "書き出す profile 集合" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "エラー": { "std::invalid_argument": "不正な profile が含まれる時" }
}
*/
[[nodiscard]] std::string risk_threshold_profiles_to_json(const RiskThresholdProfileSet& profiles);

/*
{
  "責務": { "parse_risk_threshold_profiles": "risk_threshold_profiles_to_json() の出力を厳密に読み、profile 集合へ戻す" },
  "引数": { "json": "読む JSON 文字列" },
  "戻り値": { "profiles": "読み直した profile 集合" },
  "エラー": { "std::invalid_argument": "JSON として不正、format が違う、項目が欠けた・値域外の時" }
}
*/
[[nodiscard]] RiskThresholdProfileSet parse_risk_threshold_profiles(std::string_view json);

/*
{
  "責務": { "risk_calibration_report_to_json": "holdout 評価を reliability artifact 付きの JSON 文字列へ書き出す" },
  "処理": [
    "format・モデルの版・方式・dataset の版・除外件数を先頭に書く",
    "hard reject の指標を書く",
    "校正前後の CalibrationEvalReport を calibration_report_to_json() の出力のまま埋め込む（reliability bin を含む）"
  ],
  "引数": { "report": "書き出す評価報告" },
  "戻り値": { "json": "1行の JSON 文字列" },
  "副作用": { "なし": "文字列を返すだけで、ファイルへ書かない" }
}
*/
[[nodiscard]] std::string risk_calibration_report_to_json(const RiskCalibrationReport& report);

}  // namespace kadoka::othello
