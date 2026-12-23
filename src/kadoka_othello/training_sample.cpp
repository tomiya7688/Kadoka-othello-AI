#include "kadoka_othello/training_sample.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {

namespace {

// policy の合計の許容誤差（教師側の正規化の丸め誤差を許す）
constexpr double kPolicySumTolerance = 1e-6;

/*
{
  "責務": { "require_finite": "値が有限であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す項目名" },
  "エラー": { "invalid_argument": "NaN または無限大の時" }
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("training sample: ") + name + " が有限ではありません");
    }
}

/*
{
  "責務": { "require_unit_interval": "値が有限で 0 以上 1 以下であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す項目名" },
  "エラー": { "invalid_argument": "有限でない、または 0 未満・1 超の時" }
}
*/
void require_unit_interval(double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string("training sample: ") + name + " は 0 以上 1 以下です");
    }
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
  "責務": { "player_name": "手番を JSON 用の固定文字列にする" },
  "引数": { "player": "変換する手番" },
  "戻り値": { "string_view": "black または white" }
}
*/
std::string_view player_name(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "target_source_name": "目標の出所を JSON 用の固定文字列にする" },
  "引数": { "source": "変換する出所" },
  "戻り値": { "string_view": "exact・search・terminal のいずれか" }
}
*/
std::string_view target_source_name(TargetSource source) noexcept {
    switch (source) {
        case TargetSource::Exact:
            return "exact";
        case TargetSource::Search:
            return "search";
        case TargetSource::Terminal:
            return "terminal";
    }
    return "exact";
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
        throw std::invalid_argument("training sample json: 項目が無いか型が違います: " + std::string(key));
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
        throw std::invalid_argument("training sample json: 数値ではありません: " + std::string(key));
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
        throw std::invalid_argument("training sample json: 非負の整数ではありません: " + std::string(key));
    }
    return static_cast<std::size_t>(value);
}

/*
{
  "責務": { "read_position": "[row, col] の形の着手の座標を読む" },
  "引数": { "value": "座標の JSON 値" },
  "戻り値": { "Position": "読んだ座標" },
  "エラー": { "invalid_argument": "形が違う・整数でない・負の時" }
}
*/
Position read_position(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("training sample json: 着手はオブジェクトです");
    }
    Position move{};
    move.row = read_size(value, "row");
    move.col = read_size(value, "col");
    return move;
}

/*
{
  "責務": { "parse_target_source": "出所の固定文字列を読む" },
  "引数": { "text": "exact・search・terminal のいずれか" },
  "戻り値": { "TargetSource": "読んだ出所" },
  "エラー": { "invalid_argument": "知らない文字列の時" }
}
*/
TargetSource parse_target_source(const std::string& text) {
    if (text == "exact") return TargetSource::Exact;
    if (text == "search") return TargetSource::Search;
    if (text == "terminal") return TargetSource::Terminal;
    throw std::invalid_argument("training sample json: 未知の target_source です: " + text);
}

/*
{
  "責務": { "parse_player": "手番の固定文字列を読む" },
  "引数": { "text": "black または white" },
  "戻り値": { "Player": "読んだ手番" },
  "エラー": { "invalid_argument": "知らない文字列の時" }
}
*/
Player parse_player(const std::string& text) {
    if (text == "black") return Player::Black;
    if (text == "white") return Player::White;
    throw std::invalid_argument("training sample json: 未知の side_to_move です: " + text);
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
    throw std::invalid_argument("training sample json: 未知の teacher_quality です: " + text);
}

}  // namespace

bool is_supported_sample_board_size(std::size_t board_size) noexcept {
    return std::find(std::begin(kTrainingSampleBoardSizes), std::end(kTrainingSampleBoardSizes), board_size) !=
           std::end(kTrainingSampleBoardSizes);
}

TargetSource target_source_for_quality(TeacherQuality quality) noexcept {
    switch (quality) {
        case TeacherQuality::T0Exact:
            return TargetSource::Exact;
        case TeacherQuality::T4OutcomeOnly:
            return TargetSource::Terminal;
        case TeacherQuality::T1StrongDeterministic:
        case TeacherQuality::T2StrongEnsemble:
        case TeacherQuality::T3SingleEngine:
            return TargetSource::Search;
    }
    return TargetSource::Search;
}

void validate_training_sample(const TrainingSample& sample) {
    // 書式版・盤面・手番
    if (sample.schema_version != kTrainingSampleVersion) {
        throw std::invalid_argument("training sample: 未知の schema_version です");
    }
    if (sample.label_id.empty()) {
        throw std::invalid_argument("training sample: label_id が空です");
    }
    if (!is_supported_sample_board_size(sample.board_size)) {
        throw std::invalid_argument("training sample: board_size は 6・8・10 のいずれかです");
    }

    // 出所と品質の対応（exact は T0、terminal は T4 のみ）
    if (target_source_for_quality(sample.teacher_quality) != sample.target_source) {
        throw std::invalid_argument("training sample: target_source と teacher_quality が対応しません");
    }

    // policy: 盤内・重複なし・確率は 0 以上 1 以下・合計は 1
    if (!sample.policy.empty()) {
        std::set<std::pair<std::size_t, std::size_t>> seen;
        double sum = 0.0;
        for (const TrainingPolicyEntry& entry : sample.policy) {
            if (!position_in_board(entry.move, sample.board_size)) {
                throw std::invalid_argument("training sample: policy の着手が盤面の外です");
            }
            if (!seen.insert({entry.move.row, entry.move.col}).second) {
                throw std::invalid_argument("training sample: policy の着手が重複しています");
            }
            require_unit_interval(entry.probability, "policy の確率");
            sum += entry.probability;
        }
        if (std::fabs(sum - 1.0) > kPolicySumTolerance) {
            throw std::invalid_argument("training sample: policy の合計は 1 である必要があります");
        }
    }

    // value: 有るなら -1 以上 1 以下
    if (sample.value) {
        require_finite(*sample.value, "value");
        if (*sample.value < -1.0 || *sample.value > 1.0) {
            throw std::invalid_argument("training sample: value は -1 以上 1 以下です");
        }
    }

    // 重みと確からしさ
    require_unit_interval(sample.confidence, "confidence");
    require_finite(sample.sample_weight, "sample_weight");
    if (sample.sample_weight < 0.0) {
        throw std::invalid_argument("training sample: sample_weight は 0 以上です");
    }

    // terminal: 対局結果だけの教師。policy を持たず、value と石数差が符号まで一致する
    if (sample.target_source == TargetSource::Terminal) {
        if (!sample.policy.empty()) {
            throw std::invalid_argument("training sample: terminal は policy を持てません");
        }
        if (!sample.value || !sample.final_disc_difference) {
            throw std::invalid_argument("training sample: terminal は value と final_disc_difference が必要です");
        }
        const int diff = *sample.final_disc_difference;
        const double value = *sample.value;
        const bool consistent = (diff > 0 && value > 0.0) || (diff < 0 && value < 0.0) ||
                                (diff == 0 && value == 0.0);
        if (!consistent) {
            throw std::invalid_argument("training sample: terminal の value と石数差の符号が一致しません");
        }
    }
}

TrainingSample training_sample_from_teacher_label(
    const TeacherLabel& label,
    Player side_to_move,
    std::optional<double> value,
    double confidence,
    double sample_weight) {
    if (!is_supported_sample_board_size(label.board_size)) {
        throw std::invalid_argument("training sample: ラベルの board_size は 6・8・10 のいずれかです");
    }

    TrainingSample sample;
    sample.label_id = label.label_id;
    sample.game_id = label.game_id;
    sample.ply = label.ply;
    sample.board_size = label.board_size;
    sample.side_to_move = side_to_move;
    sample.teacher_quality = label.quality;
    sample.target_source = target_source_for_quality(label.quality);
    // policy は policy_target を持つ候補だけから作る（無ければ空）
    for (const TeacherLabelCandidate& candidate : label.candidates) {
        if (candidate.policy_target) {
            sample.policy.push_back(TrainingPolicyEntry{candidate.move, *candidate.policy_target});
        }
    }
    sample.value = value;
    sample.final_disc_difference = label.final_disc_difference;
    sample.confidence = confidence;
    sample.sample_weight = sample_weight;

    validate_training_sample(sample);
    return sample;
}

std::string training_sample_to_json(const TrainingSample& sample) {
    validate_training_sample(sample);

    std::ostringstream out;
    out << "{\"format\":\"" << kTrainingSampleFormat << "\""
        << ",\"schema_version\":" << sample.schema_version
        << ",\"label_id\":\"" << json_escape_string(sample.label_id) << "\""
        << ",\"game_id\":\"" << json_escape_string(sample.game_id) << "\""
        << ",\"ply\":" << sample.ply
        << ",\"board_size\":" << sample.board_size
        << ",\"side_to_move\":\"" << player_name(sample.side_to_move) << "\""
        << ",\"target_source\":\"" << target_source_name(sample.target_source) << "\""
        << ",\"teacher_quality\":\"" << teacher_quality_name(sample.teacher_quality) << "\""
        << ",\"policy\":[";
    for (std::size_t i = 0; i < sample.policy.size(); ++i) {
        if (i > 0) out << ",";
        out << "{\"row\":" << sample.policy[i].move.row << ",\"col\":" << sample.policy[i].move.col
            << ",\"probability\":";
        write_double(out, sample.policy[i].probability);
        out << "}";
    }
    out << "],\"value\":";
    write_optional_double(out, sample.value);
    out << ",\"final_disc_difference\":";
    if (sample.final_disc_difference) {
        out << *sample.final_disc_difference;
    } else {
        out << "null";
    }
    out << ",\"confidence\":";
    write_double(out, sample.confidence);
    out << ",\"sample_weight\":";
    write_double(out, sample.sample_weight);
    out << "}";
    return out.str();
}

TrainingSample training_sample_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("training sample json: ルートはオブジェクトです");
    }
    if (read_field(root, "format", JsonValue::Kind::String).string != kTrainingSampleFormat) {
        throw std::invalid_argument("training sample json: format が違います");
    }

    TrainingSample sample;
    const double version = read_field(root, "schema_version", JsonValue::Kind::Number).number;
    if (version != static_cast<double>(kTrainingSampleVersion)) {
        throw std::invalid_argument("training sample json: 未知の schema_version です");
    }
    sample.schema_version = kTrainingSampleVersion;
    sample.label_id = read_field(root, "label_id", JsonValue::Kind::String).string;
    sample.game_id = read_field(root, "game_id", JsonValue::Kind::String).string;
    sample.ply = read_size(root, "ply");
    sample.board_size = read_size(root, "board_size");
    sample.side_to_move =
        parse_player(read_field(root, "side_to_move", JsonValue::Kind::String).string);
    sample.target_source =
        parse_target_source(read_field(root, "target_source", JsonValue::Kind::String).string);
    sample.teacher_quality =
        parse_teacher_quality(read_field(root, "teacher_quality", JsonValue::Kind::String).string);

    for (const JsonValue& item : read_field(root, "policy", JsonValue::Kind::Array).array) {
        if (item.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("training sample json: policy の要素はオブジェクトです");
        }
        TrainingPolicyEntry entry;
        entry.move = read_position(item);
        const JsonValue* prob = item.find("probability");
        if (prob == nullptr || prob->kind != JsonValue::Kind::Number) {
            throw std::invalid_argument("training sample json: probability が数値ではありません");
        }
        entry.probability = prob->number;
        sample.policy.push_back(entry);
    }

    sample.value = read_optional_number(root, "value");
    const std::optional<double> diff = read_optional_number(root, "final_disc_difference");
    if (diff) {
        if (!std::isfinite(*diff) || std::floor(*diff) != *diff) {
            throw std::invalid_argument("training sample json: final_disc_difference は整数です");
        }
        sample.final_disc_difference = static_cast<int>(*diff);
    }
    sample.confidence = read_field(root, "confidence", JsonValue::Kind::Number).number;
    sample.sample_weight = read_field(root, "sample_weight", JsonValue::Kind::Number).number;

    validate_training_sample(sample);
    return sample;
}

}  // namespace kadoka::othello
