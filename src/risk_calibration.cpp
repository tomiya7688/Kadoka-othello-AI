#include "kadoka_othello/risk_calibration.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

namespace {

// 対数の引数を0と1から離すための下限（既存の LogisticCalibrator と同じ値を使う）
constexpr double kProbabilityFloor = 1e-6;
// Newton 法の反復上限。収束しなくても打ち切り、その時点の値を使う
constexpr std::size_t kNewtonMaxIterations = 100;
// Newton 法の停止判定。更新量がこれ未満になれば収束とみなす
constexpr double kNewtonTolerance = 1e-10;
// Platt の傾き・切片の絶対値の上限（完全分離のデータで発散させないため）
constexpr double kPlattParameterLimit = 50.0;
// Hessian の対角に足す小さな正則化項（逆行列を安定に取るため）
constexpr double kPlattRidge = 1e-9;
// 温度の探索範囲の下端と上端
constexpr double kTemperatureMin = 0.05;
constexpr double kTemperatureMax = 20.0;
// 黄金分割探索の反復数
constexpr std::size_t kGoldenIterations = 120;

/*
{
  "責務": { "require_unit": "値が有限で0〜1の範囲にあることを確かめ、外れていれば拒否する" },
  "引数": { "value": "確かめる値", "what": "エラーメッセージに出す値の名前" },
  "エラー": { "std::invalid_argument": "NaN・Inf・0〜1外の時" }
}
*/
void require_unit(double value, const char* what) {
    // NaN と Inf は比較で通ってしまうため、有限性を先に確かめる
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(what) + " must be finite and within [0, 1]");
    }
}

/*
{
  "責務": { "is_valid_phase": "段階の名前が opening・midgame・endgame のどれかを判定する" },
  "引数": { "phase": "判定する段階の名前" },
  "戻り値": { "valid": "既知の段階の時true" }
}
*/
bool is_valid_phase(const std::string& phase) {
    return phase == "opening" || phase == "midgame" || phase == "endgame";
}

/*
{
  "責務": { "require_board_size": "盤面サイズが6・8・10のどれかを確かめ、違えば拒否する" },
  "引数": { "board_size": "確かめる盤面サイズ" },
  "エラー": { "std::invalid_argument": "6・8・10以外の時" }
}
*/
void require_board_size(std::size_t board_size) {
    if (board_size != 6 && board_size != 8 && board_size != 10) {
        throw std::invalid_argument("risk calibration board_size must be 6, 8 or 10");
    }
}

/*
{
  "責務": { "require_phase": "段階の名前が既知かを確かめ、違えば拒否する" },
  "引数": { "phase": "確かめる段階の名前" },
  "エラー": { "std::invalid_argument": "opening・midgame・endgame 以外の時" }
}
*/
void require_phase(const std::string& phase) {
    if (!is_valid_phase(phase)) {
        throw std::invalid_argument("risk calibration phase must be opening, midgame or endgame");
    }
}

/*
{
  "責務": { "require_non_empty": "識別子や版の文字列が空でないことを確かめる" },
  "引数": { "value": "確かめる文字列", "what": "エラーメッセージに出す項目名" },
  "エラー": { "std::invalid_argument": "空文字の時" }
}
*/
void require_non_empty(const std::string& value, const char* what) {
    if (value.empty()) {
        throw std::invalid_argument(std::string(what) + " must not be empty");
    }
}

/*
{
  "責務": { "logit_of": "0〜1の確率を端で発散しないよう丸めてlogitにする" },
  "引数": { "p": "0〜1の確率" },
  "戻り値": { "logit": "log(p/(1-p)) の値" }
}
*/
double logit_of(double p) {
    const double clamped = std::min(std::max(p, kProbabilityFloor), 1.0 - kProbabilityFloor);
    return std::log(clamped / (1.0 - clamped));
}

/*
{
  "責務": { "sigmoid": "logit を確率へ戻す" },
  "引数": { "z": "実数の logit" },
  "戻り値": { "p": "0〜1の確率" }
}
*/
double sigmoid(double z) {
    return 1.0 / (1.0 + std::exp(-z));
}

/*
{
  "責務": { "binary_nll": "確率と正誤から負の対数尤度の和を計算する" },
  "引数": {
    "probabilities": "各 sample の予測確率（0〜1）",
    "labels": "各 sample の正解（真なら1）"
  },
  "戻り値": { "sum": "負の対数尤度の和" }
}
*/
double binary_nll(const std::vector<double>& probabilities, const std::vector<bool>& labels) {
    double sum = 0.0;
    for (std::size_t i = 0; i < probabilities.size(); ++i) {
        const double p = std::min(std::max(probabilities[i], kProbabilityFloor), 1.0 - kProbabilityFloor);
        sum -= labels[i] ? std::log(p) : std::log(1.0 - p);
    }
    return sum;
}

/*
{
  "責務": { "fit_platt": "logit 空間の傾きと切片を Newton 法で NLL の最小点へ合わせる（Platt scaling）" },
  "処理": [
    "入力を logit に変換する",
    "NLL の勾配と Hessian を作り、正則化した Newton 法で (傾き, 切片) を更新する",
    "更新量が閾値未満になるか反復上限に達したら止める"
  ],
  "引数": {
    "raw": "校正前の確率（0〜1）",
    "label": "正解の真偽"
  },
  "戻り値": { "slope・intercept": "logit 変換後に掛ける傾きと加える切片" },
  "補足": [
    "完全分離のデータでは傾きが発散するため、kPlattParameterLimit で挟む"
  ]
}
*/
std::pair<double, double> fit_platt(const std::vector<double>& raw, const std::vector<bool>& label) {
    double a = 1.0;
    double b = 0.0;
    std::vector<double> z;
    z.reserve(raw.size());
    for (double p : raw) {
        z.push_back(logit_of(p));
    }
    for (std::size_t iter = 0; iter < kNewtonMaxIterations; ++iter) {
        double g_a = 0.0;
        double g_b = 0.0;
        double h_aa = kPlattRidge;
        double h_ab = 0.0;
        double h_bb = kPlattRidge;
        for (std::size_t i = 0; i < z.size(); ++i) {
            const double p = sigmoid(a * z[i] + b);
            const double diff = p - (label[i] ? 1.0 : 0.0);
            const double w = p * (1.0 - p);
            g_a += diff * z[i];
            g_b += diff;
            h_aa += w * z[i] * z[i];
            h_ab += w * z[i];
            h_bb += w;
        }
        // Hessian の逆行列を2x2で直接使う（行列計算の依存を増やさないため）
        const double det = h_aa * h_bb - h_ab * h_ab;
        if (!(det > 0.0) || !std::isfinite(det)) {
            break;
        }
        const double step_a = (h_bb * g_a - h_ab * g_b) / det;
        const double step_b = (-h_ab * g_a + h_aa * g_b) / det;
        a = std::min(std::max(a - step_a, -kPlattParameterLimit), kPlattParameterLimit);
        b = std::min(std::max(b - step_b, -kPlattParameterLimit), kPlattParameterLimit);
        if (std::max(std::fabs(step_a), std::fabs(step_b)) < kNewtonTolerance) {
            break;
        }
    }
    return {a, b};
}

/*
{
  "責務": { "fit_temperature": "logit を割る温度を黄金分割探索で NLL の最小点へ合わせる（temperature scaling）" },
  "処理": [
    "温度の対数を探索範囲で区切り、黄金分割で NLL を最小にする点を探す",
    "各候補の温度で NLL を計算して比べる"
  ],
  "引数": {
    "raw": "校正前の確率（0〜1）",
    "label": "正解の真偽"
  },
  "戻り値": { "temperature": "正の有限値の温度" }
}
*/
double fit_temperature(const std::vector<double>& raw, const std::vector<bool>& label) {
    std::vector<double> z;
    z.reserve(raw.size());
    for (double p : raw) {
        z.push_back(logit_of(p));
    }
    // 温度 T の NLL を計算する（確率は logit を T で割って求める）
    auto nll_at = [&](double temperature) {
        std::vector<double> probabilities;
        probabilities.reserve(z.size());
        for (double value : z) {
            probabilities.push_back(sigmoid(value / temperature));
        }
        return binary_nll(probabilities, label);
    };
    // 温度は対数の空間で探す（温度の比で同じ刻みになるため）
    double lo = std::log(kTemperatureMin);
    double hi = std::log(kTemperatureMax);
    const double ratio = (std::sqrt(5.0) - 1.0) / 2.0;
    double x1 = hi - ratio * (hi - lo);
    double x2 = lo + ratio * (hi - lo);
    double f1 = nll_at(std::exp(x1));
    double f2 = nll_at(std::exp(x2));
    for (std::size_t iter = 0; iter < kGoldenIterations; ++iter) {
        if (f1 < f2) {
            hi = x2;
            x2 = x1;
            f2 = f1;
            x1 = hi - ratio * (hi - lo);
            f1 = nll_at(std::exp(x1));
        } else {
            lo = x1;
            x1 = x2;
            f1 = f2;
            x2 = lo + ratio * (hi - lo);
            f2 = nll_at(std::exp(x2));
        }
    }
    return std::exp((lo + hi) / 2.0);
}

/*
{
  "責務": { "fit_isotonic": "校正前の値の昇順に pool adjacent violators を適用し、単調増加の階段を作る" },
  "処理": [
    "校正前の値で並べ、同じ値の sample を1つの塊にまとめる",
    "前の塊の平均が後ろより大きい間は塊を結合する",
    "塊ごとに上端の入力と平均の正解率を階段として出す"
  ],
  "引数": {
    "raw": "校正前の確率（0〜1）",
    "label": "正解の真偽"
  },
  "戻り値": { "steps": "上端の昇順の階段。出力は非減少" }
}
*/
std::vector<IsotonicStep> fit_isotonic(const std::vector<double>& raw, const std::vector<bool>& label) {
    std::vector<std::size_t> order(raw.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    // 同じ値の並び順に依らないよう、値と添字で決定的に並べる
    std::sort(order.begin(), order.end(), [&](std::size_t l, std::size_t r) {
        if (raw[l] != raw[r]) {
            return raw[l] < raw[r];
        }
        return l < r;
    });
    struct Block {
        double positives;
        double count;
        double upper;
    };
    std::vector<Block> blocks;
    for (std::size_t i = 0; i < order.size();) {
        // 同じ校正前の値の sample を1つの塊に入れる
        Block block{0.0, 0.0, raw[order[i]]};
        std::size_t j = i;
        while (j < order.size() && raw[order[j]] == raw[order[i]]) {
            block.positives += label[order[j]] ? 1.0 : 0.0;
            block.count += 1.0;
            ++j;
        }
        blocks.push_back(block);
        // 平均が逆転している間は結合する（比は積で比べ、割り算の丸めを避ける）
        while (blocks.size() >= 2) {
            Block& prev = blocks[blocks.size() - 2];
            const Block& last = blocks.back();
            if (prev.positives * last.count <= last.positives * prev.count) {
                break;
            }
            prev.positives += last.positives;
            prev.count += last.count;
            prev.upper = last.upper;
            blocks.pop_back();
        }
        i = j;
    }
    std::vector<IsotonicStep> steps;
    steps.reserve(blocks.size());
    for (const Block& block : blocks) {
        steps.push_back(IsotonicStep{block.upper, block.positives / block.count});
    }
    return steps;
}

/*
{
  "責務": { "validate_fitted_calibrator": "校正器の parameter が方式ごとに有効な範囲にあるか検証する" },
  "引数": { "calibrator": "検証する校正器" },
  "エラー": { "std::invalid_argument": "傾き・切片・温度が非有限、温度が正でない、階段が空・非単調・値域外の時" }
}
*/
void validate_fitted_calibrator(const FittedCalibrator& calibrator) {
    switch (calibrator.method) {
    case RiskCalibrationMethod::kPlatt:
        if (!std::isfinite(calibrator.slope) || !std::isfinite(calibrator.intercept)) {
            throw std::invalid_argument("risk calibrator slope and intercept must be finite");
        }
        return;
    case RiskCalibrationMethod::kTemperature:
        if (!std::isfinite(calibrator.temperature) || calibrator.temperature <= 0.0) {
            throw std::invalid_argument("risk calibrator temperature must be positive and finite");
        }
        return;
    case RiskCalibrationMethod::kIsotonic:
        break;
    }
    if (calibrator.steps.empty()) {
        throw std::invalid_argument("isotonic calibrator must have at least one step");
    }
    for (std::size_t i = 0; i < calibrator.steps.size(); ++i) {
        const IsotonicStep& step = calibrator.steps[i];
        require_unit(step.upper, "isotonic step upper");
        require_unit(step.value, "isotonic step value");
        if (i > 0) {
            const IsotonicStep& prev = calibrator.steps[i - 1];
            if (!(step.upper > prev.upper) || step.value < prev.value) {
                throw std::invalid_argument("isotonic steps must be strictly increasing in upper and non-decreasing in value");
            }
        }
    }
}

/*
{
  "責務": { "validate_method": "校正の fit 方式が既知かを確かめる" },
  "引数": { "method": "確かめる校正方式" },
  "エラー": { "std::invalid_argument": "未知の方式の時" }
}
*/
void validate_method(RiskCalibrationMethod method) {
    switch (method) {
    case RiskCalibrationMethod::kPlatt:
    case RiskCalibrationMethod::kTemperature:
    case RiskCalibrationMethod::kIsotonic:
        return;
    }
    throw std::invalid_argument("risk calibration method is unknown");
}

/*
{
  "責務": { "parse_method_name": "JSON の方式名を校正方式へ戻す" },
  "引数": { "name": "方式の名前（platt・temperature・isotonic）" },
  "戻り値": { "method": "対応する校正方式" },
  "エラー": { "std::invalid_argument": "未知の名前の時" }
}
*/
RiskCalibrationMethod parse_method_name(const std::string& name) {
    if (name == "platt") {
        return RiskCalibrationMethod::kPlatt;
    }
    if (name == "temperature") {
        return RiskCalibrationMethod::kTemperature;
    }
    if (name == "isotonic") {
        return RiskCalibrationMethod::kIsotonic;
    }
    throw std::invalid_argument("risk calibration method name is unknown: " + name);
}

/*
{
  "責務": { "is_valid_profile_key": "profile の上書きキーが board=N;phase=P・board=N・phase=P のどれかの形式かを判定する" },
  "引数": { "key": "判定するキー" },
  "戻り値": { "valid": "既知の形式の時true" }
}
*/
bool is_valid_profile_key(const std::string& key) {
    const std::string board_prefix = "board=";
    const std::string phase_prefix = "phase=";
    const auto valid_board = [](const std::string& text) {
        return text == "6" || text == "8" || text == "10";
    };
    if (key.rfind(board_prefix, 0) == 0) {
        const std::size_t sep = key.find(';');
        if (sep == std::string::npos) {
            return valid_board(key.substr(board_prefix.size()));
        }
        const std::string phase_part = key.substr(sep + 1);
        return valid_board(key.substr(board_prefix.size(), sep - board_prefix.size()))
            && phase_part.rfind(phase_prefix, 0) == 0 && is_valid_phase(phase_part.substr(phase_prefix.size()));
    }
    return key.rfind(phase_prefix, 0) == 0 && is_valid_phase(key.substr(phase_prefix.size()));
}

/*
{
  "責務": { "number_text": "有限の double を JSON の数値として読み直せる17桁の文字列にする" },
  "引数": { "value": "書く値" },
  "戻り値": { "text": "数値の文字列" },
  "エラー": { "std::invalid_argument": "NaN・Inf の時（JSON に書けないため）" }
}
*/
std::string number_text(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("risk calibration JSON cannot contain non-finite numbers");
    }
    std::ostringstream out;
    out.precision(17);
    out << value;
    return out.str();
}

/*
{
  "責務": { "write_fitted_calibrator": "校正器の parameter を JSON オブジェクトとして書く" },
  "引数": {
    "out": "書き出す文字列ストリーム",
    "calibrator": "書く校正器"
  },
  "副作用": { "out": "JSON オブジェクトを追記する" }
}
*/
void write_fitted_calibrator(std::ostringstream& out, const FittedCalibrator& calibrator) {
    out << "{\"method\":" << json_quote(risk_calibration_method_name(calibrator.method))
        << ",\"slope\":" << number_text(calibrator.slope)
        << ",\"intercept\":" << number_text(calibrator.intercept)
        << ",\"temperature\":" << number_text(calibrator.temperature)
        << ",\"steps\":[";
    for (std::size_t i = 0; i < calibrator.steps.size(); ++i) {
        if (i) {
            out << ',';
        }
        out << "{\"upper\":" << number_text(calibrator.steps[i].upper)
            << ",\"value\":" << number_text(calibrator.steps[i].value) << '}';
    }
    out << "],\"fit_count\":" << calibrator.fit_count << '}';
}

/*
{
  "責務": { "write_profile": "threshold profile を JSON オブジェクトとして書く" },
  "引数": {
    "out": "書き出す文字列ストリーム",
    "profile": "書く profile"
  },
  "副作用": { "out": "JSON オブジェクトを追記する" }
}
*/
void write_profile(std::ostringstream& out, const RiskThresholdProfile& profile) {
    out << "{\"profile_id\":" << json_quote(profile.profile_id)
        << ",\"hard_reject_threshold\":" << number_text(profile.hard_reject_threshold)
        << ",\"soft_penalty_threshold\":" << number_text(profile.soft_penalty_threshold)
        << ",\"minimum_confidence\":" << number_text(profile.minimum_confidence)
        << ",\"safe_probability_threshold\":" << number_text(profile.safe_probability_threshold)
        << ",\"minimum_safe_moves\":" << profile.minimum_safe_moves
        << ",\"least_bad_fallback\":" << json_quote(profile.least_bad_fallback) << '}';
}

/*
{
  "責務": { "field": "JSON オブジェクトから必須の項目を取り出す" },
  "引数": {
    "object": "項目を持つ JSON オブジェクト",
    "key": "項目名"
  },
  "戻り値": { "value": "取り出した値への参照" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または項目が無い時" }
}
*/
const JsonValue& field(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("risk calibration JSON expects an object");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("risk calibration JSON is missing field: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "number_field": "必須の有限数値の項目を読む" },
  "引数": {
    "object": "項目を持つ JSON オブジェクト",
    "key": "項目名"
  },
  "戻り値": { "number": "読んだ数値" },
  "エラー": { "std::invalid_argument": "数値でない、または有限でない時" }
}
*/
double number_field(const JsonValue& object, std::string_view key) {
    const JsonValue& value = field(object, key);
    if (value.kind != JsonValue::Kind::Number || !std::isfinite(value.number)) {
        throw std::invalid_argument("risk calibration JSON field must be a finite number: " + std::string(key));
    }
    return value.number;
}

/*
{
  "責務": { "count_field": "必須の非負整数の項目を読む" },
  "引数": {
    "object": "項目を持つ JSON オブジェクト",
    "key": "項目名"
  },
  "戻り値": { "count": "読んだ件数" },
  "エラー": { "std::invalid_argument": "非負の整数でない時" }
}
*/
std::size_t count_field(const JsonValue& object, std::string_view key) {
    const double value = number_field(object, key);
    if (value < 0.0 || std::floor(value) != value || value > 1e15) {
        throw std::invalid_argument("risk calibration JSON field must be a non-negative integer: " + std::string(key));
    }
    return static_cast<std::size_t>(value);
}

/*
{
  "責務": { "string_field": "必須の文字列の項目を読む" },
  "引数": {
    "object": "項目を持つ JSON オブジェクト",
    "key": "項目名"
  },
  "戻り値": { "text": "読んだ文字列" },
  "エラー": { "std::invalid_argument": "文字列でない時" }
}
*/
std::string string_field(const JsonValue& object, std::string_view key) {
    const JsonValue& value = field(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("risk calibration JSON field must be a string: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "bool_field": "必須の真偽値の項目を読む" },
  "引数": {
    "object": "項目を持つ JSON オブジェクト",
    "key": "項目名"
  },
  "戻り値": { "flag": "読んだ真偽値" },
  "エラー": { "std::invalid_argument": "真偽値でない時" }
}
*/
bool bool_field(const JsonValue& object, std::string_view key) {
    const JsonValue& value = field(object, key);
    if (value.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument("risk calibration JSON field must be a boolean: " + std::string(key));
    }
    return value.boolean;
}

/*
{
  "責務": { "require_format": "JSON の format が期待値と一致するかを確かめる" },
  "引数": {
    "root": "読んだ JSON のルート",
    "expected": "期待する format の文字列"
  },
  "エラー": { "std::invalid_argument": "format が違う時" }
}
*/
void require_format(const JsonValue& root, const char* expected) {
    if (string_field(root, "format") != expected) {
        throw std::invalid_argument(std::string("risk calibration JSON format must be ") + expected);
    }
}

/*
{
  "責務": { "parse_fitted_calibrator": "JSON オブジェクトを校正器へ戻し、parameter を検証する" },
  "引数": { "object": "校正器の JSON オブジェクト" },
  "戻り値": { "calibrator": "読み直した校正器" },
  "エラー": { "std::invalid_argument": "項目が欠けた・型違い・parameter が不正な時" }
}
*/
FittedCalibrator parse_fitted_calibrator(const JsonValue& object) {
    FittedCalibrator calibrator;
    calibrator.method = parse_method_name(string_field(object, "method"));
    calibrator.slope = number_field(object, "slope");
    calibrator.intercept = number_field(object, "intercept");
    calibrator.temperature = number_field(object, "temperature");
    const JsonValue& steps = field(object, "steps");
    if (steps.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("risk calibrator steps must be an array");
    }
    for (const JsonValue& step : steps.array) {
        calibrator.steps.push_back(IsotonicStep{number_field(step, "upper"), number_field(step, "value")});
    }
    calibrator.fit_count = count_field(object, "fit_count");
    validate_fitted_calibrator(calibrator);
    return calibrator;
}

/*
{
  "責務": { "parse_profile": "JSON オブジェクトを threshold profile へ戻し、検証する" },
  "引数": { "object": "profile の JSON オブジェクト" },
  "戻り値": { "profile": "読み直した profile" },
  "エラー": { "std::invalid_argument": "項目が欠けた・型違い・値域外の時" }
}
*/
RiskThresholdProfile parse_profile(const JsonValue& object) {
    RiskThresholdProfile profile;
    profile.profile_id = string_field(object, "profile_id");
    profile.hard_reject_threshold = number_field(object, "hard_reject_threshold");
    profile.soft_penalty_threshold = number_field(object, "soft_penalty_threshold");
    profile.minimum_confidence = number_field(object, "minimum_confidence");
    profile.safe_probability_threshold = number_field(object, "safe_probability_threshold");
    profile.minimum_safe_moves = count_field(object, "minimum_safe_moves");
    profile.least_bad_fallback = string_field(object, "least_bad_fallback");
    validate_risk_threshold_profile(profile);
    return profile;
}

/*
{
  "責務": { "write_hard_metrics": "hard reject の指標を JSON オブジェクトとして書く" },
  "引数": {
    "out": "書き出す文字列ストリーム",
    "hard": "書く指標"
  },
  "副作用": { "out": "JSON オブジェクトを追記する" }
}
*/
void write_hard_metrics(std::ostringstream& out, const RiskHardMetrics& hard) {
    out << "{\"count\":" << hard.count << ",\"catastrophic_count\":" << hard.catastrophic_count
        << ",\"hard_rejected_count\":" << hard.hard_rejected_count
        << ",\"true_reject_count\":" << hard.true_reject_count
        << ",\"precision\":" << number_text(hard.precision)
        << ",\"recall\":" << number_text(hard.recall)
        << ",\"coverage\":" << number_text(hard.coverage)
        << ",\"false_safe\":{\"count\":" << hard.false_safe_count
        << ",\"rate\":" << number_text(hard.false_safe_rate) << "}"
        << ",\"false_risk\":{\"count\":" << hard.false_risk_count
        << ",\"rate\":" << number_text(hard.false_risk_rate) << "}}";
}

/*
{
  "責務": { "require_unique_sample_ids": "sample_id が dataset 内で重複していないかを確かめる" },
  "引数": { "samples": "確かめる sample の一覧" },
  "エラー": { "std::invalid_argument": "sample_id が重複する時、または空の時" }
}
*/
void require_unique_sample_ids(const std::vector<RiskLabeledSample>& samples) {
    std::set<std::string> seen;
    for (const RiskLabeledSample& sample : samples) {
        require_non_empty(sample.sample_id, "risk sample_id");
        if (!seen.insert(sample.sample_id).second) {
            throw std::invalid_argument("risk sample_id must be unique: " + sample.sample_id);
        }
    }
}

/*
{
  "責務": { "require_labeled_sample": "教師付き sample の raw・盤面・段階が有効かを確かめる" },
  "引数": { "sample": "確かめる sample" },
  "エラー": { "std::invalid_argument": "raw が範囲外、盤面サイズ・段階が不正な時" }
}
*/
void require_labeled_sample(const RiskLabeledSample& sample) {
    require_unit(sample.raw.p_catastrophic, "raw p_catastrophic");
    require_unit(sample.raw.p_safe_within_regret, "raw p_safe_within_regret");
    require_board_size(sample.board_size);
    require_phase(sample.phase);
}

/*
{
  "責務": { "calibrated_unit": "校正済みの確率が有限で0〜1かを確かめ、そのまま返す" },
  "引数": { "value": "校正後の確率", "what": "エラーメッセージに出す名前" },
  "戻り値": { "value": "同じ値" },
  "エラー": { "std::invalid_argument": "NaN・Inf・0〜1外の時（校正器が不正な値を返した）" }
}
*/
double calibrated_unit(double value, const char* what) {
    require_unit(value, what);
    return value;
}

/*
{
  "責務": { "fit_book": "1 target について global と bucket 別の校正器を fit する" },
  "処理": [
    "全件から global の校正器を fit する",
    "use_buckets なら bucket ごとに件数を数え、件数と両正誤の条件を満たす bucket だけ fit する"
  ],
  "引数": {
    "samples": "校正用 sample",
    "target_is_catastrophic": "true なら壊滅的 target、false なら安全 target を使う",
    "options": "方式と bucket 設定"
  },
  "戻り値": { "book": "fit した校正器の集合" }
}
*/
RiskCalibratorBook fit_book(const std::vector<RiskLabeledSample>& samples, bool target_is_catastrophic,
                            const RiskCalibrationOptions& options) {
    // target に応じた raw 値と正解を取り出す
    const auto raw_of = [&](const RiskLabeledSample& s) {
        return target_is_catastrophic ? s.raw.p_catastrophic : s.raw.p_safe_within_regret;
    };
    const auto label_of = [&](const RiskLabeledSample& s) {
        return target_is_catastrophic ? s.catastrophic : s.safe_within_regret;
    };
    RiskCalibratorBook book;
    std::vector<double> raw;
    std::vector<bool> label;
    for (const RiskLabeledSample& s : samples) {
        raw.push_back(raw_of(s));
        label.push_back(label_of(s));
    }
    book.global = fit_calibrator(raw, label, options.method);
    if (!options.use_buckets) {
        return book;
    }
    // bucket ごとに sample の添字を集める。map の順で決定的に扱う
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        groups[risk_bucket_key(samples[i].board_size, samples[i].phase)].push_back(i);
    }
    for (const auto& [key, indices] : groups) {
        if (indices.size() < options.min_bucket_samples) {
            continue;
        }
        std::vector<double> bucket_raw;
        std::vector<bool> bucket_label;
        for (std::size_t i : indices) {
            bucket_raw.push_back(raw[i]);
            bucket_label.push_back(label[i]);
        }
        // 片方の正誤しか無い bucket は校正できないため global に任せる
        const bool has_positive = std::find(bucket_label.begin(), bucket_label.end(), true) != bucket_label.end();
        const bool has_negative = std::find(bucket_label.begin(), bucket_label.end(), false) != bucket_label.end();
        if (!has_positive || !has_negative) {
            continue;
        }
        book.buckets.emplace(key, fit_calibrator(bucket_raw, bucket_label, options.method));
    }
    return book;
}

/*
{
  "責務": { "pick_calibrator": "bucket があればその校正器を、無ければ global を選ぶ" },
  "引数": {
    "book": "校正器の集合",
    "key": "盤面サイズと段階から作った bucket 名"
  },
  "戻り値": { "calibrator": "選んだ校正器への参照", "bucket": "選んだ名前（無ければ global）" }
}
*/
std::pair<const FittedCalibrator*, std::string> pick_calibrator(const RiskCalibratorBook& book, const std::string& key) {
    const auto it = book.buckets.find(key);
    if (it != book.buckets.end()) {
        return {&it->second, key};
    }
    return {&book.global, "global"};
}

/*
{
  "責務": { "to_eval_sample": "校正後の確率を1つの信頼度と正誤に変換して holdout 評価用の sample を作る" },
  "引数": {
    "sample": "元の教師付き sample",
    "confidence": "評価に使う信頼度（0〜1）",
    "correct": "信頼度に対応する正誤"
  },
  "戻り値": { "eval": "CalibrationEvalSample" }
}
*/
CalibrationEvalSample to_eval_sample(const RiskLabeledSample& sample, double confidence, bool correct) {
    CalibrationEvalSample eval;
    eval.sample_id = sample.sample_id;
    eval.confidence = confidence;
    eval.correct = correct;
    eval.board_size = sample.board_size;
    eval.phase = sample.phase;
    eval.teacher_level = sample.teacher_level;
    eval.tags = sample.tags;
    return eval;
}

/*
{
  "責務": { "safe_div": "分子を分母で割る。分母が0なら0を返す" },
  "引数": {
    "numerator": "分子",
    "denominator": "分母"
  },
  "戻り値": { "ratio": "割った値（分母0なら0）" }
}
*/
double safe_div(double numerator, double denominator) {
    return denominator > 0.0 ? numerator / denominator : 0.0;
}

}  // namespace

std::string risk_calibration_method_name(RiskCalibrationMethod method) {
    switch (method) {
    case RiskCalibrationMethod::kPlatt:
        return "platt";
    case RiskCalibrationMethod::kTemperature:
        return "temperature";
    case RiskCalibrationMethod::kIsotonic:
        return "isotonic";
    }
    throw std::invalid_argument("risk calibration method is unknown");
}

std::string risk_bucket_key(std::size_t board_size, const std::string& phase) {
    require_board_size(board_size);
    require_phase(phase);
    return "board=" + std::to_string(board_size) + ";phase=" + phase;
}

FittedCalibrator fit_calibrator(const std::vector<double>& raw, const std::vector<bool>& label,
                                RiskCalibrationMethod method) {
    validate_method(method);
    if (raw.empty()) {
        throw std::invalid_argument("risk calibrator fit requires at least one sample");
    }
    if (raw.size() != label.size()) {
        throw std::invalid_argument("risk calibrator raw and label counts must match");
    }
    for (double value : raw) {
        require_unit(value, "risk calibrator raw");
    }
    const bool has_positive = std::find(label.begin(), label.end(), true) != label.end();
    const bool has_negative = std::find(label.begin(), label.end(), false) != label.end();
    if (!has_positive || !has_negative) {
        throw std::invalid_argument("risk calibrator fit requires both positive and negative labels");
    }
    FittedCalibrator calibrator;
    calibrator.method = method;
    calibrator.fit_count = raw.size();
    switch (method) {
    case RiskCalibrationMethod::kPlatt: {
        const auto [slope, intercept] = fit_platt(raw, label);
        calibrator.slope = slope;
        calibrator.intercept = intercept;
        break;
    }
    case RiskCalibrationMethod::kTemperature:
        calibrator.temperature = fit_temperature(raw, label);
        break;
    case RiskCalibrationMethod::kIsotonic:
        calibrator.steps = fit_isotonic(raw, label);
        break;
    }
    validate_fitted_calibrator(calibrator);
    return calibrator;
}

double apply_fitted_calibrator(const FittedCalibrator& calibrator, double raw) {
    require_unit(raw, "risk calibrator input");
    validate_fitted_calibrator(calibrator);
    switch (calibrator.method) {
    case RiskCalibrationMethod::kPlatt:
        // 既存の LogisticCalibrator へ委譲し、式を二重実装しない
        return calibrated_unit(LogisticCalibrator(calibrator.slope, calibrator.intercept).calibrate(raw),
                               "platt calibrated value");
    case RiskCalibrationMethod::kTemperature:
        // 既存の TemperatureCalibrator へ委譲する
        return calibrated_unit(TemperatureCalibrator(calibrator.temperature).calibrate(raw),
                               "temperature calibrated value");
    case RiskCalibrationMethod::kIsotonic:
        break;
    }
    // 階段は上端以下で最初に当たる段の値を使い、超えたら最後の段の値を使う
    for (const IsotonicStep& step : calibrator.steps) {
        if (raw <= step.upper) {
            return step.value;
        }
    }
    return calibrator.steps.back().value;
}

RiskCalibrationModel fit_risk_calibration_model(const std::vector<RiskLabeledSample>& samples,
                                                const RiskCalibrationOptions& options,
                                                const RiskFitContext& context) {
    require_non_empty(context.model_id, "risk model_id");
    require_non_empty(context.model_version, "risk model_version");
    require_non_empty(context.calibration_dataset_id, "risk calibration_dataset_id");
    require_non_empty(context.training_dataset_id, "risk training_dataset_id");
    // 校正 dataset と学習 dataset が同じだと、校正が学習結果を自己採点してしまうため拒否する
    if (context.calibration_dataset_id == context.training_dataset_id) {
        throw std::invalid_argument("risk calibration dataset must differ from the training dataset");
    }
    if (samples.empty()) {
        throw std::invalid_argument("risk calibration requires at least one sample");
    }
    require_unique_sample_ids(samples);
    // 学習に使った sample が校正に混ざっていないかを確かめる
    const std::set<std::string> training(context.training_sample_ids.begin(), context.training_sample_ids.end());
    for (const RiskLabeledSample& sample : samples) {
        require_labeled_sample(sample);
        if (training.count(sample.sample_id) != 0) {
            throw std::invalid_argument("risk calibration sample overlaps the training dataset: " + sample.sample_id);
        }
    }
    // sample_id 順に並べ、同じ入力集合から同じ parameter を得られるようにする
    std::vector<RiskLabeledSample> ordered = samples;
    std::sort(ordered.begin(), ordered.end(),
              [](const RiskLabeledSample& l, const RiskLabeledSample& r) { return l.sample_id < r.sample_id; });

    RiskCalibrationModel model;
    model.model_id = context.model_id;
    model.model_version = context.model_version;
    model.calibration_dataset_id = context.calibration_dataset_id;
    model.training_dataset_id = context.training_dataset_id;
    model.options = options;
    model.catastrophic = fit_book(ordered, true, options);
    model.safe_within_regret = fit_book(ordered, false, options);
    return model;
}

RiskScoreRecord calibrate_risk_score(const RiskCalibrationModel& model, const RiskRawScore& raw,
                                     std::size_t board_size, const std::string& phase) {
    require_unit(raw.p_catastrophic, "raw p_catastrophic");
    require_unit(raw.p_safe_within_regret, "raw p_safe_within_regret");
    const std::string key = risk_bucket_key(board_size, phase);
    // target ごとに bucket の有無が違い得るため、それぞれ選ぶ
    const auto [catastrophic_calibrator, catastrophic_bucket] = pick_calibrator(model.catastrophic, key);
    const auto [safe_calibrator, safe_bucket] = pick_calibrator(model.safe_within_regret, key);

    RiskScoreRecord record;
    record.raw = raw;
    record.calibrated.p_catastrophic =
        calibrated_unit(apply_fitted_calibrator(*catastrophic_calibrator, raw.p_catastrophic), "calibrated p_catastrophic");
    record.calibrated.p_safe_within_regret = calibrated_unit(
        apply_fitted_calibrator(*safe_calibrator, raw.p_safe_within_regret), "calibrated p_safe_within_regret");
    record.catastrophic_bucket = catastrophic_bucket;
    record.safe_bucket = safe_bucket;
    return record;
}

const RiskThresholdProfile& select_risk_profile(const RiskThresholdProfileSet& profiles, std::size_t board_size,
                                                const std::string& phase) {
    require_board_size(board_size);
    require_phase(phase);
    // 具体的な順に探す。両方一致・盤面のみ・段階のみ・既定
    const std::string board = "board=" + std::to_string(board_size);
    const std::string stage = "phase=" + phase;
    for (const std::string& key : {board + ";" + stage, board, stage}) {
        const auto it = profiles.overrides.find(key);
        if (it != profiles.overrides.end()) {
            return it->second;
        }
    }
    return profiles.fallback;
}

void validate_risk_threshold_profile(const RiskThresholdProfile& profile) {
    require_non_empty(profile.profile_id, "risk profile_id");
    require_unit(profile.hard_reject_threshold, "hard_reject_threshold");
    require_unit(profile.soft_penalty_threshold, "soft_penalty_threshold");
    require_unit(profile.minimum_confidence, "minimum_confidence");
    require_unit(profile.safe_probability_threshold, "safe_probability_threshold");
    if (profile.soft_penalty_threshold > profile.hard_reject_threshold) {
        throw std::invalid_argument("soft_penalty_threshold must not exceed hard_reject_threshold");
    }
    if (profile.least_bad_fallback != "lowest_catastrophic") {
        throw std::invalid_argument("least_bad_fallback must be lowest_catastrophic");
    }
}

RiskMoveDecision decide_risk_filter(const std::vector<RiskCandidateMove>& moves, const RiskThresholdProfile& profile) {
    if (moves.empty()) {
        throw std::invalid_argument("risk filter requires at least one candidate move");
    }
    validate_risk_threshold_profile(profile);
    for (const RiskCandidateMove& move : moves) {
        require_unit(move.risk.p_catastrophic, "calibrated p_catastrophic");
        require_unit(move.risk.p_safe_within_regret, "calibrated p_safe_within_regret");
        require_unit(move.routing.final_routing_confidence, "calibrated routing confidence");
    }

    RiskMoveDecision decision;
    decision.verdicts.reserve(moves.size());
    for (const RiskCandidateMove& move : moves) {
        RiskMoveVerdict verdict;
        // 校正済みの総合信頼度が低い時は hard reject の根拠として信用しない
        verdict.trusted = move.routing.final_routing_confidence >= profile.minimum_confidence;
        verdict.hard_rejected = verdict.trusted && move.risk.p_catastrophic >= profile.hard_reject_threshold;
        verdict.soft_penalized = move.risk.p_catastrophic >= profile.soft_penalty_threshold;
        verdict.safe = !verdict.hard_rejected && move.risk.p_safe_within_regret >= profile.safe_probability_threshold;
        decision.verdicts.push_back(verdict);
        if (verdict.hard_rejected) {
            ++decision.hard_rejected_count;
        }
        if (verdict.safe) {
            ++decision.safe_count;
        }
    }

    bool any_survivor = false;
    for (const RiskMoveVerdict& verdict : decision.verdicts) {
        any_survivor = any_survivor || !verdict.hard_rejected;
    }
    if (any_survivor && decision.safe_count >= profile.minimum_safe_moves) {
        // 残った候補から、安全手を先に、次に soft penalty の無い手を、p_safe の高い手を選ぶ
        std::size_t best = moves.size();
        for (std::size_t i = 0; i < moves.size(); ++i) {
            const RiskMoveVerdict& v = decision.verdicts[i];
            if (v.hard_rejected) {
                continue;
            }
            if (best == moves.size()) {
                best = i;
                continue;
            }
            const RiskMoveVerdict& b = decision.verdicts[best];
            const auto key_i = std::make_tuple(!v.safe, v.soft_penalized, -moves[i].risk.p_safe_within_regret,
                                               moves[i].risk.p_catastrophic, i);
            const auto key_b = std::make_tuple(!b.safe, b.soft_penalized, -moves[best].risk.p_safe_within_regret,
                                               moves[best].risk.p_catastrophic, best);
            if (key_i < key_b) {
                best = i;
            }
        }
        decision.chosen_index = best;
        decision.least_bad_used = false;
        return decision;
    }
    // 安全手が足りない時は、全候補の中で壊滅的確率が最小の手を選ぶ（添字の小さい方を同点で選ぶ）
    std::size_t least_bad = 0;
    for (std::size_t i = 1; i < moves.size(); ++i) {
        if (moves[i].risk.p_catastrophic < moves[least_bad].risk.p_catastrophic) {
            least_bad = i;
        }
    }
    decision.chosen_index = least_bad;
    decision.least_bad_used = true;
    return decision;
}

RiskCalibrationReport evaluate_risk_calibration(const std::vector<RiskLabeledSample>& samples,
                                                const RiskCalibrationModel& model,
                                                const RiskThresholdProfileSet& profiles,
                                                const RiskEvalContext& context) {
    require_non_empty(context.dataset_version, "risk dataset_version");
    validate_risk_threshold_profile(profiles.fallback);
    for (const auto& [key, profile] : profiles.overrides) {
        if (!is_valid_profile_key(key)) {
            throw std::invalid_argument("risk profile override key is invalid: " + key);
        }
        validate_risk_threshold_profile(profile);
    }
    require_unique_sample_ids(samples);

    // 教師品質の下限未満は捨てずに件数だけ残す
    std::vector<const RiskLabeledSample*> eligible;
    std::size_t excluded = 0;
    for (const RiskLabeledSample& sample : samples) {
        require_labeled_sample(sample);
        if (sample.teacher_level < context.min_teacher_level) {
            ++excluded;
        } else {
            eligible.push_back(&sample);
        }
    }
    if (eligible.empty()) {
        throw std::invalid_argument("risk holdout requires at least one sample at the minimum teacher level");
    }
    std::sort(eligible.begin(), eligible.end(),
              [](const RiskLabeledSample* l, const RiskLabeledSample* r) { return l->sample_id < r->sample_id; });

    std::vector<CalibrationEvalSample> cat_cal;
    std::vector<CalibrationEvalSample> cat_raw;
    std::vector<CalibrationEvalSample> safe_cal;
    std::vector<CalibrationEvalSample> safe_raw;
    RiskHardMetrics hard;
    for (const RiskLabeledSample* sample : eligible) {
        const RiskScoreRecord record =
            calibrate_risk_score(model, sample->raw, sample->board_size, sample->phase);
        // 壊滅的 target は「安全である」を正解にして、校正後・校正前の信頼度を作る
        cat_cal.push_back(to_eval_sample(*sample, 1.0 - record.calibrated.p_catastrophic, !sample->catastrophic));
        cat_raw.push_back(to_eval_sample(*sample, 1.0 - sample->raw.p_catastrophic, !sample->catastrophic));
        safe_cal.push_back(to_eval_sample(*sample, record.calibrated.p_safe_within_regret, sample->safe_within_regret));
        safe_raw.push_back(to_eval_sample(*sample, sample->raw.p_safe_within_regret, sample->safe_within_regret));

        // hard reject は校正後の壊滅的確率と、その盤面の profile・信頼ガードで判定する
        const RiskThresholdProfile& profile = select_risk_profile(profiles, sample->board_size, sample->phase);
        const bool trusted = sample->routing.final_routing_confidence >= profile.minimum_confidence;
        const bool rejected = trusted && record.calibrated.p_catastrophic >= profile.hard_reject_threshold;
        ++hard.count;
        if (sample->catastrophic) {
            ++hard.catastrophic_count;
        }
        if (rejected) {
            ++hard.hard_rejected_count;
        }
        if (rejected && sample->catastrophic) {
            ++hard.true_reject_count;
        }
        if (!rejected && sample->catastrophic) {
            ++hard.false_safe_count;
        }
        if (rejected && !sample->catastrophic) {
            ++hard.false_risk_count;
        }
    }
    hard.precision = safe_div(static_cast<double>(hard.true_reject_count),
                              static_cast<double>(hard.hard_rejected_count));
    hard.recall = safe_div(static_cast<double>(hard.true_reject_count), static_cast<double>(hard.catastrophic_count));
    hard.coverage = safe_div(static_cast<double>(hard.hard_rejected_count), static_cast<double>(hard.count));
    hard.false_safe_rate = safe_div(static_cast<double>(hard.false_safe_count), static_cast<double>(hard.count));
    hard.false_risk_rate = safe_div(static_cast<double>(hard.false_risk_count), static_cast<double>(hard.count));

    CalibrationEvalContext eval_context;
    eval_context.dataset_version = context.dataset_version;
    eval_context.min_teacher_level = context.min_teacher_level;
    eval_context.calibrator_version = model.model_version;
    RiskCalibrationReport report;
    report.model_id = model.model_id;
    report.model_version = model.model_version;
    report.method = risk_calibration_method_name(model.options.method);
    report.calibration_dataset_id = model.calibration_dataset_id;
    report.dataset_version = context.dataset_version;
    report.input_count = samples.size();
    report.excluded_low_teacher_count = excluded;

    eval_context.calibrator_id = model.model_id + ";target=catastrophic;scale=calibrated";
    report.catastrophic_calibrated = evaluate_calibration_holdout(cat_cal, CalibrationEvalOptions{}, eval_context);
    eval_context.calibrator_id = model.model_id + ";target=catastrophic;scale=raw";
    report.catastrophic_raw = evaluate_calibration_holdout(cat_raw, CalibrationEvalOptions{}, eval_context);
    eval_context.calibrator_id = model.model_id + ";target=safe_within_regret;scale=calibrated";
    report.safe_calibrated = evaluate_calibration_holdout(safe_cal, CalibrationEvalOptions{}, eval_context);
    eval_context.calibrator_id = model.model_id + ";target=safe_within_regret;scale=raw";
    report.safe_raw = evaluate_calibration_holdout(safe_raw, CalibrationEvalOptions{}, eval_context);
    report.hard = hard;
    return report;
}

std::vector<RiskMethodComparison> compare_risk_calibration_methods(
    const std::vector<RiskLabeledSample>& calibration_samples,
    const std::vector<RiskLabeledSample>& holdout_samples,
    const RiskCalibrationOptions& options,
    const RiskFitContext& fit_context,
    const RiskThresholdProfileSet& profiles,
    const RiskEvalContext& eval_context) {
    std::vector<RiskMethodComparison> rows;
    for (RiskCalibrationMethod method : {RiskCalibrationMethod::kPlatt, RiskCalibrationMethod::kTemperature,
                                         RiskCalibrationMethod::kIsotonic}) {
        // 同じ calibration・holdout・bucket 設定で、方式だけを変えて比べる
        RiskCalibrationOptions method_options = options;
        method_options.method = method;
        const RiskCalibrationModel model = fit_risk_calibration_model(calibration_samples, method_options, fit_context);
        const RiskCalibrationReport report = evaluate_risk_calibration(holdout_samples, model, profiles, eval_context);
        RiskMethodComparison row;
        row.method = risk_calibration_method_name(method);
        row.catastrophic_brier = report.catastrophic_calibrated.overall.brier;
        row.catastrophic_ece = report.catastrophic_calibrated.overall.ece;
        row.catastrophic_nll = report.catastrophic_calibrated.overall.nll;
        row.safe_brier = report.safe_calibrated.overall.brier;
        row.safe_ece = report.safe_calibrated.overall.ece;
        row.safe_nll = report.safe_calibrated.overall.nll;
        rows.push_back(row);
    }
    return rows;
}

std::string risk_calibration_model_to_json(const RiskCalibrationModel& model) {
    std::ostringstream out;
    out << "{\"format\":" << json_quote(kRiskCalibrationModelFormat)
        << ",\"model_id\":" << json_quote(model.model_id)
        << ",\"model_version\":" << json_quote(model.model_version)
        << ",\"calibration_dataset_id\":" << json_quote(model.calibration_dataset_id)
        << ",\"training_dataset_id\":" << json_quote(model.training_dataset_id)
        << ",\"options\":{\"method\":" << json_quote(risk_calibration_method_name(model.options.method))
        << ",\"use_buckets\":" << (model.options.use_buckets ? "true" : "false")
        << ",\"min_bucket_samples\":" << model.options.min_bucket_samples << "}";
    // target ごとに global と bucket を書く。bucket は map の順で決定的
    const auto write_book = [&](const char* name, const RiskCalibratorBook& book) {
        out << ",\"" << name << "\":{\"global\":";
        write_fitted_calibrator(out, book.global);
        out << ",\"buckets\":{";
        bool first = true;
        for (const auto& [key, calibrator] : book.buckets) {
            if (!first) {
                out << ',';
            }
            first = false;
            out << json_quote(key) << ':';
            write_fitted_calibrator(out, calibrator);
        }
        out << "}}";
    };
    write_book("catastrophic", model.catastrophic);
    write_book("safe_within_regret", model.safe_within_regret);
    out << '}';
    return out.str();
}

RiskCalibrationModel parse_risk_calibration_model(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    require_format(root, kRiskCalibrationModelFormat);
    RiskCalibrationModel model;
    model.model_id = string_field(root, "model_id");
    model.model_version = string_field(root, "model_version");
    model.calibration_dataset_id = string_field(root, "calibration_dataset_id");
    model.training_dataset_id = string_field(root, "training_dataset_id");
    const JsonValue& options = field(root, "options");
    model.options.method = parse_method_name(string_field(options, "method"));
    model.options.use_buckets = bool_field(options, "use_buckets");
    model.options.min_bucket_samples = count_field(options, "min_bucket_samples");

    const auto read_book = [&](const char* name) {
        const JsonValue& object = field(root, name);
        RiskCalibratorBook book;
        book.global = parse_fitted_calibrator(field(object, "global"));
        const JsonValue& buckets = field(object, "buckets");
        if (buckets.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("risk calibration buckets must be an object");
        }
        for (const auto& [key, value] : buckets.object) {
            if (key.find(';') == std::string::npos || !is_valid_profile_key(key)) {
                throw std::invalid_argument("risk calibration bucket key is invalid: " + key);
            }
            book.buckets.emplace(key, parse_fitted_calibrator(value));
        }
        return book;
    };
    model.catastrophic = read_book("catastrophic");
    model.safe_within_regret = read_book("safe_within_regret");
    return model;
}

std::string risk_threshold_profiles_to_json(const RiskThresholdProfileSet& profiles) {
    validate_risk_threshold_profile(profiles.fallback);
    std::ostringstream out;
    out << "{\"format\":" << json_quote(kRiskThresholdProfileFormat) << ",\"fallback\":";
    write_profile(out, profiles.fallback);
    out << ",\"overrides\":{";
    bool first = true;
    for (const auto& [key, profile] : profiles.overrides) {
        if (!is_valid_profile_key(key)) {
            throw std::invalid_argument("risk profile override key is invalid: " + key);
        }
        validate_risk_threshold_profile(profile);
        if (!first) {
            out << ',';
        }
        first = false;
        out << json_quote(key) << ':';
        write_profile(out, profile);
    }
    out << "}}";
    return out.str();
}

RiskThresholdProfileSet parse_risk_threshold_profiles(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    require_format(root, kRiskThresholdProfileFormat);
    RiskThresholdProfileSet profiles;
    profiles.fallback = parse_profile(field(root, "fallback"));
    const JsonValue& overrides = field(root, "overrides");
    if (overrides.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("risk profile overrides must be an object");
    }
    for (const auto& [key, value] : overrides.object) {
        if (!is_valid_profile_key(key)) {
            throw std::invalid_argument("risk profile override key is invalid: " + key);
        }
        profiles.overrides.emplace(key, parse_profile(value));
    }
    return profiles;
}

std::string risk_calibration_report_to_json(const RiskCalibrationReport& report) {
    std::ostringstream out;
    out << "{\"format\":" << json_quote(kRiskCalibrationReportFormat)
        << ",\"model_id\":" << json_quote(report.model_id)
        << ",\"model_version\":" << json_quote(report.model_version)
        << ",\"method\":" << json_quote(report.method)
        << ",\"calibration_dataset_id\":" << json_quote(report.calibration_dataset_id)
        << ",\"dataset_version\":" << json_quote(report.dataset_version)
        << ",\"input_count\":" << report.input_count
        << ",\"excluded_low_teacher_count\":" << report.excluded_low_teacher_count
        << ",\"hard\":";
    write_hard_metrics(out, report.hard);
    // 校正前後の reliability artifact は既存の calibration_eval の出力をそのまま埋め込む
    out << ",\"catastrophic_calibrated\":" << calibration_report_to_json(report.catastrophic_calibrated)
        << ",\"catastrophic_raw\":" << calibration_report_to_json(report.catastrophic_raw)
        << ",\"safe_calibrated\":" << calibration_report_to_json(report.safe_calibrated)
        << ",\"safe_raw\":" << calibration_report_to_json(report.safe_raw) << '}';
    return out.str();
}

}  // namespace kadoka::othello
