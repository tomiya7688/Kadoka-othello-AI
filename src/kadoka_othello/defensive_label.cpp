#include "kadoka_othello/defensive_label.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/training_sample.hpp"

namespace kadoka::othello {

namespace {

// 既定の閾値の表（盤面サイズごと）。暫定の目安で、単位は教師の評価値と同じ
constexpr DefensiveLabelThresholds kDefaultThresholds[] = {
    {6, 2.0, 8.0},
    {8, 4.0, 16.0},
    {10, 6.0, 24.0},
};

// 浮動小数の比較の許容誤差（再計算した値との照合用）
constexpr double kDerivedTolerance = 1e-12;

/*
{
  "責務": { "clamp_unit": "値を 0 以上 1 以下に収める（NaN は呼び出し前に除く）" },
  "引数": { "value": "収める値" },
  "戻り値": { "double": "0 以上 1 以下の値" }
}
*/
double clamp_unit(double value) noexcept {
    return std::clamp(value, 0.0, 1.0);
}

/*
{
  "責務": { "normal_cdf": "標準正規分布の累積分布関数を返す" },
  "引数": { "z": "標準化した値" },
  "戻り値": { "double": "z 以下である確率（0〜1）" }
}
*/
double normal_cdf(double z) noexcept {
    return 0.5 * std::erfc(-z / std::sqrt(2.0));
}

/*
{
  "責務": { "exceeds_probability": "真の regret が閾値以上である確率を求める。分散が無い・0 なら 0/1 の判定と同じ" },
  "処理": [
    "分散が正なら、平均（eval_drop）が閾値を超える確率を正規分布で求める",
    "分散が無い・0 なら、平均が閾値以上かどうかの 0/1 を返す"
  ],
  "引数": { "eval_drop": "候補の regret の平均", "stddev": "評価の標準偏差（無ければ空）", "threshold": "判定の閾値" },
  "戻り値": { "double": "閾値以上である確率（0〜1）" }
}
*/
double exceeds_probability(double eval_drop, std::optional<double> stddev, double threshold) noexcept {
    if (stddev && *stddev > 0.0) {
        return clamp_unit(normal_cdf((eval_drop - threshold) / *stddev));
    }
    return eval_drop >= threshold ? 1.0 : 0.0;
}

/*
{
  "責務": { "position_in_board": "着手の座標が盤面の内側かを判定する" },
  "引数": { "move": "判定する座標", "board_size": "盤面の一辺" },
  "戻り値": { "bool": "盤内なら真" }
}
*/
bool position_in_board(Position move, std::size_t board_size) noexcept {
    return move.row < board_size && move.col < board_size;
}

/*
{
  "責務": { "base_confidence": "教師の品質ごとの信頼度の基準値を返す" },
  "引数": { "quality": "元の教師の品質" },
  "戻り値": { "double": "T0〜T3 の基準値。T4 は 0" }
}
*/
double base_confidence(TeacherQuality quality) noexcept {
    switch (quality) {
        case TeacherQuality::T0Exact:
            return kDefensiveConfidenceT0;
        case TeacherQuality::T1StrongDeterministic:
            return kDefensiveConfidenceT1;
        case TeacherQuality::T2StrongEnsemble:
            return kDefensiveConfidenceT2;
        case TeacherQuality::T3SingleEngine:
            return kDefensiveConfidenceT3;
        case TeacherQuality::T4OutcomeOnly:
            return 0.0;
    }
    return 0.0;
}

/*
{
  "責務": { "write_double": "有限な数値を、読み直しても同じ値になる 17 桁で書く" },
  "引数": { "out": "書き出し先", "value": "書く値（有限であること）" }
}
*/
void write_double(std::ostringstream& out, double value) {
    out << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
}

/*
{
  "責務": { "write_optional_double": "値が有れば数値、無ければ null を書く" },
  "引数": { "out": "書き出し先", "value": "書く値" }
}
*/
void write_optional_double(std::ostringstream& out, const std::optional<double>& value) {
    if (value) {
        write_double(out, *value);
    } else {
        out << "null";
    }
}

/*
{
  "責務": { "read_field": "オブジェクトの必須の項目を、指定の型で読む" },
  "引数": { "object": "読む対象のオブジェクト", "key": "項目名", "kind": "期待する型" },
  "戻り値": { "JsonValue": "項目の値への参照" },
  "エラー": { "invalid_argument": "項目が無い、または型が違う時" }
}
*/
const JsonValue& read_field(const JsonValue& object, std::string_view key, JsonValue::Kind kind) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind != kind) {
        throw std::invalid_argument("defensive label json: 項目が無いか型が違います: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "read_optional_number": "数値の項目を読む。無い・null の時は空を返す" },
  "引数": { "object": "読む対象のオブジェクト", "key": "項目名" },
  "戻り値": { "optional<double>": "読んだ数値。無い・null なら空" },
  "エラー": { "invalid_argument": "数値でない（null 以外の型）時" }
}
*/
std::optional<double> read_optional_number(const JsonValue& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind == JsonValue::Kind::Null) return std::nullopt;
    if (value->kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("defensive label json: 数値ではありません: " + std::string(key));
    }
    return value->number;
}

/*
{
  "責務": { "read_size": "非負の整数の項目を読む（小数・負数は拒否）" },
  "引数": { "object": "読む対象のオブジェクト", "key": "項目名" },
  "戻り値": { "size_t": "読んだ整数" },
  "エラー": { "invalid_argument": "整数でない・負の時" }
}
*/
std::size_t read_size(const JsonValue& object, std::string_view key) {
    const double value = read_field(object, key, JsonValue::Kind::Number).number;
    if (!std::isfinite(value) || value < 0.0 || std::floor(value) != value) {
        throw std::invalid_argument("defensive label json: 非負の整数ではありません: " + std::string(key));
    }
    return static_cast<std::size_t>(value);
}

/*
{
  "責務": { "parse_label_source": "出所の固定文字列を読む" },
  "引数": { "text": "exact・strong_search・multi_engine・single_engine のいずれか" },
  "戻り値": { "DefensiveLabelSource": "読んだ出所" },
  "エラー": { "invalid_argument": "知らない文字列の時" }
}
*/
DefensiveLabelSource parse_label_source(const std::string& text) {
    if (text == "exact") return DefensiveLabelSource::Exact;
    if (text == "strong_search") return DefensiveLabelSource::StrongSearch;
    if (text == "multi_engine") return DefensiveLabelSource::MultiEngine;
    if (text == "single_engine") return DefensiveLabelSource::SingleEngine;
    throw std::invalid_argument("defensive label json: 未知の label_source です: " + text);
}

/*
{
  "責務": { "parse_teacher_quality": "教師品質の固定文字列（teacher_quality_name の出力）を読む" },
  "引数": { "text": "T0_exact などの品質名" },
  "戻り値": { "TeacherQuality": "読んだ品質" },
  "エラー": { "invalid_argument": "知らない品質名の時" }
}
*/
TeacherQuality parse_teacher_quality(const std::string& text) {
    const TeacherQuality qualities[] = {
        TeacherQuality::T0Exact,
        TeacherQuality::T1StrongDeterministic,
        TeacherQuality::T2StrongEnsemble,
        TeacherQuality::T3SingleEngine,
        TeacherQuality::T4OutcomeOnly,
    };
    for (const TeacherQuality quality : qualities) {
        if (teacher_quality_name(quality) == text) return quality;
    }
    throw std::invalid_argument("defensive label json: 未知の teacher_quality です: " + text);
}

}  // namespace

DefensiveLabelThresholds defensive_label_thresholds(std::size_t board_size) {
    for (const DefensiveLabelThresholds& entry : kDefaultThresholds) {
        if (entry.board_size == board_size) return entry;
    }
    throw std::invalid_argument("defensive label: board_size は 6・8・10 のいずれかです");
}

DefensiveLabelSource defensive_label_source_for_quality(TeacherQuality quality) {
    switch (quality) {
        case TeacherQuality::T0Exact:
            return DefensiveLabelSource::Exact;
        case TeacherQuality::T1StrongDeterministic:
            return DefensiveLabelSource::StrongSearch;
        case TeacherQuality::T2StrongEnsemble:
            return DefensiveLabelSource::MultiEngine;
        case TeacherQuality::T3SingleEngine:
            return DefensiveLabelSource::SingleEngine;
        case TeacherQuality::T4OutcomeOnly:
            break;
    }
    throw std::invalid_argument("defensive label: T4（候補なし）からは防御型ラベルを作りません");
}

std::string_view defensive_label_source_name(DefensiveLabelSource source) noexcept {
    switch (source) {
        case DefensiveLabelSource::Exact:
            return "exact";
        case DefensiveLabelSource::StrongSearch:
            return "strong_search";
        case DefensiveLabelSource::MultiEngine:
            return "multi_engine";
        case DefensiveLabelSource::SingleEngine:
            return "single_engine";
    }
    return "exact";
}

DefensiveLabelBuild build_defensive_label_rows(const TeacherLabel& label) {
    const DefensiveLabelThresholds thresholds = defensive_label_thresholds(label.board_size);
    if (label.quality == TeacherQuality::T4OutcomeOnly) {
        throw std::invalid_argument("defensive label: T4 のラベルからは防御型ラベルを作りません");
    }
    // exact は T0 の時だけ真でなければならない（完全読みの provenance を取り違えない）
    if ((label.quality == TeacherQuality::T0Exact) != label.exact) {
        throw std::invalid_argument("defensive label: exact と teacher_quality が対応しません");
    }

    DefensiveLabelBuild build;
    const DefensiveLabelSource source = defensive_label_source_for_quality(label.quality);
    for (const TeacherLabelCandidate& candidate : label.candidates) {
        if (!candidate.regret || !std::isfinite(*candidate.regret)) {
            ++build.skipped_without_regret;
            continue;
        }
        // 負の regret（評価の丸め誤差）は 0 とみなす
        const double eval_drop = std::max(0.0, *candidate.regret);

        DefensiveLabelRow row;
        row.label_id = label.label_id;
        row.game_id = label.game_id;
        row.ply = label.ply;
        row.board_size = label.board_size;
        row.move = candidate.move;
        row.teacher_quality = label.quality;
        row.label_source = source;
        row.exact = label.exact;
        row.engine_count = candidate.engine_count;
        row.eval_drop = eval_drop;
        // 分散は2件以上の評価がある時だけ有効（有限・非負のものだけ使う）
        if (candidate.value_stddev && std::isfinite(*candidate.value_stddev) && *candidate.value_stddev >= 0.0 &&
            candidate.engine_count >= 2) {
            row.value_stddev = *candidate.value_stddev;
        }
        row.risk_threshold = thresholds.risk;
        row.collapse_threshold = thresholds.collapse;
        row.badness = clamp_unit(eval_drop / thresholds.collapse);
        row.risk = eval_drop >= thresholds.risk;
        row.collapse = eval_drop >= thresholds.collapse;
        row.risk_probability = exceeds_probability(eval_drop, row.value_stddev, thresholds.risk);
        row.collapse_probability = exceeds_probability(eval_drop, row.value_stddev, thresholds.collapse);

        // 信頼度は品質の基準値を、分散の大きさで割り引く（分散が無ければ基準値そのもの）
        double confidence = base_confidence(label.quality);
        if (row.value_stddev) {
            confidence /= 1.0 + *row.value_stddev / thresholds.risk;
        }
        row.confidence = clamp_unit(confidence);

        validate_defensive_label_row(row);
        build.rows.push_back(row);
    }
    return build;
}

void validate_defensive_label_row(const DefensiveLabelRow& row) {
    // 書式版・識別子・盤面・座標
    if (row.schema_version != kDefensiveLabelVersion) {
        throw std::invalid_argument("defensive label: 未知の schema_version です");
    }
    if (row.label_id.empty()) {
        throw std::invalid_argument("defensive label: label_id が空です");
    }
    if (!is_supported_sample_board_size(row.board_size)) {
        throw std::invalid_argument("defensive label: board_size は 6・8・10 のいずれかです");
    }
    if (!position_in_board(row.move, row.board_size)) {
        throw std::invalid_argument("defensive label: 着手が盤面の外です");
    }
    if (row.criterion != kDefensiveLabelCriterion) {
        throw std::invalid_argument("defensive label: 未知の criterion です");
    }

    // provenance: 品質と出所・exact・エンジン数の対応
    if (row.teacher_quality == TeacherQuality::T4OutcomeOnly) {
        throw std::invalid_argument("defensive label: T4 の行は作りません");
    }
    if (row.label_source != defensive_label_source_for_quality(row.teacher_quality)) {
        throw std::invalid_argument("defensive label: label_source と teacher_quality が対応しません");
    }
    if (row.exact != (row.teacher_quality == TeacherQuality::T0Exact)) {
        throw std::invalid_argument("defensive label: exact は T0 の時だけ真です");
    }
    if (row.label_source == DefensiveLabelSource::MultiEngine && row.engine_count < 1) {
        throw std::invalid_argument("defensive label: multi_engine は評価が1件以上必要です");
    }
    if (row.label_source == DefensiveLabelSource::SingleEngine && row.engine_count > 1) {
        throw std::invalid_argument("defensive label: single_engine の評価は1件です");
    }

    // 閾値: 盤面サイズの既定値と一致し、risk は collapse 以下
    const DefensiveLabelThresholds expected = defensive_label_thresholds(row.board_size);
    if (row.risk_threshold != expected.risk || row.collapse_threshold != expected.collapse) {
        throw std::invalid_argument("defensive label: 閾値が盤面サイズの既定値と一致しません");
    }
    if (row.risk_threshold > row.collapse_threshold) {
        throw std::invalid_argument("defensive label: risk の閾値は collapse の閾値以下です");
    }

    // 値の範囲（有限性・非負・0〜1）
    if (!std::isfinite(row.eval_drop) || row.eval_drop < 0.0) {
        throw std::invalid_argument("defensive label: eval_drop は 0 以上の有限値です");
    }
    if (row.value_stddev) {
        if (!std::isfinite(*row.value_stddev) || *row.value_stddev < 0.0) {
            throw std::invalid_argument("defensive label: value_stddev は 0 以上の有限値です");
        }
        if (row.engine_count < 2) {
            throw std::invalid_argument("defensive label: value_stddev は評価が2件以上の時だけ持てます");
        }
    }
    const double unit_values[] = {row.badness, row.risk_probability, row.collapse_probability, row.confidence};
    for (const double value : unit_values) {
        if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
            throw std::invalid_argument("defensive label: badness・確率・confidence は 0 以上 1 以下です");
        }
    }

    // 判定の整合: 0/1 の判定は閾値の比較と一致する
    if (row.risk != (row.eval_drop >= row.risk_threshold)) {
        throw std::invalid_argument("defensive label: risk が eval_drop と閾値の比較と一致しません");
    }
    if (row.collapse != (row.eval_drop >= row.collapse_threshold)) {
        throw std::invalid_argument("defensive label: collapse が eval_drop と閾値の比較と一致しません");
    }
    const double expected_badness = clamp_unit(row.eval_drop / row.collapse_threshold);
    if (std::fabs(row.badness - expected_badness) > kDerivedTolerance) {
        throw std::invalid_argument("defensive label: badness が eval_drop と collapse の閾値から一致しません");
    }
}

std::string defensive_label_row_to_json(const DefensiveLabelRow& row) {
    validate_defensive_label_row(row);
    std::ostringstream out;
    out << "{\"format\":\"" << kDefensiveLabelFormat << "\""
        << ",\"schema_version\":" << row.schema_version
        << ",\"label_id\":\"" << json_escape_string(row.label_id) << "\""
        << ",\"game_id\":\"" << json_escape_string(row.game_id) << "\""
        << ",\"ply\":" << row.ply
        << ",\"board_size\":" << row.board_size
        << ",\"move\":{\"row\":" << row.move.row << ",\"col\":" << row.move.col << "}"
        << ",\"teacher_quality\":\"" << teacher_quality_name(row.teacher_quality) << "\""
        << ",\"label_source\":\"" << defensive_label_source_name(row.label_source) << "\""
        << ",\"exact\":" << (row.exact ? "true" : "false")
        << ",\"engine_count\":" << row.engine_count
        << ",\"criterion\":\"" << json_escape_string(row.criterion) << "\""
        << ",\"eval_drop\":";
    write_double(out, row.eval_drop);
    out << ",\"value_stddev\":";
    write_optional_double(out, row.value_stddev);
    out << ",\"risk_threshold\":";
    write_double(out, row.risk_threshold);
    out << ",\"collapse_threshold\":";
    write_double(out, row.collapse_threshold);
    out << ",\"badness\":";
    write_double(out, row.badness);
    out << ",\"risk\":" << (row.risk ? "true" : "false");
    out << ",\"risk_probability\":";
    write_double(out, row.risk_probability);
    out << ",\"collapse\":" << (row.collapse ? "true" : "false");
    out << ",\"collapse_probability\":";
    write_double(out, row.collapse_probability);
    out << ",\"confidence\":";
    write_double(out, row.confidence);
    out << "}";
    return out.str();
}

DefensiveLabelRow defensive_label_row_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("defensive label json: ルートはオブジェクトです");
    }
    if (read_field(root, "format", JsonValue::Kind::String).string != kDefensiveLabelFormat) {
        throw std::invalid_argument("defensive label json: format が違います");
    }
    const double version = read_field(root, "schema_version", JsonValue::Kind::Number).number;
    if (version != static_cast<double>(kDefensiveLabelVersion)) {
        throw std::invalid_argument("defensive label json: 未知の schema_version です");
    }

    DefensiveLabelRow row;
    row.schema_version = kDefensiveLabelVersion;
    row.label_id = read_field(root, "label_id", JsonValue::Kind::String).string;
    row.game_id = read_field(root, "game_id", JsonValue::Kind::String).string;
    row.ply = read_size(root, "ply");
    row.board_size = read_size(root, "board_size");
    const JsonValue& move = read_field(root, "move", JsonValue::Kind::Object);
    row.move.row = read_size(move, "row");
    row.move.col = read_size(move, "col");
    row.teacher_quality =
        parse_teacher_quality(read_field(root, "teacher_quality", JsonValue::Kind::String).string);
    row.label_source =
        parse_label_source(read_field(root, "label_source", JsonValue::Kind::String).string);
    row.exact = read_field(root, "exact", JsonValue::Kind::Bool).boolean;
    row.engine_count = read_size(root, "engine_count");
    row.criterion = read_field(root, "criterion", JsonValue::Kind::String).string;
    row.eval_drop = read_field(root, "eval_drop", JsonValue::Kind::Number).number;
    row.value_stddev = read_optional_number(root, "value_stddev");
    row.risk_threshold = read_field(root, "risk_threshold", JsonValue::Kind::Number).number;
    row.collapse_threshold = read_field(root, "collapse_threshold", JsonValue::Kind::Number).number;
    row.badness = read_field(root, "badness", JsonValue::Kind::Number).number;
    row.risk = read_field(root, "risk", JsonValue::Kind::Bool).boolean;
    row.risk_probability = read_field(root, "risk_probability", JsonValue::Kind::Number).number;
    row.collapse = read_field(root, "collapse", JsonValue::Kind::Bool).boolean;
    row.collapse_probability = read_field(root, "collapse_probability", JsonValue::Kind::Number).number;
    row.confidence = read_field(root, "confidence", JsonValue::Kind::Number).number;

    validate_defensive_label_row(row);
    return row;
}

}  // namespace kadoka::othello
