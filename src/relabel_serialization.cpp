#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/json_escape.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <charconv>
#include <iomanip>
#include <map>
#include <limits>
#include <optional>
#include <ostream>
#include <set>
#include <sstream>
#include <system_error>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>

#include "kadoka_othello/engine_pool.hpp"
#include "kadoka_othello/exact_handoff.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/hard_negative.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/relabel_checkpoint_file.hpp"
#include "kadoka_othello/relabel_planner.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/teacher_label.hpp"

#include "kadoka_othello/relabel_internal.hpp"

namespace kadoka::othello {
namespace relabel_internal {

const char* player_name(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

void write_position_or_null(
    std::ostringstream& out,
    const std::optional<Position>& move) {
    if (!move) {
        out << "null";
        return;
    }
    out << "{\"row\":" << move->row
        << ",\"col\":" << move->col << '}';
}

/*
{
  "責務": { "exact_score": "完全読みの石差を ScoreValue にする（DiscDifference・Exact・側番視点）" },
  "引数": { "disc_difference": "側番視点の最終石差" },
  "戻り値": { "ScoreValue": "石差を表す確定スコア" },
  "補足": ["scale_id は relabel の完全読み値を示す固定識別子"]
}
*/
ScoreValue exact_score(double disc_difference) {
    ScoreValue score;
    score.value = disc_difference;
    score.semantic = ScoreSemantic::DiscDifference;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Exact;
    score.scale_id = "relabel.exact_disc_difference.v1";
    return score;
}

/*
{
  "責務": { "engine_score": "engine 候補の値を ScoreValue にする" },
  "処理": [
    "候補の value と、AICandidate に記録された意味・視点をそのまま使う",
    "確かさは推定（Estimated）とする"
  ],
  "引数": { "candidate": "engine が返した候補" },
  "戻り値": { "ScoreValue": "engine 由来の推定スコア" }
}
*/
ScoreValue engine_score(const AICandidate& candidate) {
    ScoreValue score;
    score.value = candidate.value;
    score.semantic = candidate.value_semantic;
    score.perspective = candidate.value_perspective;
    score.certainty = ScoreCertainty::Estimated;
    score.scale_id = "relabel.engine_value.v1";
    return score;
}

/*
{
  "責務": { "score_number": "任意の ScoreValue から数値部分だけを取り出す" },
  "引数": { "score": "取り出し元。空の場合もある" },
  "戻り値": { "optional<double>": "値があれば数値、無ければ空" }
}
*/
std::optional<double> score_number(const std::optional<ScoreValue>& score) {
    if (score) return score->value;
    return std::nullopt;
}

/*
{
  "責務": { "write_optional_double": "任意の数値を JSON へ書き出す" },
  "引数": { "out": "出力先", "value": "書き出す値" }
}
*/
void write_optional_double(
    std::ostringstream& out,
    const std::optional<double>& value) {
    if (value) out << std::setprecision(17) << *value;
    else out << "null";
}

/*
{
  "責務": { "write_optional_score": "任意の ScoreValue を v2 の JSON オブジェクト（値・意味・視点・確かさ・scale_id）へ書き出す（#206）" },
  "引数": { "out": "出力先", "score": "書き出す値" }
}
*/
void write_optional_score(
    std::ostringstream& out,
    const std::optional<ScoreValue>& score) {
    // 値は意味・視点・確かさ・scale と一緒に書く（v2。#206）。無い時は null
    if (!score) {
        out << "null";
        return;
    }
    out << "{\"value\":";
    write_optional_double(out, std::optional<double>(score->value));
    out << ",\"semantic\":\"" << to_string(score->semantic) << "\"";
    out << ",\"perspective\":\"" << to_string(score->perspective) << "\"";
    out << ",\"certainty\":\"" << to_string(score->certainty) << "\"";
    out << ",\"scale_id\":\"" << json_escape_string(score->scale_id) << "\"}";
}

void write_optional_u64(
    std::ostringstream& out,
    const std::optional<std::uint64_t>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_optional_size(
    std::ostringstream& out,
    const std::optional<std::size_t>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_metrics(
    std::ostringstream& out,
    const AIMoveMetrics& metrics) {
    out << "{\"nodes\":";
    write_optional_u64(out, metrics.nodes);
    out << ",\"simulations\":";
    write_optional_u64(out, metrics.simulations);
    out << ",\"depth\":";
    write_optional_size(out, metrics.depth);
    out << ",\"search_effort\":";
    write_optional_double(out, metrics.search_effort);
    out << ",\"elapsed_ms\":";
    write_optional_double(out, metrics.elapsed_ms);
    out << '}';
}


// checkpoint に保存する work item の結果（engine・exact）の JSON 化と読み戻し（#209 の根本対応）。
// 記録の JSON（relabel_record_to_json）とは別の形式で、スコアの意味・視点・確かさまで読み戻せるようにする
/*
{
  "責務": { "checkpoint_number": "有限な数値を、読み戻すと同じ値になる文字列にする" },
  "引数": { "value": "書く数値" },
  "戻り値": { "string": "17 桁の有効数字で書いた数値" },
  "エラー": { "std::runtime_error": "NaN や無限大の時（JSON に書けず、結果を失うため）" },
  "副作用": "なし"
}
*/
std::string checkpoint_number(double value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("checkpoint に書けない非有限の数値があります");
    }
    std::ostringstream out;
    out << std::setprecision(17) << value;
    return out.str();
}

/*
{
  "責務": { "checkpoint_u64": "64 bit 整数を精度を失わない10進数の文字列にする" },
  "引数": { "value": "書く整数" },
  "戻り値": { "string": "引用符で囲んだ10進数" },
  "副作用": "なし"
}
*/
std::string checkpoint_u64(std::uint64_t value) {
    return "\"" + std::to_string(value) + "\"";
}

/*
{
  "責務": { "checkpoint_bool": "真偽値を JSON の true・false にする" },
  "引数": { "value": "書く真偽値" },
  "戻り値": { "string": "true または false" },
  "副作用": "なし"
}
*/
std::string checkpoint_bool(bool value) {
    return value ? "true" : "false";
}

/*
{
  "責務": { "checkpoint_optional": "任意の値を、あれば render で書き、無ければ null にする" },
  "引数": {
    "value": "書く任意の値",
    "render": "値を JSON にする関数"
  },
  "戻り値": { "string": "JSON の値（null を含む）" },
  "副作用": "なし"
}
*/
template <typename T, typename Render>
std::string checkpoint_optional(const std::optional<T>& value, Render render) {
    return value ? render(*value) : std::string("null");
}

/*
{
  "責務": { "checkpoint_position": "盤上の位置を {row, col} の JSON にする" },
  "引数": { "position": "書く位置" },
  "戻り値": { "string": "JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string checkpoint_position(const Position& position) {
    return "{\"row\":" + std::to_string(position.row) +
        ",\"col\":" + std::to_string(position.col) + "}";
}

/*
{
  "責務": { "checkpoint_score": "ScoreValue を値・意味・視点・確かさ・尺度 ID の JSON にする" },
  "引数": { "score": "書くスコア" },
  "戻り値": { "string": "JSON オブジェクト" },
  "副作用": "なし"
}
*/
std::string checkpoint_score(const ScoreValue& score) {
    return "{\"value\":" + checkpoint_number(score.value) +
        ",\"semantic\":" + json_quote(to_string(score.semantic)) +
        ",\"perspective\":" + json_quote(to_string(score.perspective)) +
        ",\"certainty\":" + json_quote(to_string(score.certainty)) +
        ",\"scale_id\":" + json_quote(score.scale_id) + "}";
}

/*
{
  "責務": { "checkpoint_candidates": "候補評価の並びを JSON の配列にする（順序を保つ）" },
  "引数": { "candidates": "書く候補の並び" },
  "戻り値": { "string": "JSON 配列" },
  "副作用": "なし"
}
*/
std::string checkpoint_candidates(
    const std::vector<RelabelCandidateEvaluation>& candidates) {
    std::string json = "[";
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (i != 0) json += ",";
        const RelabelCandidateEvaluation& candidate = candidates[i];
        json += "{\"move\":" + checkpoint_position(candidate.move) +
            ",\"value\":" + checkpoint_optional(candidate.value, checkpoint_score) +
            ",\"policy\":" + checkpoint_optional(candidate.policy, checkpoint_number) +
            ",\"q\":" + checkpoint_optional(candidate.q, checkpoint_number) +
            ",\"exact\":" + checkpoint_bool(candidate.exact) + "}";
    }
    return json + "]";
}

/*
{
  "責務": { "engine_result_to_checkpoint_json": "完了した engine の結果を checkpoint に保存する JSON 文字列にする" },
  "処理": [
    "kind を engine にし、モデルの識別子・版・レーティング・seed・選んだ手・計測値を書く",
    "候補と診断は順序を保って書く。診断は配列にして重複するキーも残す"
  ],
  "引数": { "engine": "保存する engine の結果" },
  "戻り値": { "string": "JSON オブジェクトの文字列" },
  "エラー": { "std::runtime_error": "NaN や無限大の数値を含む時" },
  "副作用": "なし",
  "補足": ["読み戻した結果は記録の出力と同じ内容になる（engine_result_from_checkpoint_json を参照）"]
}
*/
std::string engine_result_to_checkpoint_json(const RelabelEngineResult& engine) {
    std::string json = "{\"kind\":\"engine\"";
    json += ",\"model_id\":" + json_quote(engine.model_id);
    json += ",\"model_version\":" + json_quote(engine.model_version);
    json += ",\"rating\":" + checkpoint_number(engine.rating);
    json += ",\"rating_deviation\":" + checkpoint_number(engine.rating_deviation);
    json += ",\"search_config\":" + json_quote(engine.search_config);
    json += ",\"seed\":" + checkpoint_u64(engine.seed);
    json += ",\"selected_move\":" + checkpoint_position(engine.selected_move);
    json += ",\"selected_move_legal\":" + checkpoint_bool(engine.selected_move_legal);
    json += ",\"metrics\":{\"nodes\":" +
        checkpoint_optional(engine.metrics.nodes, checkpoint_u64);
    json += ",\"simulations\":" +
        checkpoint_optional(engine.metrics.simulations, checkpoint_u64);
    json += ",\"depth\":" + checkpoint_optional(
        engine.metrics.depth,
        [](std::size_t value) { return std::to_string(value); });
    json += ",\"search_effort\":" +
        checkpoint_optional(engine.metrics.search_effort, checkpoint_number);
    json += ",\"elapsed_ms\":" +
        checkpoint_optional(engine.metrics.elapsed_ms, checkpoint_number);
    json += "}";
    json += ",\"candidates\":" + checkpoint_candidates(engine.candidates);
    json += ",\"diagnostics\":[";
    for (std::size_t i = 0; i < engine.diagnostics.size(); ++i) {
        if (i != 0) json += ",";
        json += "{\"key\":" + json_quote(engine.diagnostics[i].key) +
            ",\"value\":" + json_quote(engine.diagnostics[i].value) + "}";
    }
    json += "]}";
    return json;
}

/*
{
  "責務": { "exact_result_to_checkpoint_json": "exact の結果を checkpoint に保存する JSON 文字列にする" },
  "引数": { "exact": "保存する exact の結果" },
  "戻り値": { "string": "JSON オブジェクトの文字列" },
  "エラー": { "std::runtime_error": "NaN や無限大の数値を含む時" },
  "副作用": "なし"
}
*/
std::string exact_result_to_checkpoint_json(const RelabelExactResult& exact) {
    std::string json = "{\"kind\":\"exact\"";
    json += ",\"attempted\":" + checkpoint_bool(exact.attempted);
    json += ",\"completed\":" + checkpoint_bool(exact.completed);
    json += ",\"budget_exhausted\":" + checkpoint_bool(exact.budget_exhausted);
    json += ",\"nodes\":" + checkpoint_u64(exact.nodes);
    json += ",\"selected_move\":" +
        checkpoint_optional(exact.selected_move, checkpoint_position);
    json += ",\"final_disc_difference\":" + checkpoint_optional(
        exact.final_disc_difference,
        [](int value) { return std::to_string(value); });
    json += ",\"candidates\":" + checkpoint_candidates(exact.candidates);
    json += "}";
    return json;
}

/*
{
  "責務": { "result_member": "JSON オブジェクトから項目を取り出す。無ければ拒否する" },
  "引数": {
    "object": "読むオブジェクト",
    "key": "項目の名前"
  },
  "戻り値": { "JsonValue": "項目の値（null もありうる）" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または項目が無い時" },
  "副作用": "なし"
}
*/
const JsonValue& result_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("checkpoint の結果はオブジェクトである必要があります");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("checkpoint の結果に項目がありません: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "result_array": "JSON の値を配列として取り出す。配列でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "vector<JsonValue>": "配列の要素" },
  "エラー": { "std::invalid_argument": "配列でない時" },
  "副作用": "なし"
}
*/
const std::vector<JsonValue>& result_array(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("checkpoint の結果は配列である必要があります");
    }
    return value.array;
}

/*
{
  "責務": { "result_string": "JSON の値を文字列として取り出す。文字列でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "string": "文字列" },
  "エラー": { "std::invalid_argument": "文字列でない時" },
  "副作用": "なし"
}
*/
std::string result_string(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("checkpoint の結果は文字列である必要があります");
    }
    return value.string;
}

/*
{
  "責務": { "result_bool": "JSON の値を真偽値として取り出す。真偽値でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "bool": "真偽値" },
  "エラー": { "std::invalid_argument": "真偽値でない時" },
  "副作用": "なし"
}
*/
bool result_bool(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument("checkpoint の結果は真偽値である必要があります");
    }
    return value.boolean;
}

/*
{
  "責務": { "result_number": "JSON の値を数値として取り出す。数値でなければ拒否する" },
  "引数": { "value": "読む値" },
  "戻り値": { "double": "数値" },
  "エラー": { "std::invalid_argument": "数値でない時" },
  "副作用": "なし"
}
*/
double result_number(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("checkpoint の結果は数値である必要があります");
    }
    return value.number;
}

/*
{
  "責務": { "result_size": "JSON の値を非負の整数として取り出す" },
  "引数": { "value": "読む値" },
  "戻り値": { "size_t": "整数" },
  "エラー": { "std::invalid_argument": "非負の整数でない、または大きすぎる時" },
  "副作用": "なし"
}
*/
std::size_t result_size(const JsonValue& value) {
    const double number = result_number(value);
    if (number < 0.0 || std::floor(number) != number ||
        number > 9007199254740992.0) {
        throw std::invalid_argument("checkpoint の結果は非負の整数である必要があります");
    }
    return static_cast<std::size_t>(number);
}

/*
{
  "責務": { "result_int": "JSON の値を int の整数として取り出す" },
  "引数": { "value": "読む値" },
  "戻り値": { "int": "整数" },
  "エラー": { "std::invalid_argument": "整数でない、または int に収まらない時" },
  "副作用": "なし"
}
*/
int result_int(const JsonValue& value) {
    const double number = result_number(value);
    if (std::floor(number) != number ||
        number < static_cast<double>(std::numeric_limits<int>::min()) ||
        number > static_cast<double>(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("checkpoint の結果は int の整数である必要があります");
    }
    return static_cast<int>(number);
}

/*
{
  "責務": { "result_u64": "10進数の文字列から64bit 整数を取り出す（精度を失わない）" },
  "引数": { "value": "読む値（10進数の文字列）" },
  "戻り値": { "uint64_t": "整数" },
  "エラー": { "std::invalid_argument": "文字列でない、空、数字以外を含む、または範囲外の時" },
  "副作用": "なし"
}
*/
std::uint64_t result_u64(const JsonValue& value) {
    const std::string text = result_string(value);
    std::uint64_t out = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    const auto parsed = std::from_chars(first, last, out);
    if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != last) {
        throw std::invalid_argument("checkpoint の結果の整数が不正です");
    }
    return out;
}

/*
{
  "責務": { "result_optional": "null なら空、それ以外は read で読んだ値を入れる" },
  "引数": {
    "value": "読む値（null もありうる）",
    "read": "値を読む関数"
  },
  "戻り値": { "optional": "読んだ値、または null の時は空" },
  "エラー": { "std::invalid_argument": "read が拒否した時" },
  "副作用": "なし"
}
*/
template <typename Read>
auto result_optional(const JsonValue& value, Read read)
    -> std::optional<decltype(read(value))> {
    if (value.kind == JsonValue::Kind::Null) {
        return std::nullopt;
    }
    return read(value);
}

/*
{
  "責務": { "result_position": "JSON の {row, col} から盤上の位置を読む" },
  "引数": { "value": "読む値" },
  "戻り値": { "Position": "位置" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
Position result_position(const JsonValue& value) {
    Position position;
    position.row = result_size(result_member(value, "row"));
    position.col = result_size(result_member(value, "col"));
    return position;
}

/*
{
  "責務": { "result_score": "JSON から ScoreValue を読み戻す（意味・視点・確かさを含む）" },
  "引数": { "value": "読む値" },
  "戻り値": { "ScoreValue": "スコア" },
  "エラー": { "std::invalid_argument": "形式が違う、または意味・視点・確かさの名前が不明な時" },
  "副作用": "なし"
}
*/
ScoreValue result_score(const JsonValue& value) {
    ScoreValue score;
    score.value = result_number(result_member(value, "value"));
    const auto semantic = parse_score_semantic(result_string(result_member(value, "semantic")));
    const auto perspective = parse_score_perspective(result_string(result_member(value, "perspective")));
    const auto certainty = parse_score_certainty(result_string(result_member(value, "certainty")));
    if (!semantic || !perspective || !certainty) {
        throw std::invalid_argument("checkpoint の結果のスコアの名前が不明です");
    }
    score.semantic = *semantic;
    score.perspective = *perspective;
    score.certainty = *certainty;
    score.scale_id = result_string(result_member(value, "scale_id"));
    return score;
}

/*
{
  "責務": { "result_candidates": "JSON の候補の配列を読み戻す（順序を保つ）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> result_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), result_score);
        candidate.policy = result_optional(result_member(row, "policy"), result_number);
        candidate.q = result_optional(result_member(row, "q"), result_number);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

/*
{
  "責務": { "engine_result_from_checkpoint_json": "checkpoint に保存された engine の結果を読み戻す" },
  "処理": [
    "kind が engine であることを確かめる",
    "保存時と同じ項目を読み、候補と診断の順序を保つ"
  ],
  "引数": { "text": "保存された JSON 文字列" },
  "戻り値": { "RelabelEngineResult": "読み戻した engine の結果" },
  "エラー": { "std::invalid_argument": "JSON が不正、形式が違う、または項目が欠ける時" },
  "副作用": "なし"
}
*/
RelabelEngineResult engine_result_from_checkpoint_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (result_string(result_member(root, "kind")) != "engine") {
        throw std::invalid_argument("checkpoint の結果が engine の形式ではありません");
    }
    RelabelEngineResult engine;
    engine.model_id = result_string(result_member(root, "model_id"));
    engine.model_version = result_string(result_member(root, "model_version"));
    engine.rating = result_number(result_member(root, "rating"));
    engine.rating_deviation = result_number(result_member(root, "rating_deviation"));
    engine.search_config = result_string(result_member(root, "search_config"));
    engine.seed = result_u64(result_member(root, "seed"));
    engine.selected_move = result_position(result_member(root, "selected_move"));
    engine.selected_move_legal = result_bool(result_member(root, "selected_move_legal"));
    const JsonValue& metrics = result_member(root, "metrics");
    engine.metrics.nodes = result_optional(result_member(metrics, "nodes"), result_u64);
    engine.metrics.simulations = result_optional(result_member(metrics, "simulations"), result_u64);
    engine.metrics.depth = result_optional(result_member(metrics, "depth"), result_size);
    engine.metrics.search_effort = result_optional(result_member(metrics, "search_effort"), result_number);
    engine.metrics.elapsed_ms = result_optional(result_member(metrics, "elapsed_ms"), result_number);
    engine.candidates = result_candidates(result_member(root, "candidates"));
    for (const JsonValue& row : result_array(result_member(root, "diagnostics"))) {
        AIDiagnostic diagnostic;
        diagnostic.key = result_string(result_member(row, "key"));
        diagnostic.value = result_string(result_member(row, "value"));
        engine.diagnostics.push_back(std::move(diagnostic));
    }
    return engine;
}

/*
{
  "責務": { "exact_result_from_checkpoint_json": "checkpoint に保存された exact の結果を読み戻す" },
  "引数": { "text": "保存された JSON 文字列" },
  "戻り値": { "RelabelExactResult": "読み戻した exact の結果" },
  "エラー": { "std::invalid_argument": "JSON が不正、形式が違う、または項目が欠ける時" },
  "副作用": "なし"
}
*/
RelabelExactResult exact_result_from_checkpoint_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (result_string(result_member(root, "kind")) != "exact") {
        throw std::invalid_argument("checkpoint の結果が exact の形式ではありません");
    }
    RelabelExactResult exact;
    exact.attempted = result_bool(result_member(root, "attempted"));
    exact.completed = result_bool(result_member(root, "completed"));
    exact.budget_exhausted = result_bool(result_member(root, "budget_exhausted"));
    exact.nodes = result_u64(result_member(root, "nodes"));
    exact.selected_move = result_optional(result_member(root, "selected_move"), result_position);
    exact.final_disc_difference = result_optional(result_member(root, "final_disc_difference"), result_int);
    exact.candidates = result_candidates(result_member(root, "candidates"));
    return exact;
}

}  // namespace relabel_internal

using namespace relabel_internal;

std::string relabel_record_to_json(
    const RelabelRecord& record) {
    std::ostringstream out;
    out << std::setprecision(17);
    out << "{\"format\":\""
        << kRelabelRecordFormat << "\""
        << ",\"game_id\":\""
        << json_escape_string(record.game_id) << "\""
        << ",\"ply\":" << record.ply
        << ",\"board_size\":" << record.board_size
        << ",\"side_to_move\":\""
        << player_name(record.side_to_move) << "\""
        << ",\"source_dataset_id\":\""
        << json_escape_string(record.source_dataset_id) << "\"";
    out << ",\"engine_set_complete\":"
        << (record.engine_set_complete ? "true" : "false");

    out << ",\"before\":{\"selected_move\":";
    write_position_or_null(
        out,
        record.before.selected_move);
    out << ",\"value\":";
    write_optional_score(out, record.before.value);
    out << ",\"source\":\""
        << json_escape_string(record.before.source) << "\"}";

    out << ",\"confidence_before\":{"
        << "\"confidence\":"
        << record.confidence_before.confidence
        << ",\"uncertainty\":"
        << record.confidence_before.uncertainty
        << ",\"priority\":"
        << record.confidence_before.reanalysis_priority
        << ",\"exact_endgame_candidate\":"
        << (record.confidence_before
                    .exact_endgame_candidate
                ? "true"
                : "false")
        << '}';

    out << ",\"board_analysis\":{"
        << "\"legal_move_count\":"
        << record.board_analysis.legal_move_count
        << ",\"opponent_legal_move_count\":"
        << record.board_analysis
               .opponent_legal_move_count
        << ",\"potential_mobility_self\":"
        << record.board_analysis
               .potential_mobility_self
        << ",\"potential_mobility_opponent\":"
        << record.board_analysis
               .potential_mobility_opponent
        << ",\"frontier_self\":"
        << record.board_analysis.frontier_self
        << ",\"frontier_opponent\":"
        << record.board_analysis.frontier_opponent
        << ",\"stable_corner_self\":"
        << record.board_analysis.stable_corner_self
        << ",\"stable_corner_opponent\":"
        << record.board_analysis
               .stable_corner_opponent
        << ",\"empty_count\":"
        << record.board_analysis.empty_count
        << ",\"mobility_difference\":"
        << record.board_analysis.mobility_difference
        << ",\"potential_mobility_difference\":"
        << record.board_analysis
               .potential_mobility_difference
        << ",\"frontier_difference\":"
        << record.board_analysis.frontier_difference
        << ",\"stable_corner_difference\":"
        << record.board_analysis
               .stable_corner_difference
        << ",\"corner_availability_difference\":"
        << record.board_analysis
               .corner_availability_difference
        << ",\"parity\":"
        << record.board_analysis.parity
        << '}';

    out << ",\"legal_moves\":[";
    for (std::size_t i = 0;
         i < record.legal_moves.size();
         ++i) {
        if (i) out << ',';
        out << "{\"row\":"
            << record.legal_moves[i].row
            << ",\"col\":"
            << record.legal_moves[i].col
            << '}';
    }
    out << ']';

    out << ",\"engines\":[";
    for (std::size_t i = 0;
         i < record.engines.size();
         ++i) {
        if (i) out << ',';
        const auto& engine =
            record.engines[i];
        out << "{\"model_id\":\""
            << json_escape_string(engine.model_id)
            << "\",\"model_version\":\""
            << json_escape_string(engine.model_version)
            << "\",\"rating\":"
            << engine.rating
            << ",\"rating_deviation\":"
            << engine.rating_deviation
            << ",\"search_config\":\""
            << json_escape_string(engine.search_config)
            << "\",\"seed\":"
            << engine.seed
            << ",\"selected_move\":";
        write_position_or_null(
            out,
            engine.selected_move);
        out << ",\"selected_move_legal\":"
            << (engine.selected_move_legal
                    ? "true"
                    : "false")
            << ",\"metrics\":";
        write_metrics(out, engine.metrics);

        out << ",\"candidates\":[";
        for (std::size_t c = 0;
             c < engine.candidates.size();
             ++c) {
            if (c) out << ',';
            const auto& candidate =
                engine.candidates[c];
            out << "{\"move\":";
            write_position_or_null(
                out,
                candidate.move);
            out << ",\"value\":";
            write_optional_score(out, candidate.value);
            out << ",\"policy\":";
            write_optional_double(
                out,
                candidate.policy);
            out << ",\"q\":";
            write_optional_double(
                out,
                candidate.q);
            out << ",\"exact\":"
                << (candidate.exact
                        ? "true"
                        : "false")
                << '}';
        }
        out << ']';

        out << ",\"diagnostics\":{";
        for (std::size_t d = 0;
             d < engine.diagnostics.size();
             ++d) {
            if (d) out << ',';
            out << '\"'
                << json_escape_string(
                    engine.diagnostics[d].key)
                << "\":\""
                << json_escape_string(
                    engine.diagnostics[d].value)
                << '\"';
        }
        out << "}}";
    }
    out << ']';

    out << ",\"disagreement\":{"
        << "\"move\":"
        << record.disagreement.move_disagreement
        << ",\"selected_value_stddev\":"
        << record.disagreement
               .selected_value_stddev
        << ",\"distinct_selected_moves\":"
        << record.disagreement
               .distinct_selected_moves
        << '}';

    out << ",\"exact\":{"
        << "\"attempted\":"
        << (record.exact.attempted
                ? "true"
                : "false")
        << ",\"completed\":"
        << (record.exact.completed
                ? "true"
                : "false")
        << ",\"budget_exhausted\":"
        << (record.exact.budget_exhausted
                ? "true"
                : "false")
        << ",\"nodes\":"
        << record.exact.nodes
        << ",\"selected_move\":";
    write_position_or_null(
        out,
        record.exact.selected_move);
    out << ",\"final_disc_difference\":";
    if (record.exact.final_disc_difference) {
        out << *record.exact.final_disc_difference;
    } else {
        out << "null";
    }
    // 勝敗（WDL）は石差から決まる。手番側の視点で書く（#207）
    out << ",\"wdl\":";
    if (record.exact.final_disc_difference) {
        out << "\"" << exact_wdl_from_difference(*record.exact.final_disc_difference) << "\"";
    } else {
        out << "null";
    }
    out << ",\"candidates\":[";
    for (std::size_t i = 0;
         i < record.exact.candidates.size();
         ++i) {
        if (i) out << ',';
        const auto& candidate =
            record.exact.candidates[i];
        out << "{\"move\":";
        write_position_or_null(
            out,
            candidate.move);
        out << ",\"value\":";
        write_optional_score(out, candidate.value);
        out << ",\"exact\":true}";
    }
    out << "]}";

    out << ",\"after\":{\"selected_move\":";
    write_position_or_null(
        out,
        record.after.selected_move);
    out << ",\"value\":";
    write_optional_score(out, record.after.value);
    out << ",\"exact\":"
        << (record.after.exact
                ? "true"
                : "false")
        << ",\"source\":\""
        << json_escape_string(record.after.source)
        << "\"}";

    out << ",\"provenance\":[";
    for (std::size_t i = 0;
         i < record.provenance.size();
         ++i) {
        if (i) out << ',';
        out << '\"'
            << json_escape_string(
                record.provenance[i])
            << '\"';
    }
    out << "]}";
    return out.str();
}

namespace {

/*
{
  "責務": { "record_score": "記録 JSON の数値（スコアの数値部分）を ScoreValue にする（#206）" },
  "処理": [
    "v1 の数値だけの記録は意味・視点・確かさを書かないため、既定値（Heuristic・側番視点・Estimated）を入れ、scale_id は空にする（記録に無いことを示す）",
    "v2 のオブジェクトは5項目をすべて読み、不正な意味・視点・確かさは拒否する",
    "数値は書き出しと同じなので、読み戻して書き直すと同じ JSON になる"
  ],
  "引数": { "value": "記録の数値" },
  "戻り値": { "ScoreValue": "数値だけを持つスコア" },
  "エラー": { "std::invalid_argument": "数値でない時" },
  "副作用": "なし"
}
*/
ScoreValue record_score(const JsonValue& value) {
    ScoreValue score;
    // v1 の数値だけの記録は既定値で変換する。scale_id は空のまま（記録に無いことを示す）
    if (value.kind == JsonValue::Kind::Number) {
        score.value = value.number;
        return score;
    }
    score.value = result_number(result_member(value, "value"));
    const auto semantic = parse_score_semantic(result_string(result_member(value, "semantic")));
    const auto perspective = parse_score_perspective(result_string(result_member(value, "perspective")));
    const auto certainty = parse_score_certainty(result_string(result_member(value, "certainty")));
    if (!semantic || !perspective || !certainty) {
        throw std::invalid_argument("relabel 記録の ScoreValue の意味・視点・確かさが不正です");
    }
    score.semantic = *semantic;
    score.perspective = *perspective;
    score.certainty = *certainty;
    score.scale_id = result_string(result_member(value, "scale_id"));
    return score;
}

/*
{
  "責務": { "record_u64": "記録 JSON の整数を、double を経由せず 64bit 整数として読む（#206）" },
  "処理": ["数値の元の字句を使い、2^53 を超える seed や nodes も失わない"],
  "引数": { "value": "読む数値" },
  "戻り値": { "uint64_t": "整数" },
  "エラー": { "std::invalid_argument": "数値でない、符号・小数・指数を含む、または範囲外の時" },
  "副作用": "なし"
}
*/
std::uint64_t record_u64(const JsonValue& value) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("relabel 記録の整数は数値である必要があります");
    }
    const std::string& token = value.number_token;
    std::uint64_t out = 0;
    const char* last = token.data() + token.size();
    const auto parsed = std::from_chars(token.data(), last, out);
    if (token.empty() || parsed.ec != std::errc{} || parsed.ptr != last) {
        throw std::invalid_argument("relabel 記録の整数が不正です");
    }
    return out;
}

/*
{
  "責務": { "record_side": "記録の側番（black・white）を読む" },
  "引数": { "value": "読む文字列" },
  "戻り値": { "Player": "側番" },
  "エラー": { "std::invalid_argument": "black・white 以外の時" },
  "副作用": "なし"
}
*/
Player record_side(const JsonValue& value) {
    const std::string name = result_string(value);
    if (name == "black") return Player::Black;
    if (name == "white") return Player::White;
    throw std::invalid_argument("relabel 記録の側番が不正です: " + name);
}

/*
{
  "責務": { "record_candidates": "記録 JSON の候補の配列を読む（順序を保つ）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> record_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), record_score);
        candidate.policy = result_optional(result_member(row, "policy"), result_number);
        candidate.q = result_optional(result_member(row, "q"), result_number);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

/*
{
  "責務": { "record_engines": "記録 JSON の engine の配列を読む（engine 別の結果を潰さない）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelEngineResult>": "engine の結果の並び" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelEngineResult> record_engines(const JsonValue& value) {
    std::vector<RelabelEngineResult> engines;
    for (const JsonValue& row : result_array(value)) {
        RelabelEngineResult engine;
        engine.model_id = result_string(result_member(row, "model_id"));
        engine.model_version = result_string(result_member(row, "model_version"));
        engine.rating = result_number(result_member(row, "rating"));
        engine.rating_deviation = result_number(result_member(row, "rating_deviation"));
        engine.search_config = result_string(result_member(row, "search_config"));
        engine.seed = record_u64(result_member(row, "seed"));
        engine.selected_move = result_position(result_member(row, "selected_move"));
        engine.selected_move_legal = result_bool(result_member(row, "selected_move_legal"));
        const JsonValue& metrics = result_member(row, "metrics");
        engine.metrics.nodes = result_optional(result_member(metrics, "nodes"), record_u64);
        engine.metrics.simulations = result_optional(result_member(metrics, "simulations"), record_u64);
        engine.metrics.depth = result_optional(result_member(metrics, "depth"), result_size);
        engine.metrics.search_effort = result_optional(result_member(metrics, "search_effort"), result_number);
        engine.metrics.elapsed_ms = result_optional(result_member(metrics, "elapsed_ms"), result_number);
        engine.candidates = record_candidates(result_member(row, "candidates"));
        for (const auto& entry : result_member(row, "diagnostics").object) {
            AIDiagnostic diagnostic;
            diagnostic.key = entry.first;
            diagnostic.value = result_string(entry.second);
            engine.diagnostics.push_back(std::move(diagnostic));
        }
        engines.push_back(std::move(engine));
    }
    return engines;
}

/*
{
  "責務": { "record_exact_candidates": "記録 JSON の exact 候補の配列を読む（exact の候補は policy・q を書かない）" },
  "引数": { "value": "読む配列" },
  "戻り値": { "vector<RelabelCandidateEvaluation>": "候補の並び（policy・q は空）" },
  "エラー": { "std::invalid_argument": "形式が違う時" },
  "副作用": "なし"
}
*/
std::vector<RelabelCandidateEvaluation> record_exact_candidates(const JsonValue& value) {
    std::vector<RelabelCandidateEvaluation> candidates;
    for (const JsonValue& row : result_array(value)) {
        RelabelCandidateEvaluation candidate;
        candidate.move = result_position(result_member(row, "move"));
        candidate.value = result_optional(result_member(row, "value"), record_score);
        candidate.exact = result_bool(result_member(row, "exact"));
        candidates.push_back(std::move(candidate));
    }
    return candidates;
}

}  // namespace

std::string exact_wdl_from_difference(int final_disc_difference) {
    if (final_disc_difference > 0) return "win";
    if (final_disc_difference < 0) return "loss";
    return "draw";
}

RelabelRecord relabel_record_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    // 版（format）が v1 でなければ拒否する。未知の版を読み違えないため
    const std::string format = result_string(result_member(root, "format"));
    if (format != kRelabelRecordFormat && format != kRelabelRecordFormatV1) {
        throw std::invalid_argument("未対応の relabel 記録の版です");
    }

    RelabelRecord record;
    record.game_id = result_string(result_member(root, "game_id"));
    record.ply = result_size(result_member(root, "ply"));
    record.board_size = result_size(result_member(root, "board_size"));
    record.side_to_move = record_side(result_member(root, "side_to_move"));
    record.source_dataset_id = result_string(result_member(root, "source_dataset_id"));

    const JsonValue& before = result_member(root, "before");
    record.before.selected_move = result_optional(result_member(before, "selected_move"), result_position);
    record.before.value = result_optional(result_member(before, "value"), record_score);
    record.before.source = result_string(result_member(before, "source"));

    const JsonValue& confidence = result_member(root, "confidence_before");
    record.confidence_before.confidence = result_number(result_member(confidence, "confidence"));
    record.confidence_before.uncertainty = result_number(result_member(confidence, "uncertainty"));
    record.confidence_before.reanalysis_priority = result_number(result_member(confidence, "priority"));
    record.confidence_before.exact_endgame_candidate =
        result_bool(result_member(confidence, "exact_endgame_candidate"));

    const JsonValue& analysis = result_member(root, "board_analysis");
    RelabelBoardAnalysis& board = record.board_analysis;
    board.legal_move_count = result_size(result_member(analysis, "legal_move_count"));
    board.opponent_legal_move_count = result_size(result_member(analysis, "opponent_legal_move_count"));
    board.potential_mobility_self = result_size(result_member(analysis, "potential_mobility_self"));
    board.potential_mobility_opponent = result_size(result_member(analysis, "potential_mobility_opponent"));
    board.frontier_self = result_size(result_member(analysis, "frontier_self"));
    board.frontier_opponent = result_size(result_member(analysis, "frontier_opponent"));
    board.stable_corner_self = result_size(result_member(analysis, "stable_corner_self"));
    board.stable_corner_opponent = result_size(result_member(analysis, "stable_corner_opponent"));
    board.empty_count = result_size(result_member(analysis, "empty_count"));
    board.mobility_difference = result_int(result_member(analysis, "mobility_difference"));
    board.potential_mobility_difference = result_int(result_member(analysis, "potential_mobility_difference"));
    board.frontier_difference = result_int(result_member(analysis, "frontier_difference"));
    board.stable_corner_difference = result_int(result_member(analysis, "stable_corner_difference"));
    board.corner_availability_difference = result_int(result_member(analysis, "corner_availability_difference"));
    board.parity = result_int(result_member(analysis, "parity"));

    for (const JsonValue& move : result_array(result_member(root, "legal_moves"))) {
        record.legal_moves.push_back(result_position(move));
    }
    record.engines = record_engines(result_member(root, "engines"));
    // 旧い記録には無い。無ければ完全とみなす（旧い記録が partial だったかは判定できない）（#51）
    if (const JsonValue* complete = root.find("engine_set_complete");
        complete != nullptr && complete->kind != JsonValue::Kind::Null) {
        record.engine_set_complete = result_bool(*complete);
    }

    const JsonValue& disagreement = result_member(root, "disagreement");
    record.disagreement.move_disagreement = result_number(result_member(disagreement, "move"));
    record.disagreement.selected_value_stddev = result_number(result_member(disagreement, "selected_value_stddev"));
    record.disagreement.distinct_selected_moves = result_size(result_member(disagreement, "distinct_selected_moves"));

    const JsonValue& exact = result_member(root, "exact");
    record.exact.attempted = result_bool(result_member(exact, "attempted"));
    record.exact.completed = result_bool(result_member(exact, "completed"));
    record.exact.budget_exhausted = result_bool(result_member(exact, "budget_exhausted"));
    record.exact.nodes = record_u64(result_member(exact, "nodes"));
    record.exact.selected_move = result_optional(result_member(exact, "selected_move"), result_position);
    record.exact.final_disc_difference = result_optional(result_member(exact, "final_disc_difference"), result_int);
    // wdl は石差の派生値。書かれていれば石差と一致することを確かめる（#207）。旧い記録には無いので省略は許す
    if (const JsonValue* wdl = exact.find("wdl"); wdl != nullptr && wdl->kind != JsonValue::Kind::Null) {
        if (!record.exact.final_disc_difference ||
            result_string(*wdl) != exact_wdl_from_difference(*record.exact.final_disc_difference)) {
            throw std::invalid_argument("relabel 記録の exact の wdl が石差と一致しません");
        }
    }
    record.exact.candidates = record_exact_candidates(result_member(exact, "candidates"));

    const JsonValue& after = result_member(root, "after");
    record.after.selected_move = result_optional(result_member(after, "selected_move"), result_position);
    record.after.value = result_optional(result_member(after, "value"), record_score);
    record.after.exact = result_bool(result_member(after, "exact"));
    record.after.source = result_string(result_member(after, "source"));

    for (const JsonValue& item : result_array(result_member(root, "provenance"))) {
        record.provenance.push_back(result_string(item));
    }

    // 読み戻した記録も書き出し前と同じ schema 検査を通す（違反があれば拒否する）
    const std::vector<std::string> problems = validate_relabel_record_schema(record);
    if (!problems.empty()) {
        throw std::invalid_argument("relabel 記録が schema に違反しています: " + problems.front());
    }
    return record;
}

void write_relabel_jsonl(
    const RelabelBatchResult& result,
    std::ostream& output) {
    for (const auto& record : result.records) {
        output << relabel_record_to_json(record)
               << '\n';
    }
}

}  // namespace kadoka::othello
