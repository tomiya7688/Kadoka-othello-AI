#include "kadoka_othello/calibration_eval.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace kadoka::othello {

namespace {

// 対数の引数を0と1から離すための下限（NLL の発散を防ぐ）
constexpr double kProbabilityFloor = 1e-6;

/*
{
  "責務": {
    "is_valid_board_size": "盤面サイズが6・8・10のどれかを判定する"
  },
  "引数": {
    "board_size": "判定する盤面サイズ"
  },
  "戻り値": {
    "valid": "有効な盤面サイズの時true"
  }
}
*/
bool is_valid_board_size(std::size_t board_size) {
    return board_size == 6 || board_size == 8 || board_size == 10;
}

/*
{
  "責務": {
    "is_unit_interval": "値が有限で0〜1の範囲かを判定する"
  },
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "unit": "0以上1以下の有限値の時true"
  }
}
*/
bool is_unit_interval(double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": {
    "is_valid_phase": "段階の名前が opening・midgame・endgame のどれかを判定する"
  },
  "引数": {
    "phase": "判定する段階の名前"
  },
  "戻り値": {
    "valid": "既知の段階の時true"
  }
}
*/
bool is_valid_phase(const std::string& phase) {
    return phase == "opening" || phase == "midgame" || phase == "endgame";
}

/*
{
  "責務": {
    "validate_options": "分割数と閾値の値域を検証し、外れていれば例外を投げる"
  },
  "引数": {
    "options": "検証する評価オプション"
  },
  "エラー": {
    "std::invalid_argument": "bin_countが1〜1000外、閾値が0〜1外"
  }
}
*/
void validate_options(const CalibrationEvalOptions& options) {
    if (options.bin_count < 1 || options.bin_count > 1000) {
        throw std::invalid_argument("calibration bin_count must be 1 to 1000");
    }
    if (!is_unit_interval(options.high_confidence_threshold)) {
        throw std::invalid_argument("calibration high_confidence_threshold must be within 0 to 1");
    }
    if (!is_unit_interval(options.trust_threshold)) {
        throw std::invalid_argument("calibration trust_threshold must be within 0 to 1");
    }
}

/*
{
  "責務": {
    "validate_sample": "1件のsampleの値域と列挙値を検証し、不正なら例外を投げる"
  },
  "引数": {
    "sample": "検証するsample"
  },
  "エラー": {
    "std::invalid_argument": "confidenceが0〜1外、board_size・phaseが不正、teacher_levelが未知"
  }
}
*/
void validate_sample(const CalibrationEvalSample& sample) {
    if (!is_unit_interval(sample.confidence)) {
        throw std::invalid_argument("calibration sample confidence must be finite and within 0 to 1");
    }
    if (!is_valid_board_size(sample.board_size)) {
        throw std::invalid_argument("calibration sample board_size must be 6, 8 or 10");
    }
    if (!is_valid_phase(sample.phase)) {
        throw std::invalid_argument("calibration sample phase must be opening, midgame or endgame");
    }
    const int level = static_cast<int>(sample.teacher_level);
    if (level < static_cast<int>(TeacherLevel::kGameResult) || level > static_cast<int>(TeacherLevel::kExact)) {
        throw std::invalid_argument("calibration sample teacher_level is unknown");
    }
}

/*
{
  "責務": {
    "validate_gate_profile": "regression gateの閾値が負・NaN・範囲外でないか検証する"
  },
  "引数": {
    "profile": "検証するgate閾値"
  },
  "エラー": {
    "std::invalid_argument": "min_slice_countが1未満、増分が負・NaN、max_slice_ece が0〜1外"
  }
}
*/
void validate_gate_profile(const CalibrationGateProfile& profile) {
    if (profile.min_slice_count < 1) {
        throw std::invalid_argument("gate min_slice_count must be 1 or more");
    }
    if (!std::isfinite(profile.max_ece_increase) || profile.max_ece_increase < 0.0) {
        throw std::invalid_argument("gate max_ece_increase must be finite and non-negative");
    }
    if (!std::isfinite(profile.max_high_confidence_error_rate_increase) ||
        profile.max_high_confidence_error_rate_increase < 0.0) {
        throw std::invalid_argument("gate max_high_confidence_error_rate_increase must be finite and non-negative");
    }
    if (!is_unit_interval(profile.max_slice_ece)) {
        throw std::invalid_argument("gate max_slice_ece must be within 0 to 1");
    }
}

/*
{
  "責務": {
    "compute_auroc": "誤り検出のAUROCを順位の和（Mann-Whitney）から計算する"
  },
  "処理": [
    "正誤の両方が無ければ無しを返す",
    "リスクの昇順に並べる",
    "同点は平均順位にして誤りの順位の和を取る",
    "U統計量を正例数と負例数の積で割る"
  ],
  "引数": {
    "ranked": "(リスク = 1 - confidence, 誤りか) の組"
  },
  "戻り値": {
    "auroc": "0〜1のAUROC。正誤の両方が無い時は無し"
  },
  "補足": [
    "入力順に依存しない"
  ]
}
*/
std::optional<double> compute_auroc(std::vector<std::pair<double, bool>> ranked) {
    std::size_t positives = 0;
    for (const auto& item : ranked) {
        if (item.second)
            ++positives;
    }
    const std::size_t negatives = ranked.size() - positives;
    if (positives == 0 || negatives == 0)
        return std::nullopt;

    std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    // 同点は平均順位にして、入力順に依存しないようにする
    double positive_rank_sum = 0.0;
    std::size_t begin = 0;
    while (begin < ranked.size()) {
        std::size_t end = begin;
        while (end < ranked.size() && ranked[end].first == ranked[begin].first) {
            ++end;
        }
        // 順位は1始まりで begin+1 〜 end の平均
        const double average_rank = (static_cast<double>(begin) + 1.0 + static_cast<double>(end)) / 2.0;
        for (std::size_t i = begin; i < end; ++i) {
            if (ranked[i].second)
                positive_rank_sum += average_rank;
        }
        begin = end;
    }

    const double pos = static_cast<double>(positives);
    const double neg = static_cast<double>(negatives);
    const double u = positive_rank_sum - pos * (pos + 1.0) / 2.0;
    return u / (pos * neg);
}

/*
{
  "責務": {
    "write_number": "有限値の数値をJSON用に17桁精度で書き出す"
  },
  "引数": {
    "out": "書き出す先の文字列ストリーム",
    "value": "書く有限値"
  },
  "副作用": {
    "out": "精度設定を変更して数値を追記する"
  }
}
*/
void write_number(std::ostringstream& out, double value) {
    out.precision(17);
    out << value;
}

/*
{
  "責務": {
    "escape_json": "文字列をJSONの文字列として安全な形へエスケープする"
  },
  "引数": {
    "value": "エスケープする文字列"
  },
  "戻り値": {
    "escaped": "エスケープ後の文字列"
  }
}
*/
std::string escape_json(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
        case '\\':
            escaped += "\\\\";
            break;
        case '"':
            escaped += "\\\"";
            break;
        case '\n':
            escaped += "\\n";
            break;
        case '\r':
            escaped += "\\r";
            break;
        case '\t':
            escaped += "\\t";
            break;
        default:
            if (static_cast<unsigned char>(ch) < 0x20) {
                char buffer[8];
                std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                              static_cast<unsigned int>(static_cast<unsigned char>(ch)));
                escaped += buffer;
            } else {
                escaped += ch;
            }
        }
    }
    return escaped;
}

/*
{
  "責務": {
    "format_value": "比較失敗の説明に使う数値を短く整形する"
  },
  "引数": {
    "value": "整形する数値"
  },
  "戻り値": {
    "text": "有効数字6桁の文字列"
  }
}
*/
std::string format_value(double value) {
    std::ostringstream out;
    out.precision(6);
    out << value;
    return out.str();
}

/*
{
  "責務": {
    "write_metrics": "1つの指標を JSON オブジェクトとして書き出す"
  },
  "処理": [
    "件数と ECE・Brier・NLL・AUROC を書く",
    "高confidence・false-safe・false-risk を書く",
    "reliability bin を配列で書く"
  ],
  "引数": {
    "out": "書き出す先の文字列ストリーム",
    "m": "書き出す指標"
  },
  "副作用": {
    "out": "JSONオブジェクトを追記する"
  }
}
*/
void write_metrics(std::ostringstream& out, const CalibrationMetrics& m) {
    out << "{\"count\":" << m.count << ",\"correct_count\":" << m.correct_count << ",\"ece\":";
    write_number(out, m.ece);
    out << ",\"brier\":";
    write_number(out, m.brier);
    out << ",\"nll\":";
    write_number(out, m.nll);
    out << ",\"auroc\":";
    if (m.auroc) {
        write_number(out, *m.auroc);
    } else {
        out << "null";
    }
    out << ",\"high_confidence\":{\"count\":" << m.high_confidence_count
        << ",\"error_count\":" << m.high_confidence_error_count << ",\"error_rate\":";
    write_number(out, m.high_confidence_error_rate);
    out << "},\"false_safe\":{\"count\":" << m.false_safe_count << ",\"rate\":";
    write_number(out, m.false_safe_rate);
    out << "},\"false_risk\":{\"count\":" << m.false_risk_count << ",\"rate\":";
    write_number(out, m.false_risk_rate);
    out << "},\"bins\":[";
    for (std::size_t i = 0; i < m.bins.size(); ++i) {
        const auto& bin = m.bins[i];
        if (i)
            out << ',';
        out << "{\"lower\":";
        write_number(out, bin.lower);
        out << ",\"upper\":";
        write_number(out, bin.upper);
        out << ",\"count\":" << bin.count << ",\"error_count\":" << bin.error_count << ",\"mean_confidence\":";
        write_number(out, bin.mean_confidence);
        out << ",\"accuracy\":";
        write_number(out, bin.accuracy);
        out << '}';
    }
    out << "]}";
}

} // namespace

std::string teacher_level_name(TeacherLevel level) {
    switch (level) {
    case TeacherLevel::kGameResult:
        return "game_result";
    case TeacherLevel::kSingleEngine:
        return "single_engine";
    case TeacherLevel::kMultiEngineAgreement:
        return "multi_engine_agreement";
    case TeacherLevel::kStrongSearch:
        return "strong_search";
    case TeacherLevel::kExact:
        return "exact";
    }
    throw std::invalid_argument("calibration teacher_level is unknown");
}

CalibrationMetrics compute_calibration_metrics(const std::vector<CalibrationEvalSample>& samples,
                                               const CalibrationEvalOptions& options) {
    validate_options(options);
    for (const auto& sample : samples) {
        validate_sample(sample);
    }

    CalibrationMetrics metrics;
    metrics.count = samples.size();
    const std::size_t bin_count = options.bin_count;
    metrics.bins.resize(bin_count);
    for (std::size_t i = 0; i < bin_count; ++i) {
        metrics.bins[i].lower = static_cast<double>(i) / static_cast<double>(bin_count);
        metrics.bins[i].upper = static_cast<double>(i + 1) / static_cast<double>(bin_count);
    }
    if (samples.empty())
        return metrics;

    std::vector<double> bin_confidence_sum(bin_count, 0.0);
    double brier_sum = 0.0;
    double nll_sum = 0.0;
    std::vector<std::pair<double, bool>> ranked;
    ranked.reserve(samples.size());

    for (const auto& sample : samples) {
        const double p = sample.confidence;
        const bool correct = sample.correct;
        if (correct)
            ++metrics.correct_count;

        // 1.0 は最後の区間へ入れる
        const std::size_t index =
            std::min(bin_count - 1, static_cast<std::size_t>(std::floor(p * static_cast<double>(bin_count))));
        auto& bin = metrics.bins[index];
        ++bin.count;
        if (!correct)
            ++bin.error_count;
        bin_confidence_sum[index] += p;

        // Brier と NLL の正解ラベルは 1（正解）・0（誤り）
        const double y = correct ? 1.0 : 0.0;
        brier_sum += (p - y) * (p - y);
        const double clamped = std::clamp(p, kProbabilityFloor, 1.0 - kProbabilityFloor);
        nll_sum -= y * std::log(clamped) + (1.0 - y) * std::log(1.0 - clamped);

        // 高confidence の誤りと、信頼レーンの誤り（false-safe）・信頼レーン外の正解（false-risk）を数える
        if (p >= options.high_confidence_threshold) {
            ++metrics.high_confidence_count;
            if (!correct)
                ++metrics.high_confidence_error_count;
        }
        const bool trusted = p >= options.trust_threshold;
        if (trusted && !correct)
            ++metrics.false_safe_count;
        if (!trusted && correct)
            ++metrics.false_risk_count;

        // 誤り検出の順位は「低いほど誤りやすい」ので 1 - confidence をリスクとして使う
        ranked.emplace_back(1.0 - p, !correct);
    }

    const double total = static_cast<double>(metrics.count);
    double ece = 0.0;
    for (std::size_t i = 0; i < bin_count; ++i) {
        auto& bin = metrics.bins[i];
        if (bin.count == 0)
            continue;
        const double count = static_cast<double>(bin.count);
        bin.mean_confidence = bin_confidence_sum[i] / count;
        bin.accuracy = static_cast<double>(bin.count - bin.error_count) / count;
        ece += (count / total) * std::abs(bin.accuracy - bin.mean_confidence);
    }
    metrics.ece = ece;
    metrics.brier = brier_sum / total;
    metrics.nll = nll_sum / total;

    if (metrics.high_confidence_count > 0) {
        metrics.high_confidence_error_rate = static_cast<double>(metrics.high_confidence_error_count) /
                                             static_cast<double>(metrics.high_confidence_count);
    }
    metrics.false_safe_rate = static_cast<double>(metrics.false_safe_count) / total;
    metrics.false_risk_rate = static_cast<double>(metrics.false_risk_count) / total;
    metrics.auroc = compute_auroc(std::move(ranked));
    return metrics;
}

CalibrationEvalReport evaluate_calibration_holdout(const std::vector<CalibrationEvalSample>& samples,
                                                   const CalibrationEvalOptions& options,
                                                   const CalibrationEvalContext& context) {
    if (context.calibrator_id.empty()) {
        throw std::invalid_argument("calibration report requires calibrator_id");
    }
    if (context.dataset_version.empty()) {
        throw std::invalid_argument("calibration report requires dataset_version");
    }
    validate_options(options);

    std::set<std::string> seen_ids;
    for (const auto& sample : samples) {
        validate_sample(sample);
        if (!seen_ids.insert(sample.sample_id).second) {
            throw std::invalid_argument("calibration holdout sample_id must be unique: " + sample.sample_id);
        }
    }

    CalibrationEvalReport report;
    report.calibrator_id = context.calibrator_id;
    report.calibrator_version = context.calibrator_version;
    report.dataset_version = context.dataset_version;
    report.min_teacher_level = context.min_teacher_level;
    report.options = options;
    report.input_count = samples.size();

    // 教師品質の下限未満は holdout に使わず、件数だけ残す
    std::vector<CalibrationEvalSample> selected;
    for (const auto& sample : samples) {
        if (static_cast<int>(sample.teacher_level) < static_cast<int>(context.min_teacher_level)) {
            ++report.excluded_low_teacher_count;
            continue;
        }
        selected.push_back(sample);
    }
    if (selected.empty()) {
        throw std::invalid_argument("calibration holdout has no sample at the required teacher level");
    }
    // 浮動小数点の和の順序を固定するため、sample_id 順に集計する
    std::sort(selected.begin(), selected.end(),
              [](const CalibrationEvalSample& a, const CalibrationEvalSample& b) { return a.sample_id < b.sample_id; });

    report.overall = compute_calibration_metrics(selected, options);

    // board_size・phase・teacher・tag ごとに slice へ振り分ける
    std::map<std::string, std::vector<CalibrationEvalSample>> groups;
    for (const auto& sample : selected) {
        groups["board_size=" + std::to_string(sample.board_size)].push_back(sample);
        groups["phase=" + sample.phase].push_back(sample);
        groups["teacher=" + teacher_level_name(sample.teacher_level)].push_back(sample);
        const std::set<std::string> unique_tags(sample.tags.begin(), sample.tags.end());
        for (const auto& tag : unique_tags) {
            groups["tag=" + tag].push_back(sample);
        }
    }
    for (const auto& [key, group] : groups) {
        report.slices[key] = compute_calibration_metrics(group, options);
    }
    return report;
}

CalibrationGateResult compare_calibration_reports(const CalibrationEvalReport& candidate,
                                                  const CalibrationEvalReport& baseline,
                                                  const CalibrationGateProfile& profile) {
    validate_gate_profile(profile);

    CalibrationGateResult result;
    const auto fail = [&result](std::string message) { result.failures.push_back(std::move(message)); };

    // 版や閾値が違う報告は比べない（同じ holdout・同じ条件でのみ比較する）
    if (candidate.dataset_version != baseline.dataset_version) {
        fail("dataset の版が基準と違うため比較できない");
    }
    if (candidate.options.bin_count != baseline.options.bin_count ||
        candidate.options.high_confidence_threshold != baseline.options.high_confidence_threshold ||
        candidate.options.trust_threshold != baseline.options.trust_threshold) {
        fail("分割数または閾値が基準と違うため比較できない");
    }
    if (!result.failures.empty()) {
        result.passed = false;
        return result;
    }

    // 必須 slice（既定は exact 教師）が件数を満たして存在するか
    for (const auto& key : profile.required_slices) {
        const auto it = candidate.slices.find(key);
        if (it == candidate.slices.end() || it->second.count < profile.min_slice_count) {
            fail("必須スライス " + key + " が候補に無いか件数不足");
        }
    }

    // 全体の高confidence誤り率と ECE の悪化を確かめる
    const auto& cand_overall = candidate.overall;
    const auto& base_overall = baseline.overall;
    if (base_overall.high_confidence_count > 0) {
        if (cand_overall.high_confidence_count == 0) {
            fail("候補に高confidenceの sample が無い");
        } else if (cand_overall.high_confidence_error_rate >
                   base_overall.high_confidence_error_rate + profile.max_high_confidence_error_rate_increase) {
            fail("全体の高confidence誤り率が基準より悪化（候補 " +
                 format_value(cand_overall.high_confidence_error_rate) + "、基準 " +
                 format_value(base_overall.high_confidence_error_rate) + "）");
        }
    }
    if (cand_overall.ece > base_overall.ece + profile.max_ece_increase) {
        fail("全体のECEが基準より悪化（候補 " + format_value(cand_overall.ece) + "、基準 " +
             format_value(base_overall.ece) + "）");
    }

    // 基準で件数を満たす slice を比べる。件数不足は飛ばす
    for (const auto& [key, base] : baseline.slices) {
        if (base.count < profile.min_slice_count) {
            ++result.skipped_slice_count;
            continue;
        }
        const auto it = candidate.slices.find(key);
        if (it == candidate.slices.end()) {
            fail("スライス " + key + " が候補に無い");
            continue;
        }
        const auto& cand = it->second;
        ++result.compared_slice_count;
        if (cand.count < profile.min_slice_count) {
            fail("スライス " + key + " の候補件数が不足");
            continue;
        }
        if (cand.ece > base.ece + profile.max_ece_increase) {
            fail("スライス " + key + " のECEが基準より悪化（候補 " + format_value(cand.ece) + "、基準 " +
                 format_value(base.ece) + "）");
        }
        if (cand.ece > profile.max_slice_ece) {
            fail("スライス " + key + " のECEが上限 " + format_value(profile.max_slice_ece) + " を超える（候補 " +
                 format_value(cand.ece) + "）");
        }
        if (base.high_confidence_count > 0) {
            if (cand.high_confidence_count == 0) {
                fail("スライス " + key + " に候補の高confidenceの sample が無い");
            } else if (cand.high_confidence_error_rate >
                       base.high_confidence_error_rate + profile.max_high_confidence_error_rate_increase) {
                fail("スライス " + key + " の高confidence誤り率が基準より悪化");
            }
        }
    }

    // 基準に無い候補だけの slice も、ECE の絶対上限だけは確かめる
    for (const auto& [key, cand] : candidate.slices) {
        if (baseline.slices.count(key) != 0)
            continue;
        if (cand.count < profile.min_slice_count)
            continue;
        if (cand.ece > profile.max_slice_ece) {
            fail("スライス " + key + " のECEが上限 " + format_value(profile.max_slice_ece) + " を超える（候補 " +
                 format_value(cand.ece) + "）");
        }
    }

    result.passed = result.failures.empty();
    return result;
}

std::string calibration_report_to_json(const CalibrationEvalReport& report) {
    std::ostringstream out;
    out << "{\"format\":\"" << kCalibrationReportFormat << "\"" << ",\"calibrator_id\":\""
        << escape_json(report.calibrator_id) << "\"" << ",\"calibrator_version\":\""
        << escape_json(report.calibrator_version) << "\"" << ",\"dataset_version\":\""
        << escape_json(report.dataset_version) << "\"" << ",\"min_teacher_level\":\""
        << teacher_level_name(report.min_teacher_level) << "\""
        << ",\"options\":{\"bin_count\":" << report.options.bin_count << ",\"high_confidence_threshold\":";
    write_number(out, report.options.high_confidence_threshold);
    out << ",\"trust_threshold\":";
    write_number(out, report.options.trust_threshold);
    out << "},\"input_count\":" << report.input_count
        << ",\"excluded_low_teacher_count\":" << report.excluded_low_teacher_count << ",\"overall\":";
    write_metrics(out, report.overall);
    out << ",\"slices\":{";
    bool first = true;
    for (const auto& [key, metrics] : report.slices) {
        if (!first)
            out << ',';
        first = false;
        out << "\"" << escape_json(key) << "\":";
        write_metrics(out, metrics);
    }
    out << "}}";
    return out.str();
}

} // namespace kadoka::othello
