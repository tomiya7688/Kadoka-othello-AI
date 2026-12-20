#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"

#include <array>
#include <chrono>
#include <cctype>
#include <optional>
#include <cstdint>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace kadoka::othello {
namespace {

constexpr char kUlidAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

const char* player_name(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

Player parse_player(std::string_view value) {
    if (value == "black") return Player::Black;
    if (value == "white") return Player::White;
    throw std::invalid_argument("record player must be black or white");
}

const char* winner_name(Winner winner) noexcept {
    if (winner == Winner::Black) return "black";
    if (winner == Winner::White) return "white";
    return "draw";
}

Winner parse_winner(std::string_view value) {
    if (value == "black") return Winner::Black;
    if (value == "white") return Winner::White;
    if (value == "draw") return Winner::Draw;
    throw std::invalid_argument("record winner must be black, white or draw");
}

/*
{
  "責務": { "required_field": "オブジェクトの必須の項目を探す。オブジェクトでない時と項目が無い時は拒否する" },
  "引数": { "object": "読み取り済みの JSON 値", "key": "項目名" },
  "戻り値": { "JsonValue": "項目の値への参照" },
  "エラー": { "invalid_argument": "object がオブジェクトでない、または項目が無い時" }
}
*/
const JsonValue& required_field(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("record field parent is not an object: " + std::string(key));
    }
    const JsonValue* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("record missing field: " + std::string(key));
    }
    return *found;
}

/*
{
  "責務": { "read_string": "オブジェクトの必須の文字列項目を読む" },
  "引数": { "object": "オブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "string": "項目の文字列" },
  "エラー": { "invalid_argument": "項目が無い、または文字列でない時" }
}
*/
std::string read_string(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_field(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("record field must be a string: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "read_optional_string": "項目が null か文字列かを読む。項目は必ず存在すること" },
  "引数": { "object": "オブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "optional<string>": "文字列。null の時は空" },
  "エラー": { "invalid_argument": "項目が無い、または文字列・null のどちらでもない時" }
}
*/
std::optional<std::string> read_optional_string(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_field(object, key);
    if (value.kind == JsonValue::Kind::Null) return std::nullopt;
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("record field must be a string or null: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "read_uint": "オブジェクトの必須の符号なし整数項目を読む" },
  "引数": { "object": "オブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "uint64_t": "項目の整数" },
  "エラー": { "invalid_argument": "項目が無い、または符号なし整数でない時" }
}
*/
std::uint64_t read_uint(const JsonValue& object, std::string_view key) {
    return json_uint64(required_field(object, key), key);
}

/*
{
  "責務": { "read_optional_uint": "項目が null か符号なし整数かを読む。項目は必ず存在すること" },
  "引数": { "object": "オブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "optional<uint64_t>": "整数。null の時は空" },
  "エラー": { "invalid_argument": "項目が無い、または整数・null のどちらでもない時" }
}
*/
std::optional<std::uint64_t> read_optional_uint(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_field(object, key);
    if (value.kind == JsonValue::Kind::Null) return std::nullopt;
    return json_uint64(value, key);
}

/*
{
  "責務": { "read_optional_true_flag": "任意の真偽値の項目を読む。項目が無ければ false（既存の記録との互換）" },
  "引数": { "object": "オブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "bool": "項目が true なら true。無い、または false なら false" },
  "エラー": { "invalid_argument": "項目が true・false 以外の時（null を含む）" }
}
*/
bool read_optional_true_flag(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("record field parent is not an object: " + std::string(key));
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) return false;  // 項目が無い記録は通常の手として読む
    if (value->kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument("record flag must be true or false: " + std::string(key));
    }
    return value->boolean;
}

/*
{
  "責務": { "read_object": "オブジェクトの必須の項目を、オブジェクトとして読む" },
  "引数": { "object": "親のオブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "JsonValue": "項目のオブジェクトへの参照" },
  "エラー": { "invalid_argument": "項目が無い、またはオブジェクトでない時" }
}
*/
const JsonValue& read_object(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_field(object, key);
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("record field is not an object: " + std::string(key));
    }
    return value;
}

/*
{
  "責務": { "read_optional_object": "項目が null かオブジェクトかを読む。項目は必ず存在すること" },
  "引数": { "object": "親のオブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "JsonValue*": "オブジェクトへのポインタ。null の時は nullptr" },
  "エラー": { "invalid_argument": "項目が無い、または null・オブジェクトのどちらでもない時" }
}
*/
const JsonValue* read_optional_object(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_field(object, key);
    if (value.kind == JsonValue::Kind::Null) return nullptr;
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("record field is not an object or null: " + std::string(key));
    }
    return &value;
}

/*
{
  "責務": { "read_cells": "JSON の cells 配列を読み、盤面のマス数と長さが一致することを確かめる" },
  "処理": [
    "cells が配列であることを確かめる",
    "各要素が 0・1・2 の整数であることを確かめて、マスの列に追加する",
    "読んだ要素数が一辺の二乗と一致するか確かめる"
  ],
  "引数": {
    "root": "盤面のレコードのオブジェクト",
    "board_size": "盤面の一辺（読み込み前に範囲を確かめ済みであること）"
  },
  "戻り値": { "vector<Cell>": "行優先の石の列" },
  "エラー": {
    "invalid_argument": "cells が配列でない、要素が 0・1・2 でない、またはマス数が一辺の二乗と違う"
  },
  "補足": [
    "マス数は square_cell_count で求め、乗算の overflow を起こさない"
  ]
}
*/
std::vector<Cell> read_cells(const JsonValue& root, std::size_t board_size) {
    const JsonValue& array = required_field(root, "cells");
    if (array.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("board state cells must be an array");
    }

    // マス数は一辺から範囲を確かめて求める（乗算の overflow を防ぐ）
    const std::size_t expected = square_cell_count(board_size);
    if (array.array.size() != expected) {
        throw std::invalid_argument("board state cells length does not match board_size");
    }
    std::vector<Cell> cells;
    cells.reserve(expected);
    for (const JsonValue& item : array.array) {
        const bool is_cell_token = item.kind == JsonValue::Kind::Number &&
                                   item.number_token.size() == 1 &&
                                   item.number_token[0] >= '0' && item.number_token[0] <= '2';
        if (!is_cell_token) {
            throw std::invalid_argument("board state cell must be 0, 1 or 2");
        }
        cells.push_back(static_cast<Cell>(item.number_token[0] - '0'));
    }
    return cells;
}

void write_optional_uint(
    std::ostringstream& out,
    const std::optional<std::uint64_t>& value) {
    if (value) out << *value;
    else out << "null";
}

void write_time(std::ostringstream& out, const CoreTimeState& time) {
    out << "{\"black_remaining_ms\":";
    write_optional_uint(out, time.black_remaining_ms);
    out << ",\"white_remaining_ms\":";
    write_optional_uint(out, time.white_remaining_ms);
    out << ",\"move_limit_ms\":";
    write_optional_uint(out, time.move_limit_ms);
    out << '}';
}

/*
{
  "責務": { "parse_time": "時間の状態のオブジェクトを読む。各項目は整数か null" },
  "引数": { "object": "time のオブジェクトの JSON 値" },
  "戻り値": { "CoreTimeState": "読んだ時間の状態" },
  "エラー": { "invalid_argument": "項目が無い、または整数・null のどちらでもない時" }
}
*/
CoreTimeState parse_time(const JsonValue& object) {
    CoreTimeState time;
    time.black_remaining_ms = read_optional_uint(object, "black_remaining_ms");
    time.white_remaining_ms = read_optional_uint(object, "white_remaining_ms");
    time.move_limit_ms = read_optional_uint(object, "move_limit_ms");
    return time;
}

/*
{
  "責務": { "read_optional_player": "手番の項目を読む。null の時は空" },
  "引数": { "object": "親のオブジェクトの JSON 値", "key": "項目名" },
  "戻り値": { "optional<Player>": "手番。null の時は空" },
  "エラー": { "invalid_argument": "項目が無い、または black・white・null 以外の時" }
}
*/
std::optional<Player> read_optional_player(const JsonValue& object, std::string_view key) {
    const std::optional<std::string> value = read_optional_string(object, key);
    if (!value) return std::nullopt;
    return parse_player(*value);
}

/*
{
  "責務": { "parse_action": "GameAux の action 項目を読む。項目が null なら無い" },
  "引数": { "root": "GameAux レコードのオブジェクト" },
  "戻り値": { "optional<GameAuxAction>": "読んだ操作。null の時は空" },
  "エラー": { "invalid_argument": "種類が move・pass 以外、または項目の型が違う時" }
}
*/
std::optional<GameAuxAction> parse_action(const JsonValue& root) {
    const JsonValue* object = read_optional_object(root, "action");
    if (object == nullptr) return std::nullopt;

    GameAuxAction action;
    const std::string type = read_string(*object, "type");
    if (type == "move") {
        action.type = GameAuxActionType::Move;
        action.move = Position{
            static_cast<std::size_t>(read_uint(*object, "row")),
            static_cast<std::size_t>(read_uint(*object, "col")),
        };
    } else if (type == "pass") {
        action.type = GameAuxActionType::Pass;
        action.move.reset();
    } else {
        throw std::invalid_argument("unsupported GameAux action type");
    }
    return action;
}

// 任意のキーを読む。キーが無い、または null なら空を返す（v1 の旧い記録には detail が無い）
std::optional<std::string> read_optional_key_string(const JsonValue& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr || value->kind == JsonValue::Kind::Null) return std::nullopt;
    if (value->kind != JsonValue::Kind::String) {
        throw std::invalid_argument("record field must be a string or null: " + std::string(key));
    }
    return value->string;
}

/*
{
  "責務": { "parse_result": "GameAux の result 項目を読む。項目が null なら無い" },
  "引数": { "root": "GameAux レコードのオブジェクト" },
  "戻り値": { "optional<GameAuxResult>": "読んだ結果。null の時は空" },
  "エラー": { "invalid_argument": "項目の型が違う、または必須の項目が無い時" }
}
*/
std::optional<GameAuxResult> parse_result(const JsonValue& root) {
    const JsonValue* object = read_optional_object(root, "result");
    if (object == nullptr) return std::nullopt;
    return GameAuxResult{
        read_string(*object, "status"),
        read_optional_string(*object, "reason"),
        read_optional_key_string(*object, "detail"),
    };
}

/*
{
  "責務": { "parse_terminal": "GameAux の terminal 項目を読む。項目が null なら終局の情報は無い" },
  "引数": { "root": "GameAux レコードのオブジェクト" },
  "戻り値": { "optional<GameResult>": "読んだ終局の情報。null の時は空" },
  "エラー": { "invalid_argument": "項目の型が違う、勝者が black・white・draw 以外の時" }
}
*/
std::optional<GameResult> parse_terminal(const JsonValue& root) {
    const JsonValue* object = read_optional_object(root, "terminal");
    if (object == nullptr) return std::nullopt;
    return GameResult{
        static_cast<std::size_t>(read_uint(*object, "black_discs")),
        static_cast<std::size_t>(read_uint(*object, "white_discs")),
        parse_winner(read_string(*object, "winner")),
    };
}

GameAuxAction move_action(Position move) {
    return GameAuxAction{GameAuxActionType::Move, move};
}

GameAuxAction pass_action() {
    return GameAuxAction{GameAuxActionType::Pass, std::nullopt};
}

GameAuxResult status_result(std::string status, std::optional<std::string> reason = std::nullopt) {
    return GameAuxResult{std::move(status), std::move(reason)};
}

}  // namespace

std::string generate_game_ulid() {
    std::array<std::uint8_t, 16> bytes{};

    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const std::uint64_t timestamp_ms =
        static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) &
        0x0000FFFFFFFFFFFFULL;

    for (std::size_t i = 0; i < 6; ++i) {
        bytes[5 - i] = static_cast<std::uint8_t>((timestamp_ms >> (i * 8U)) & 0xFFU);
    }

    thread_local std::mt19937_64 rng([] {
        std::random_device device;
        std::seed_seq seed{
            device(), device(), device(), device(),
            device(), device(), device(), device(),
        };
        return std::mt19937_64(seed);
    }());

    const std::uint64_t random_high = rng();
    const std::uint64_t random_low = rng();
    for (std::size_t i = 0; i < 8; ++i) {
        bytes[6 + i] = static_cast<std::uint8_t>(
            (random_high >> ((7U - i) * 8U)) & 0xFFU);
    }
    bytes[14] = static_cast<std::uint8_t>((random_low >> 8U) & 0xFFU);
    bytes[15] = static_cast<std::uint8_t>(random_low & 0xFFU);

    std::string encoded(26, '0');
    for (std::size_t character = 0; character < encoded.size(); ++character) {
        std::uint8_t value = 0;
        for (std::size_t bit = 0; bit < 5; ++bit) {
            value = static_cast<std::uint8_t>(value << 1U);
            const int source_bit =
                static_cast<int>(character * 5 + bit) - 2;
            if (source_bit < 0 || source_bit >= 128) continue;
            const std::size_t byte_index = static_cast<std::size_t>(source_bit) / 8U;
            const std::size_t bit_index = 7U - (static_cast<std::size_t>(source_bit) % 8U);
            value = static_cast<std::uint8_t>(
                value | ((bytes[byte_index] >> bit_index) & 1U));
        }
        encoded[character] = kUlidAlphabet[value];
    }
    return encoded;
}

// v2（規則の識別子を含む）BoardState のバージョン番号
constexpr std::uint64_t kBoardStateRecordVersionV2 = 2;

/*
{
  "責務": { "board_state_record_json_body": "BoardState を JSON にする。規則を含めるかどうかを指定する" },
  "処理": [
    "game_id と盤面サイズ、石の列の整合を確認する",
    "with_rules が真なら v2 として規則の識別子を書き出す",
    "with_rules が偽なら従来の v1 形式で書き出す（規則は書かない）"
  ],
  "引数": {
    "record": "書き出す BoardState",
    "with_rules": "v2 形式で規則を含めるか"
  },
  "戻り値": { "string": "BoardState の JSON 文字列" },
  "エラー": { "invalid_argument": "game_id が空、または石の列の長さが盤面サイズと一致しない" }
}
*/
std::string board_state_record_json_body(const BoardStateRecord& record, bool with_rules) {
    const CoreState& state = record.state;
    if (record.game_id.empty()) {
        throw std::invalid_argument("BoardState record requires game_id");
    }
    if (state.cells.size() != square_cell_count(state.board_size)) {
        throw std::invalid_argument("BoardState cells length does not match board_size");
    }

    std::ostringstream out;
    out << "{\"schema\":\"" << kBoardStateRecordSchema << "\""
        << ",\"version\":" << (with_rules ? kBoardStateRecordVersionV2 : static_cast<std::uint64_t>(kGameRecordVersion))
        << ",\"game_id\":\"" << json_escape_string(record.game_id) << "\""
        << ",\"ply\":" << record.ply
        << ",\"board_size\":" << state.board_size
        << ",\"cells\":[";
    for (std::size_t i = 0; i < state.cells.size(); ++i) {
        if (i) out << ',';
        out << static_cast<int>(state.cells[i]);
    }
    out << "],\"side_to_move\":\"" << player_name(state.side_to_move) << "\""
        << "";
    if (with_rules) {
        out << ",\"rules\":{\"variant\":\"" << game_variant_name(state.rules.variant) << "\""
            << ",\"rules_version\":" << state.rules.rules_version << '}';
    }
    out << ",\"time\":";
    write_time(out, state.time);
    out << '}';
    return out.str();
}

/*
{
  "責務": { "board_state_record_to_json": "標準規則の BoardState を Game Record v1 の JSON にする" },
  "処理": ["規則が Standard 以外なら拒否する（v1 はミゼールを表せないため）", "v1 形式で書き出す"],
  "引数": { "record": "書き出す BoardState" },
  "戻り値": { "string": "kadoka.board_state v1 形式の JSON" },
  "エラー": { "invalid_argument": "規則が Standard 以外（v1 では書き出せない）" }
}
*/
std::string board_state_record_to_json(const BoardStateRecord& record) {
    // Game Record v1 はミゼールを表せないため、標準規則以外の BoardState を書き出すことを禁止する（#442）
    if (record.state.rules.variant != GameVariant::Standard) {
        throw std::invalid_argument("misere BoardState cannot be written as Game Record v1");
    }
    return board_state_record_json_body(record, false);
}

/*
{
  "責務": { "board_state_record_v2_to_json": "規則の識別子を含む Game Record v2 の BoardState JSON にする" },
  "引数": { "record": "書き出す BoardState" },
  "戻り値": { "string": "kadoka.board_state v2 形式の JSON（rules を含む）" }
}
*/
std::string board_state_record_v2_to_json(const BoardStateRecord& record) {
    return board_state_record_json_body(record, true);
}

std::string game_aux_record_to_json(const GameAuxRecord& record) {
    if (record.game_id.empty()) {
        throw std::invalid_argument("GameAux record requires game_id");
    }

    std::ostringstream out;
    out << "{\"schema\":\"" << kGameAuxRecordSchema << "\""
        << ",\"version\":" << kGameRecordVersion
        << ",\"game_id\":\"" << json_escape_string(record.game_id) << "\""
        << ",\"ply\":" << record.ply
        << ",\"event_index\":" << record.event_index
        << ",\"event_type\":\"" << json_escape_string(record.event_type) << "\""
        << ",\"actor\":";
    if (record.actor) out << "\"" << player_name(*record.actor) << "\"";
    else out << "null";

    out << ",\"action\":";
    if (!record.action) {
        out << "null";
    } else if (record.action->type == GameAuxActionType::Pass) {
        out << "{\"type\":\"pass\"}";
    } else {
        if (!record.action->move) {
            throw std::invalid_argument("move action requires row/col");
        }
        out << "{\"type\":\"move\",\"row\":" << record.action->move->row
            << ",\"col\":" << record.action->move->col << '}';
    }

    out << ",\"result\":";
    if (!record.result) {
        out << "null";
    } else {
        out << "{\"status\":\"" << json_escape_string(record.result->status) << "\""
            << ",\"reason\":";
        if (record.result->reason) {
            out << "\"" << json_escape_string(*record.result->reason) << "\"";
        } else {
            out << "null";
        }
        out << ",\"detail\":";
        if (record.result->detail) {
            out << "\"" << json_escape_string(*record.result->detail) << "\"";
        } else {
            out << "null";
        }
        out << '}';
    }

    out << ",\"terminal\":";
    if (!record.terminal) {
        out << "null";
    } else {
        out << "{\"winner\":\"" << winner_name(record.terminal->winner) << "\""
            << ",\"black_discs\":" << record.terminal->black_discs
            << ",\"white_discs\":" << record.terminal->white_discs
            << '}';
    }
    // 自動の手にだけ印を書く。通常の手と他の出来事には項目を足さない
    if (record.auto_move) out << ",\"auto_move\":true";
    out << '}';
    return out.str();
}

/*
{
  "責務": { "parse_board_state_record_json": "BoardState の 1 行の JSON を厳密な構文木として読み、スキーマと項目を検証して記録にする" },
  "処理": [
    "JSON を parse_json_strict で構文木にする",
    "schema と version を確かめ、v1 と v2 以外を拒否する",
    "board_size を範囲の検査の後に読み、cells・手番・規則・時間を項目ごとに読む"
  ],
  "引数": { "json": "1 行の BoardState の JSON 文字列" },
  "戻り値": { "BoardStateRecord": "読んだ盤面の記録" },
  "エラー": { "invalid_argument": "JSON として不正、スキーマ・項目の型や範囲が違う時" }
}
*/
BoardStateRecord parse_board_state_record_json(const std::string& json) {
    const JsonValue root = parse_json_strict(json);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("BoardState record must be a JSON object");
    }

    // v1 は標準規則、v2 は規則の識別子を持つ
    const std::uint64_t version = read_uint(root, "version");
    if (read_string(root, "schema") != kBoardStateRecordSchema ||
        (version != kGameRecordVersion && version != kBoardStateRecordVersionV2)) {
        throw std::invalid_argument("unsupported BoardState record schema/version");
    }

    BoardStateRecord record;
    record.game_id = read_string(root, "game_id");
    record.ply = static_cast<std::size_t>(read_uint(root, "ply"));
    // 変換の前に範囲を確かめ、JSON 由来の大きな値の切り捨てを防ぐ
    const std::uint64_t raw_board_size = read_uint(root, "board_size");
    if (!is_valid_board_size(raw_board_size)) {
        throw std::invalid_argument("BoardState board_size must be even and between 4 and 32");
    }
    record.state.board_size = static_cast<std::size_t>(raw_board_size);
    record.state.cells = read_cells(root, record.state.board_size);
    record.state.side_to_move = parse_player(read_string(root, "side_to_move"));
    if (version == kBoardStateRecordVersionV2) {
        const JsonValue& rules = read_object(root, "rules");
        record.state.rules.variant = parse_game_variant(read_string(rules, "variant"));
        const std::uint64_t rules_version = read_uint(rules, "rules_version");
        if (rules_version > std::numeric_limits<std::uint32_t>::max()) {
            throw std::invalid_argument("BoardState rules_version is out of range");
        }
        record.state.rules.rules_version = static_cast<std::uint32_t>(rules_version);
    } else {
        // v1 は標準規則として読む
        record.state.rules = RulesetIdentity{};
    }
    record.state.time = parse_time(read_object(root, "time"));
    return record;
}

/*
{
  "責務": { "parse_game_aux_record_json": "GameAux の 1 行の JSON を厳密な構文木として読み、スキーマと項目を検証して記録にする" },
  "処理": [
    "JSON を parse_json_strict で構文木にする",
    "schema と version を確かめ、必須の項目と任意の項目を型ごとに読む"
  ],
  "引数": { "json": "1 行の GameAux の JSON 文字列" },
  "戻り値": { "GameAuxRecord": "読んだ出来事の記録" },
  "エラー": { "invalid_argument": "JSON として不正、スキーマ・項目の型や値が違う時" }
}
*/
GameAuxRecord parse_game_aux_record_json(const std::string& json) {
    const JsonValue root = parse_json_strict(json);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("GameAux record must be a JSON object");
    }
    if (read_string(root, "schema") != kGameAuxRecordSchema ||
        read_uint(root, "version") != kGameRecordVersion) {
        throw std::invalid_argument("unsupported GameAux record schema/version");
    }

    GameAuxRecord record;
    record.game_id = read_string(root, "game_id");
    record.ply = static_cast<std::size_t>(read_uint(root, "ply"));
    record.event_index = static_cast<std::size_t>(read_uint(root, "event_index"));
    record.event_type = read_string(root, "event_type");
    record.actor = read_optional_player(root, "actor");
    record.action = parse_action(root);
    record.result = parse_result(root);
    record.terminal = parse_terminal(root);
    record.auto_move = read_optional_true_flag(root, "auto_move");
    return record;
}

bool is_known_game_aux_reason(std::string_view reason) noexcept {
    return reason == kAuxReasonIllegalMove ||
           reason == kAuxReasonInvalidAttemptLimit ||
           reason == kAuxReasonAiTimeout ||
           reason == kAuxReasonAiError ||
           reason == kAuxReasonAiCancelled ||
           reason == kAuxReasonPassNotAllowed;
}

bool is_move_event_type(std::string_view event_type) noexcept {
    // Core の受理した指し手（accepted_move）と、外部取り込みの指し手（move）を同じ指し手として扱う
    return event_type == "accepted_move" || event_type == "move";
}

namespace {

/*
{
  "責務": { "find_game_record_violation": "1 game 分の Game Record の時系列と整合性の違反を1つ探し、説明を返す（#149）" },
  "処理": [
    "BoardState は並びが ply 順で、ply が 0 から 1 ずつ増える（初期局面は ply=0）",
    "BoardState の board_size は全件で同じ",
    "指し手（accepted_move・move・pass）は現在の ply の次の ply を持ち、それ以外の出来事は現在の ply を持つ",
    "指し手の ply はそれぞれ BoardState に対応し、最後の BoardState の ply と一致する（GameAux の ply は全て join できる）",
    "GameAux の event_index は 0 から 1 ずつ増え、game_id は全件で同じ",
    "terminal は高々1件で、最後の記録かつ最終局面の ply を持つ",
    "forfeit の直後には terminal が続く",
    "理由コードは既知の値だけ、ai_decision は result を持ち、auto_move は指し手の出来事だけに付く"
  ],
  "引数": { "record": "検査する Game Record（1 game 分）" },
  "戻り値": { "optional<string>": "違反の説明。整合していれば空" },
  "副作用": "なし",
  "補足": "JSON として読めることとは別に、有効な対局履歴であることを検査する（#149）"
}
*/
std::optional<std::string> find_game_record_violation(const GameRecord& record) {
    if (record.game_id.empty()) return "game_id is empty";
    if (record.board_states.empty()) return "BoardState records are missing";

    // BoardState は 0 から順に1ずつ増える。局面の盤面サイズは対局の途中で変えない
    const std::size_t board_size = record.board_states.front().state.board_size;
    for (std::size_t index = 0; index < record.board_states.size(); ++index) {
        const BoardStateRecord& state = record.board_states[index];
        if (state.game_id != record.game_id) return "BoardState game_id differs";
        if (state.ply != index) return "BoardState ply must start at 0 and increase by 1";
        if (state.state.board_size != board_size) return "board_size changes within the game";
    }
    const std::size_t final_ply = record.board_states.back().ply;

    // 指し手と pass は ply を1つ進める。それ以外の出来事は進めた後の現在の ply を持つ
    std::size_t current_ply = 0;
    std::size_t terminal_count = 0;
    for (std::size_t index = 0; index < record.aux_events.size(); ++index) {
        const GameAuxRecord& event = record.aux_events[index];
        if (event.game_id != record.game_id) return "GameAux game_id differs";
        if (event.event_index != index) return "event_index must start at 0 and increase by 1";

        const bool advances = is_move_event_type(event.event_type) || event.event_type == "pass";
        if (advances) {
            if (event.ply != current_ply + 1) return "move or pass ply must follow the previous ply";
            if (event.ply > final_ply) return "move or pass has no BoardState for its ply";
            current_ply = event.ply;
        } else if (event.ply != current_ply) {
            return "event ply must equal the current ply";
        }

        if (event.result && event.result->reason &&
            !is_known_game_aux_reason(*event.result->reason)) {
            return "unknown reason code";
        }
        if (event.event_type == "ai_decision" && !event.result) return "ai_decision requires result";
        // auto_move の印は指し手の出来事だけが持てる
        if (event.auto_move && !is_move_event_type(event.event_type)) {
            return "auto_move is set on a non-move event";
        }

        if (event.event_type == "terminal") {
            // 終局は高々1件で、最後の記録で、最終局面の ply を共有する
            ++terminal_count;
            if (terminal_count > 1) return "terminal appears more than once";
            if (index + 1 != record.aux_events.size()) return "terminal must be the last record";
            if (event.ply != final_ply) return "terminal ply must equal the final position";
        }
        if (event.event_type == "forfeit") {
            // 投了の直後には、必ず終局（terminal）が続く
            if (index + 1 >= record.aux_events.size()) return "forfeit must be followed by terminal";
            if (record.aux_events[index + 1].event_type != "terminal") {
                return "forfeit must be followed by terminal";
            }
        }
    }

    // 最後の BoardState は、ちょうど対応する指し手・pass の数だけ進んだ局面である
    if (current_ply != final_ply) return "BoardState has no matching move or pass";
    return std::nullopt;
}

}  // namespace

/*
{
  "責務": { "validate_game_record": "1 game 分の Game Record が有効な対局履歴かを判定する" },
  "処理": ["find_game_record_violation が違反を返さなければ有効とする"],
  "引数": { "record": "検査する Game Record" },
  "戻り値": { "bool": "有効なら真" },
  "副作用": "なし"
}
*/
bool validate_game_record(const GameRecord& record) {
    return !find_game_record_violation(record).has_value();
}

void write_game_record_jsonl(
    const GameRecord& record,
    std::ostream& board_state_output,
    std::ostream& game_aux_output) {
    if (!validate_game_record(record)) {
        throw std::invalid_argument("Game Record violates ordering or identity invariants");
    }
    for (const auto& state : record.board_states) {
        board_state_output << board_state_record_to_json(state) << '\n';
    }
    for (const auto& event : record.aux_events) {
        game_aux_output << game_aux_record_to_json(event) << '\n';
    }
}

std::vector<GameRecord> read_game_records_jsonl(
    std::istream& board_state_input,
    std::istream& game_aux_input) {
    std::vector<GameRecord> records;
    std::unordered_map<std::string, std::size_t> index_by_id;
    std::string line;

    auto ensure_record = [&](const std::string& game_id) -> GameRecord& {
        const auto found = index_by_id.find(game_id);
        if (found != index_by_id.end()) {
            return records[found->second];
        }
        const std::size_t index = records.size();
        records.push_back(GameRecord{game_id, {}, {}});
        index_by_id.emplace(game_id, index);
        return records.back();
    };

    while (std::getline(board_state_input, line)) {
        if (line.empty()) continue;
        BoardStateRecord state = parse_board_state_record_json(line);
        ensure_record(state.game_id).board_states.push_back(std::move(state));
    }

    while (std::getline(game_aux_input, line)) {
        if (line.empty()) continue;
        GameAuxRecord event = parse_game_aux_record_json(line);
        ensure_record(event.game_id).aux_events.push_back(std::move(event));
    }

    for (const auto& record : records) {
        if (record.board_states.empty()) {
            throw std::invalid_argument(
                "GameAux stream contains game_id without BoardState records");
        }
        // JSON として読めても、対局履歴として不正な記録は取り込まない（#149）
        if (const auto violation = find_game_record_violation(record)) {
            throw std::invalid_argument("Game Record is invalid: " + *violation);
        }
    }
    return records;
}

GameRecord read_game_record_jsonl(
    std::istream& board_state_input,
    std::istream& game_aux_input) {
    std::vector<GameRecord> records =
        read_game_records_jsonl(board_state_input, game_aux_input);
    if (records.size() != 1) {
        throw std::invalid_argument(
            "single Game Record reader requires exactly one game_id");
    }
    return std::move(records.front());
}

GameRecordRecorder::GameRecordRecorder(
    Game& game,
    std::string game_id,
    CoreTimeProvider time_provider)
    : game_(&game),
      time_provider_(std::move(time_provider)) {
    record_.game_id = game_id.empty() ? generate_game_ulid() : std::move(game_id);
    append_board_state(game_->ply());
    listener_id_ = game_->add_event_listener(
        [this](const GameEvent& event) {
            on_event(event);
        });
}

GameRecordRecorder::~GameRecordRecorder() {
    if (game_ != nullptr && listener_id_ != 0) {
        game_->remove_event_listener(listener_id_);
    }
}

const GameRecord& GameRecordRecorder::record() const noexcept {
    return record_;
}

CoreTimeState GameRecordRecorder::current_time() const {
    return time_provider_ ? time_provider_() : CoreTimeState{};
}

void GameRecordRecorder::append_board_state(std::size_t ply) {
    record_.board_states.push_back(BoardStateRecord{
        record_.game_id,
        ply,
        make_core_state(CoreStateView{
            &game_->board(),
            game_->current_player(),
            current_time(),
        }),
    });
}

void GameRecordRecorder::append_aux(
    std::size_t ply,
    std::string event_type,
    std::optional<Player> actor,
    std::optional<GameAuxAction> action,
    std::optional<GameAuxResult> result,
    std::optional<GameResult> terminal) {
    record_.aux_events.push_back(GameAuxRecord{
        record_.game_id,
        ply,
        next_event_index_++,
        std::move(event_type),
        actor,
        std::move(action),
        std::move(result),
        terminal,
    });
}

void GameRecordRecorder::mark_last_move_auto() {
    for (auto it = record_.aux_events.rbegin(); it != record_.aux_events.rend(); ++it) {
        if (is_move_event_type(it->event_type)) {
            it->auto_move = true;
            return;
        }
    }
    throw std::logic_error("no move event to mark as auto_move");
}

void GameRecordRecorder::record_ai_decision(
    std::size_t ply,
    Player actor,
    const AIDecision& decision) {
    switch (decision.kind) {
        case AIDecisionKind::Move:
            // 手の受理と拒否は Core の出来事として既に記録される。二重に書かない
            return;
        case AIDecisionKind::Pass:
            append_aux(
                ply,
                "ai_decision",
                actor,
                pass_action(),
                status_result("rejected", kAuxReasonPassNotAllowed),
                std::nullopt);
            return;
        case AIDecisionKind::Error: {
            GameAuxResult result{"error", kAuxReasonAiError, std::nullopt};
            if (decision.error) result.detail = decision.error->code;
            append_aux(ply, "ai_decision", actor, std::nullopt, std::move(result), std::nullopt);
            return;
        }
        case AIDecisionKind::Timeout:
            append_aux(
                ply,
                "ai_decision",
                actor,
                std::nullopt,
                status_result("timeout", kAuxReasonAiTimeout),
                std::nullopt);
            return;
        case AIDecisionKind::Cancelled:
            append_aux(
                ply,
                "ai_decision",
                actor,
                std::nullopt,
                status_result("cancelled", kAuxReasonAiCancelled),
                std::nullopt);
            return;
    }
}

void GameRecordRecorder::record_forfeit(std::size_t ply, Player loser, std::string reason) {
    if (!is_known_game_aux_reason(reason)) {
        throw std::invalid_argument("forfeit requires a known reason code");
    }
    append_aux(
        ply,
        "forfeit",
        loser,
        std::nullopt,
        status_result("forfeited", std::move(reason)),
        std::nullopt);

    // 投了は相手の勝ちとする。石数は投了時点の盤面から記録する
    GameResult result;
    result.black_discs = game_->board().count(Cell::Black);
    result.white_discs = game_->board().count(Cell::White);
    result.winner = loser == Player::Black ? Winner::White : Winner::Black;
    append_aux(ply, "terminal", std::nullopt, std::nullopt, std::nullopt, result);
}

void GameRecordRecorder::on_event(const GameEvent& event) {
    switch (event.type) {
        case GameEventType::MoveAccepted:
            if (!event.action) {
                throw std::logic_error("accepted move event is missing action");
            }
            append_aux(
                event.ply,
                "accepted_move",
                event.actor,
                move_action(*event.action),
                status_result("accepted"),
                std::nullopt);
            append_board_state(event.ply);
            break;

        case GameEventType::InvalidMove:
            if (!event.action) {
                throw std::logic_error("invalid move event is missing action");
            }
            // 1回の違法な指し手は1件の記録にする。通知は Runtime の event 通知であり、履歴には別に書かない（#151）
            append_aux(
                event.ply,
                "illegal_move",
                event.actor,
                move_action(*event.action),
                status_result("illegal", "illegal_move"),
                std::nullopt);
            break;

        case GameEventType::Pass:
            append_aux(
                event.ply,
                "pass",
                event.actor,
                pass_action(),
                status_result("accepted"),
                std::nullopt);
            append_board_state(event.ply);
            break;

        case GameEventType::Terminal:
            if (!event.terminal_result) {
                throw std::logic_error("terminal event is missing final result");
            }
            append_aux(
                event.ply,
                "terminal",
                std::nullopt,
                std::nullopt,
                std::nullopt,
                event.terminal_result);
            break;
    }
}

}  // namespace kadoka::othello
