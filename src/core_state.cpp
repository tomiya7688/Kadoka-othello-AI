#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/board_size.hpp"

#include <cstdint>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "variant_name": "勝敗規則の種類を JSON 用の文字列にする" },
  "引数": { "variant": "変換する規則の種類" },
  "戻り値": { "string_view": "standard または misere" }
}
*/
std::string_view variant_name(GameVariant variant) noexcept {
    return variant == GameVariant::Misere ? "misere" : "standard";
}

/*
{
  "責務": { "parse_variant": "JSON の文字列から勝敗規則の種類を復元する" },
  "引数": { "value": "standard または misere" },
  "戻り値": { "GameVariant": "復元した規則の種類" },
  "エラー": { "invalid_argument": "未知の規則名" }
}
*/
GameVariant parse_variant(std::string_view value) {
    if (value == "standard") return GameVariant::Standard;
    if (value == "misere") return GameVariant::Misere;
    throw std::invalid_argument("unsupported game variant");
}

const char* player_name(Player player) noexcept {
    return player == Player::Black ? "black" : "white";
}

Player parse_player(std::string_view value) {
    if (value == "black") return Player::Black;
    if (value == "white") return Player::White;
    throw std::invalid_argument("core state side_to_move must be black or white");
}

/*
{
  "責務": { "require_member": "JSON オブジェクトから必須のキーの値を取り出す" },
  "処理": [
    "親がオブジェクトでなければ拒否する",
    "キーが無ければ拒否する"
  ],
  "引数": {
    "object": "探す先の JSON 値",
    "key": "取り出すキー名"
  },
  "戻り値": { "JsonValue": "キーに対応する値への参照" },
  "エラー": { "invalid_argument": "親がオブジェクトでない、またはキーが無い" }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("core state field parent is not an object");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("core state missing field: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "read_string_field": "必須の文字列フィールドを読む" },
  "引数": {
    "object": "探す先の JSON オブジェクト",
    "key": "文字列のキー名"
  },
  "戻り値": { "string": "文字列の値" },
  "エラー": { "invalid_argument": "キーが無い、または文字列でない" }
}
*/
std::string read_string_field(const JsonValue& object, std::string_view key) {
    const JsonValue& value = require_member(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("core state field is not a string: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "uint_from_token": "数値の字句を符号なし整数として読む（小数・指数・符号を拒否する）" },
  "引数": {
    "value": "数値の JSON 値",
    "key": "エラー表示に使うキー名"
  },
  "戻り値": { "uint64_t": "読んだ整数" },
  "エラー": { "invalid_argument": "数値でない、整数でない、または64bitを超える" }
}
*/
std::uint64_t uint_from_token(const JsonValue& value, std::string_view key) {
    const std::string& token = value.number_token;
    if (value.kind != JsonValue::Kind::Number || token.empty()) {
        throw std::invalid_argument("core state field is not an unsigned integer: " + std::string(key));
    }
    std::uint64_t result = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') {
            throw std::invalid_argument("core state field is not an unsigned integer: " + std::string(key));
        }
        const std::uint64_t digit = static_cast<std::uint64_t>(c - '0');
        if (result > (std::numeric_limits<std::uint64_t>::max() - digit) / 10) {
            throw std::invalid_argument("core state field is out of range: " + std::string(key));
        }
        result = result * 10 + digit;
    }
    return result;
}

/*
{
  "責務": { "read_uint_field": "必須の符号なし整数フィールドを読む" },
  "引数": {
    "object": "探す先の JSON オブジェクト",
    "key": "整数のキー名"
  },
  "戻り値": { "uint64_t": "読んだ整数" },
  "エラー": { "invalid_argument": "キーが無い、または整数でない" }
}
*/
std::uint64_t read_uint_field(const JsonValue& object, std::string_view key) {
    return uint_from_token(require_member(object, key), key);
}

/*
{
  "責務": { "read_optional_uint_field": "時間フィールドを読む。null なら未設定を表す" },
  "引数": {
    "object": "time オブジェクト",
    "key": "時間のキー名"
  },
  "戻り値": { "optional<uint64_t>": "残り時間（ms）。null なら nullopt" },
  "エラー": { "invalid_argument": "キーが無い、または整数でも null でもない" }
}
*/
std::optional<std::uint64_t> read_optional_uint_field(const JsonValue& object, std::string_view key) {
    const JsonValue& value = require_member(object, key);
    if (value.kind == JsonValue::Kind::Null) return std::nullopt;
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("core state time field must be unsigned integer or null");
    }
    return uint_from_token(value, key);
}

/*
{
  "責務": { "read_cells": "盤面の石の配列を読み、board_size の二乗と一致することを確かめる" },
  "処理": [
    "cells が配列であることを確認する",
    "各要素を 0・1・2 のいずれかの整数として読む",
    "要素数が board_size の二乗と一致することを確認する"
  ],
  "引数": {
    "object": "盤面を持つ JSON オブジェクト（ルート）",
    "board_size": "盤面の一辺"
  },
  "戻り値": { "vector<Cell>": "行優先の石の列" },
  "エラー": { "invalid_argument": "配列でない、要素が 0・1・2 でない、または長さが一致しない" }
}

/*
{
  "責務": { "read_cells": "JSON の cells 配列を読み、盤面のマス数と長さが一致することを確かめる" },
  "処理": [
    "cells が配列でなければ拒否する",
    "各要素を 0・1・2 の整数として読み、マスの列に追加する",
    "読んだ要素数が一辺の二乗と一致するか確かめる"
  ],
  "引数": {
    "object": "ルートの JSON オブジェクト",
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
std::vector<Cell> read_cells(const JsonValue& object, std::size_t board_size) {
    const JsonValue& array = require_member(object, "cells");
    if (array.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("core state cells must be an array");
    }

    // マス数は一辺から範囲を確かめて求める（乗算の overflow を防ぐ）
    const std::size_t expected = square_cell_count(board_size);
    std::vector<Cell> cells;
    cells.reserve(expected);
    for (const JsonValue& item : array.array) {
        const std::uint64_t value = uint_from_token(item, "cells");
        if (item.kind != JsonValue::Kind::Number || value > 2) {
            throw std::invalid_argument("core state cell must be 0, 1 or 2");
        }
        cells.push_back(static_cast<Cell>(value));
    }

    if (cells.size() != expected) {
        throw std::invalid_argument("core state cells length does not match board_size");
    }
    return cells;
}

void write_optional_uint(std::ostringstream& out, const std::optional<std::uint64_t>& value) {
    if (value) out << *value;
    else out << "null";
}

/*
{
  "責務": { "serialize": "盤面・手番・時間を指定の形式の JSON 文字列にする" },
  "処理": [
    "cells の長さが board_size の二乗と一致することを確認する",
    "format・盤面・手番を書き出す",
    "rules が指定されていれば規則の識別子を書き出す（v2 のみ）",
    "時間を書き出す"
  ],
  "引数": {
    "format": "書き出す形式名（v1 または v2）",
    "board_size": "盤面の一辺",
    "cells": "盤面の石の列（行優先）",
    "side_to_move": "手番",
    "time": "残り時間",
    "rules": "規則の識別子。v1 では nullptr"
  },
  "戻り値": { "string": "JSON 文字列" },
  "エラー": { "invalid_argument": "cells の長さが board_size と一致しない" }
}
*/
std::string serialize(
    std::string_view format,
    std::size_t board_size,
    const std::vector<Cell>& cells,
    Player side_to_move,
    const CoreTimeState& time,
    const RulesetIdentity* rules) {
    if (cells.size() != square_cell_count(board_size)) {
        throw std::invalid_argument("core state cells length does not match board_size");
    }

    std::ostringstream out;
    out << "{\"format\":\"" << format << "\""
        << ",\"board_size\":" << board_size
        << ",\"cells\":[";
    for (std::size_t i = 0; i < cells.size(); ++i) {
        if (i) out << ',';
        out << static_cast<int>(cells[i]);
    }
    out << "],\"side_to_move\":\"" << player_name(side_to_move) << "\""
        << "";
    if (rules != nullptr) {
        out << ",\"rules\":{\"variant\":\"" << variant_name(rules->variant) << "\""
            << ",\"rules_version\":" << rules->rules_version << '}';
    }
    out << ",\"time\":{\"black_remaining_ms\":";
    write_optional_uint(out, time.black_remaining_ms);
    out << ",\"white_remaining_ms\":";
    write_optional_uint(out, time.white_remaining_ms);
    out << ",\"move_limit_ms\":";
    write_optional_uint(out, time.move_limit_ms);
    out << "}}";
    return out.str();
}

}  // namespace

/*
{
  "責務": { "game_variant_name": "勝敗規則の種類を JSON 用の文字列にする" },
  "引数": { "variant": "変換する規則の種類" },
  "戻り値": { "string_view": "standard または misere" }
}
*/
std::string_view game_variant_name(GameVariant variant) noexcept {
    return variant_name(variant);
}

/*
{
  "責務": { "parse_game_variant": "JSON の文字列から勝敗規則の種類を復元する" },
  "引数": { "value": "standard または misere" },
  "戻り値": { "GameVariant": "復元した規則の種類" },
  "エラー": { "invalid_argument": "未知の規則名" }
}
*/
GameVariant parse_game_variant(std::string_view value) {
    return parse_variant(value);
}

/*
{
  "責務": { "make_core_state": "盤面・手番・時間・規則から、保存用の CoreState を作る" },
  "処理": [
    "盤面が無ければ拒否する",
    "盤面の一辺とマスの石を行優先で写す"
  ],
  "引数": { "view": "保存元の盤面・手番・時間・規則" },
  "戻り値": { "CoreState": "保存用の状態" },
  "エラー": { "invalid_argument": "盤面が null" },
  "補足": [
    "盤面は Board の生成時に寸法を検証済みなので、マス数は square_cell_count で求めて確保する"
  ]
}
*/
CoreState make_core_state(const CoreStateView& view) {
    if (view.board == nullptr) {
        throw std::invalid_argument("core state requires board");
    }
    CoreState state;
    state.board_size = view.board->size();
    state.side_to_move = view.side_to_move;
    state.time = view.time;
    state.rules = view.rules;
    state.cells.reserve(square_cell_count(state.board_size));
    for (std::size_t row = 0; row < state.board_size; ++row) {
        for (std::size_t col = 0; col < state.board_size; ++col) {
            state.cells.push_back(view.board->at({row, col}));
        }
    }
    return state;
}

/*
{
  "責務": { "board_from_core_state": "保存用の CoreState から盤面を復元する" },
  "処理": [
    "マス数が一辺の二乗と一致するか確かめる（一辺が受理範囲外なら square_cell_count が拒否する）",
    "盤面を作り、行優先の石の列を写す"
  ],
  "引数": { "state": "復元元の保存用の状態" },
  "戻り値": { "Board": "復元した盤面" },
  "エラー": { "invalid_argument": "一辺が受理範囲外、またはマス数が一辺の二乗と違う" }
}
*/
Board board_from_core_state(const CoreState& state) {
    if (state.cells.size() != square_cell_count(state.board_size)) {
        throw std::invalid_argument("core state cells length does not match board_size");
    }
    Board board(state.board_size);
    for (std::size_t row = 0; row < state.board_size; ++row) {
        for (std::size_t col = 0; col < state.board_size; ++col) {
            board.set({row, col}, state.cells[row * state.board_size + col]);
        }
    }
    return board;
}

std::string core_state_to_json(const CoreStateView& view) {
    const CoreState state = make_core_state(view);
    return core_state_to_json(state);
}

/*
{
  "責務": { "core_state_to_json(CoreState)": "状態を v1 形式の JSON にする" },
  "処理": [
    "ミゼールの状態は v1 で表せないため拒否する",
    "規則の識別子を含めない v1 形式で書き出す"
  ],
  "引数": { "state": "書き出す状態" },
  "戻り値": { "string": "kadoka.core_state.v1 形式の JSON" },
  "エラー": { "invalid_argument": "規則が Standard 以外の状態を v1 で書こうとした" }
}
*/
std::string core_state_to_json(const CoreState& state) {
    // v1 はミゼールを表せないため、規則が Standard 以外なら v1 への書き出しを禁止する
    if (state.rules.variant != GameVariant::Standard) {
        throw std::invalid_argument("misere core state cannot be written as v1");
    }
    return serialize(kCoreStateFormat, state.board_size, state.cells, state.side_to_move, state.time, nullptr);
}

/*
{
  "責務": { "core_state_v2_to_json(CoreStateView)": "盤面を作り、規則の識別子を含む v2 形式の JSON にする" },
  "引数": { "view": "書き出す盤面・手番・時間・規則" },
  "戻り値": { "string": "kadoka.core_state.v2 形式の JSON" }
}
*/
/*
{
  "責務": { "core_state_protocol_json": "外部 AI へ送る状態の JSON を作る。標準規則は従来の v1、それ以外は v2 にする" },
  "処理": [
    "規則が標準なら v1 で書き出す（既存の外部 AI との互換を保つ）",
    "規則が標準以外なら v2 で書き出す（v1 では規則が失われるため）"
  ],
  "引数": { "view": "外部 AI へ送る盤面・手番・時間・規則" },
  "戻り値": { "string": "kadoka.core_state.v1 または v2 の JSON" }
}
*/
std::string core_state_protocol_json(const CoreStateView& view) {
    if (view.rules.variant == GameVariant::Standard) {
        return core_state_to_json(view);
    }
    return core_state_v2_to_json(view);
}

/*
{
  "責務": { "core_state_v2_to_json": "規則の識別子を含む v2 形式の JSON を作る" },
  "引数": { "view": "書き出す盤面・手番・時間・規則" },
  "戻り値": { "string": "kadoka.core_state.v2 形式の JSON" }
}
*/
std::string core_state_v2_to_json(const CoreStateView& view) {
    return core_state_v2_to_json(make_core_state(view));
}

/*
{
  "責務": { "core_state_v2_to_json(CoreState)": "状態を規則の識別子付きの v2 形式の JSON にする" },
  "引数": { "state": "書き出す状態" },
  "戻り値": { "string": "kadoka.core_state.v2 形式の JSON" }
}
*/
std::string core_state_v2_to_json(const CoreState& state) {
    return serialize(kCoreStateFormatV2, state.board_size, state.cells, state.side_to_move, state.time, &state.rules);
}

/*
{
  "責務": { "migrate_core_state_v1_to_v2": "v1 の状態を v2 として扱うため、規則を標準に明示する" },
  "引数": { "state": "v1 から読み込んだ状態" },
  "戻り値": { "CoreState": "規則が Standard・版1 の状態" }
}
*/
CoreState migrate_core_state_v1_to_v2(CoreState state) {
    // v1 は標準ルールだけを表す。版は既定の1とする
    state.rules = RulesetIdentity{};
    return state;
}

/*
{
  "責務": { "parse_core_state_json": "JSON 文字列を厳密に構文解析し、盤面・手番・時間・規則を CoreState に復元する" },
  "処理": [
    "parse_json_strict で構文を検証し、ルートがオブジェクトであることを確かめる",
    "format を読み、v1 または v2 以外を拒否する",
    "board_size・cells・side_to_move・time を型付きで読み、盤面の整合性を確かめる",
    "v2 の場合は rules を必須として読み、v1 の場合は標準規則として扱う",
    "余分なキーは無視する（前方互換のため）"
  ],
  "引数": { "json": "core state の JSON 文字列" },
  "戻り値": { "CoreState": "復元した状態" },
  "エラー": { "invalid_argument": "JSON として不正、形式が未知、または型・範囲・必須項目が不正な時" },
  "補足": [
    "キーの検索は構文木のルート直下・time 直下・rules 直下に限る。文字列の中身や入れ子の同名キーには一致しない",
    "同じキーが重複するオブジェクトは parse_json_strict が拒否する"
  ]
}
*/
CoreState parse_core_state_json(std::string_view json) {
    const JsonValue root = parse_json_strict(json);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("core state root must be an object");
    }

    const std::string format = read_string_field(root, "format");
    const bool is_v2 = format == kCoreStateFormatV2;
    if (format != kCoreStateFormat && !is_v2) {
        throw std::invalid_argument("unsupported core state format");
    }

    CoreState state;
    // 変換の前に範囲を確かめ、JSON 由来の大きな値の切り捨てを防ぐ
    const std::uint64_t raw_board_size = read_uint_field(root, "board_size");
    if (!is_valid_board_size(raw_board_size)) {
        throw std::invalid_argument("core state board_size must be even and between 4 and 32");
    }
    state.board_size = static_cast<std::size_t>(raw_board_size);
    state.cells = read_cells(root, state.board_size);
    state.side_to_move = parse_player(read_string_field(root, "side_to_move"));

    const JsonValue& time = require_member(root, "time");
    if (time.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("core state field is not an object: time");
    }
    state.time.black_remaining_ms = read_optional_uint_field(time, "black_remaining_ms");
    state.time.white_remaining_ms = read_optional_uint_field(time, "white_remaining_ms");
    state.time.move_limit_ms = read_optional_uint_field(time, "move_limit_ms");

    if (is_v2) {
        // v2 は規則の識別子を必ず持つ
        const JsonValue& rules = require_member(root, "rules");
        if (rules.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("core state field is not an object: rules");
        }
        state.rules.variant = parse_variant(read_string_field(rules, "variant"));
        state.rules.rules_version = static_cast<std::uint32_t>(read_uint_field(rules, "rules_version"));
    } else {
        // v1 は標準ルールとして読む（互換層。v1 のミゼール表現は存在しない）
        state.rules = RulesetIdentity{};
    }
    return state;
}

}  // namespace kadoka::othello
