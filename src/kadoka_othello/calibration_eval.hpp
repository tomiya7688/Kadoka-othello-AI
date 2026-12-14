#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kCalibrationReportFormat = "kadoka.calibration_report.v1";

/*
{
  "責務": { "TeacherLevel": "holdout の正解（教師）の品質level を低い順に表す（#202）" },
  "処理": [
    "値が大きいほど信頼できる教師とする",
    "holdout評価は min_teacher_level 以上の教師だけを使う"
  ],
  "補足": [
    "並びは confidence.hpp の教師優先度（exact > strong search > 複数強エンジン > 単一強エンジン > 対局結果）と同じ"
  ]
}
*/
enum class TeacherLevel {
    kGameResult = 1,
    kSingleEngine = 2,
    kMultiEngineAgreement = 3,
    kStrongSearch = 4,
    kExact = 5,
};

/*
{
  "責務": { "CalibrationEvalSample": "holdout の1件（校正済み confidence と教師に照らした正誤）を表す（#202）" },
  "フィールド": {
    "sample_id": "holdout 内で一意な識別子（重複は拒否する）",
    "confidence": "校正済みの routing confidence（0〜1）",
    "correct": "選んだ最善手が教師の最善集合に入っていた時 true",
    "board_size": "盤面サイズ（6・8・10）",
    "phase": "opening・midgame・endgame のいずれか",
    "teacher_level": "この正解の教師品質",
    "tags": "dataset slice の名前（exact_endgame・engine_disagreement など）。無ければ空"
  }
}
*/
struct CalibrationEvalSample {
    std::string sample_id;
    double confidence{};
    bool correct{};
    std::size_t board_size{8};
    std::string phase;
    TeacherLevel teacher_level{TeacherLevel::kGameResult};
    std::vector<std::string> tags;
};

/*
{
  "責務": { "CalibrationEvalOptions": "評価の分割数と、高confidence・信頼レーンの閾値を保持する（#202）" },
  "フィールド": {
    "bin_count": "reliability bin の数（1〜1000）。ECE の分割に使う",
    "high_confidence_threshold": "高confidence とみなす下限（0〜1）",
    "trust_threshold": "信頼レーンへ入れる下限（0〜1）。false-safe・false-risk の判定に使う"
  }
}
*/
struct CalibrationEvalOptions {
    std::size_t bin_count{10};
    double high_confidence_threshold{0.8};
    double trust_threshold{0.5};
};

/*
{
  "責務": { "ReliabilityBin": "confidence の区間1つ分の件数・平均 confidence・正答率を表す（#202）" },
  "フィールド": {
    "lower・upper": "区間の下端（含む）と上端（含まない。最後の区間だけ1を含む）",
    "count": "区間に入った件数",
    "error_count": "区間内の誤りの件数",
    "mean_confidence": "区間内の平均 confidence（件数0なら0）",
    "accuracy": "区間内の正答率（件数0なら0）"
  }
}
*/
struct ReliabilityBin {
    double lower{};
    double upper{};
    std::size_t count{};
    std::size_t error_count{};
    double mean_confidence{};
    double accuracy{};
};

/*
{
  "責務": { "CalibrationMetrics": "1つの群（全体・盤面サイズ・段階・教師・slice）の校正指標をまとめる（#202）" },
  "フィールド": {
    "count・correct_count": "件数と正解の件数",
    "ece": "Expected Calibration Error（bin 加重の |正答率 - 平均 confidence|）。低いほど校正が良い",
    "brier": "Brier score（confidence と正誤(0/1)の二乗誤差の平均）",
    "nll": "負の対数尤度の平均（確率は 1e-6〜1-1e-6 に丸める）",
    "auroc": "confidence の低さで誤りを検出する AUROC。正誤の両方が無い時は無し",
    "high_confidence_count・high_confidence_error_count": "confidence が high_confidence_threshold 以上の件数と、その中の誤りの件数", "high_confidence_error_rate": "高confidence の中の誤り率（件数0なら0）",
    "false_safe_count・false_safe_rate": "信頼レーンへ入ったのに誤っていた件数と、全件数に対する割合",
    "false_risk_count・false_risk_rate": "信頼レーン外へ回ったのに正しかった件数と、全件数に対する割合（再評価の無駄）",
    "bins": "reliability の区間一覧（ReliabilityBin の配列）"
  },
  "補足": [
    "件数0の群は全ての指標を0（AUROC は無し）にする。gate 側で件数不足として扱う"
  ]
}
*/
struct CalibrationMetrics {
    std::size_t count{};
    std::size_t correct_count{};
    double ece{};
    double brier{};
    double nll{};
    std::optional<double> auroc;
    std::size_t high_confidence_count{};
    std::size_t high_confidence_error_count{};
    double high_confidence_error_rate{};
    std::size_t false_safe_count{};
    double false_safe_rate{};
    std::size_t false_risk_count{};
    double false_risk_rate{};
    std::vector<ReliabilityBin> bins;
};

/*
{
  "責務": { "CalibrationEvalContext": "holdout 評価の再現に必要な版・データ・教師の下限を保持する（#202）" },
  "フィールド": {
    "calibrator_id・calibrator_version": "評価対象の calibrator の識別子と版",
    "dataset_version": "holdout dataset の版。空なら評価を作らない",
    "min_teacher_level": "holdout に使う教師品質の下限。既定は strong search（exact と strong search だけを使う）"
  }
}
*/
struct CalibrationEvalContext {
    std::string calibrator_id;
    std::string calibrator_version;
    std::string dataset_version;
    TeacherLevel min_teacher_level{TeacherLevel::kStrongSearch};
};

/*
{
  "責務": { "CalibrationEvalReport": "holdout 評価の全体・slice 別の指標と、評価の版・除外件数をまとめた artifact の中身（#202）" }, "フィールド": { "calibrator_id・calibrator_version・dataset_version・min_teacher_level":
"評価条件（CalibrationEvalContext の写し）", "options": "評価に使った分割数と閾値",
    "input_count・excluded_low_teacher_count": "入力件数と、教師品質の下限を下回って除外した件数",
    "overall": "holdout 全体の指標",
    "slices": "slice 名（board_size=8・phase=midgame・teacher=exact・tag=exact_endgame の形式）から指標への対応。件数0の slice は作らない"
  },
  "補足": [
    "slice 名の順序は std::map の順（決定的）"
  ]
}
*/
struct CalibrationEvalReport {
    std::string calibrator_id;
    std::string calibrator_version;
    std::string dataset_version;
    TeacherLevel min_teacher_level{TeacherLevel::kStrongSearch};
    CalibrationEvalOptions options;
    std::size_t input_count{};
    std::size_t excluded_low_teacher_count{};
    CalibrationMetrics overall;
    std::map<std::string, CalibrationMetrics> slices;
};

/*
{
  "責務": { "CalibrationGateProfile": "候補 calibrator を基準と比べる regression gate の閾値を保持する（#202）" },
  "フィールド": {
    "min_slice_count": "比較対象にする slice の最小件数。これ未満は比較せず skipped に数える",
    "max_ece_increase": "基準より ECE が増えてよい上限（0以上）",
    "max_high_confidence_error_rate_increase": "基準より高confidence誤り率が増えてよい上限（0以上）",
    "max_slice_ece": "各 slice の ECE の絶対上限（0〜1）。ECE の増分とは別に、破綻を防ぐ",
    "required_slices": "候補に必ず件数を満たして存在しなければならない slice 名（既定は teacher=exact）"
  },
  "補足": [
    "閾値は profile 設定で管理する。正しい定義ではなく、差替え可能な初期値である"
  ]
}
*/
struct CalibrationGateProfile {
    std::size_t min_slice_count{30};
    double max_ece_increase{0.01};
    double max_high_confidence_error_rate_increase{0.0};
    double max_slice_ece{0.15};
    std::vector<std::string> required_slices{"teacher=exact"};
};

/*
{
  "責務": { "CalibrationGateResult": "候補と基準の比較結果（合否・失敗理由・比較件数）を表す（#202）" },
  "フィールド": {
    "passed": "失敗が1つも無い時 true",
    "failures": "失敗理由（日本語）の一覧",
    "compared_slice_count・skipped_slice_count": "比較した slice の数と、件数不足で飛ばした slice の数"
  }
}
*/
struct CalibrationGateResult {
    bool passed{false};
    std::vector<std::string> failures;
    std::size_t compared_slice_count{};
    std::size_t skipped_slice_count{};
};

/*
{
  "責務": { "teacher_level_name": "教師品質の名前をprovenance出力用の文字列で返す" },
  "引数": { "level": "名前を返す教師品質" },
  "戻り値": { "name": "snake_caseの教師品質の名前（例: strong_search）" },
  "エラー": { "std::invalid_argument": "未知の教師品質の時" }
}
*/
[[nodiscard]] std::string teacher_level_name(TeacherLevel level);

/*
{
  "責務": { "compute_calibration_metrics": "1群の sample から校正指標を決定的に計算する" },
  "処理": [
    "options の値域を検証する",
    "各 sample の confidence と正誤から ECE・Brier・NLL を計算する",
    "reliability bin を作り、区間ごとの件数・平均 confidence・正答率を入れる",
    "高confidence の誤り率と false-safe・false-risk を数える",
    "confidence の低さで誤りを検出する AUROC を順位から計算する"
  ],
  "引数": {
    "samples": "評価する sample の一覧（空でもよい）",
    "options": "分割数と閾値"
  },
  "戻り値": { "metrics": "1群の指標" },
  "エラー": {
    "std::invalid_argument": "confidence が NaN・Inf・0〜1外、board_size・phase の不正、bin_count の範囲外、閾値の範囲外"
  },
  "補足": [
    "AUROC は順位の同点を平均順位で扱うため、入力順に依存しない",
    "浮動小数点の和は入力順で丸め方が変わり得るため、報告を作る時は evaluate_calibration_holdout() が sample_id 順に渡す"
  ]
}
*/
[[nodiscard]] CalibrationMetrics compute_calibration_metrics(const std::vector<CalibrationEvalSample>& samples,
                                                             const CalibrationEvalOptions& options);

/*
{
  "責務": { "evaluate_calibration_holdout": "exact・strong search 教師の holdout から全体と slice 別の校正報告を作る" },
  "処理": [
    "context の calibrator と dataset の版が空でないか検証する",
    "sample_id の重複を拒否する",
    "教師品質が min_teacher_level 未満の sample を除外して件数を数える",
    "残りを sample_id 順に並べ、全体の指標を計算する",
    "board_size・phase・teacher・各 tag ごとに slice を作って指標を計算する"
  ],
  "引数": {
    "samples": "教師付きの holdout sample",
    "options": "分割数と閾値",
    "context": "calibrator・dataset の版と教師品質の下限"
  },
  "戻り値": { "report": "全体・slice 別の指標と評価条件を含む報告" },
  "副作用": { "なし": "入力を変更せず、同じ入力から同じ報告を返す" },
  "エラー": {
    "std::invalid_argument": "calibrator_id・dataset_version の空、sample_id の重複、holdout が空（教師条件を満たす sample が0件）、その他 compute_calibration_metrics と同じ検証の失敗"
  },
  "補足": [
    "holdout が無い時は報告を作らない。校正を評価しないまま routing へ進めないための安全側の既定値である"
  ]
}
*/
[[nodiscard]] CalibrationEvalReport evaluate_calibration_holdout(const std::vector<CalibrationEvalSample>& samples,
                                                                 const CalibrationEvalOptions& options,
                                                                 const CalibrationEvalContext& context);

/*
{
  "責務": { "compare_calibration_reports": "候補 calibrator の報告を基準と比べ、regression gate の合否を決める" },
  "処理": [
    "dataset の版・bin 数・閾値が両者で一致するか確かめる（違えば比較せず失敗にする）",
    "required_slices が候補に件数を満たして存在するか確かめる",
    "全体の高confidence誤り率と ECE が基準から増えていないか確かめる",
    "基準で件数を満たす各 slice について、候補の欠落・ECE の増分・ECE の絶対上限・高confidence誤り率の増分を確かめる",
    "失敗理由を日本語で集めて合否を返す"
  ],
  "引数": {
    "candidate": "候補 calibrator の報告",
    "baseline": "比較の基準となる報告",
    "profile": "gate の閾値"
  },
  "戻り値": { "result": "合否・失敗理由・比較件数" },
  "エラー": {
    "std::invalid_argument": "profile の閾値が負・NaN・範囲外"
  },
  "補足": [
    "件数不足の slice は比較せず skipped に数える",
    "基準に高confidence が無い時は、その比較を行わない（悪化の証拠が無いため）"
  ]
}
*/
[[nodiscard]] CalibrationGateResult compare_calibration_reports(const CalibrationEvalReport& candidate,
                                                                const CalibrationEvalReport& baseline,
                                                                const CalibrationGateProfile& profile);

/*
{
  "責務": { "calibration_report_to_json": "校正報告を artifact 用の JSON 文字列へ書き出す" },
  "処理": [
    "format・評価条件・除外件数を先頭に書く",
    "全体と各 slice の指標を、reliability bin を含めて書く",
    "slice は map の順で書く"
  ],
  "引数": { "report": "書き出す校正報告" },
  "戻り値": { "json": "1行のJSON文字列" },
  "補足": [
    "保存先は呼び出し側が決める。この関数はファイルを書かない"
  ]
}
*/
[[nodiscard]] std::string calibration_report_to_json(const CalibrationEvalReport& report);

} // namespace kadoka::othello
