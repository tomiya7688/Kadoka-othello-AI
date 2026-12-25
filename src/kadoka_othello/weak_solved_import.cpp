#include "kadoka_othello/weak_solved_import.hpp"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/teacher_label_dataset.hpp"

namespace kadoka::othello::weak_solved {

namespace {

// 対応する盤の一辺（bitboard_exact の対応範囲に合わせる。10 以上は扱わない）
constexpr std::size_t kSupportedSizes[] = {6, 8};

// 盤の一辺が対応範囲かを返す
bool is_supported_size(std::size_t size) {
    for (const std::size_t supported : kSupportedSizes) {
        if (size == supported) {
            return true;
        }
    }
    return false;
}

/*
{
  "責務": { "require_supported_size": "盤の一辺が対応範囲（6 か 8）かを確かめ、外れていれば拒否する" },
  "引数": { "size": "確かめる一辺" },
  "エラー": { "std::invalid_argument": "対応外の一辺の時" }
}
*/
void require_supported_size(std::size_t size) {
    if (!is_supported_size(size)) {
        throw std::invalid_argument("検証用 book の盤の一辺は 6 か 8 のみ対応します");
    }
}

/*
{
  "責務": { "side_name": "手番を書式用の文字列にする" },
  "引数": { "side": "手番" },
  "戻り値": { "string": "black か white" }
}
*/
std::string side_name(Player side) {
    return side == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "parse_side_name": "書式の文字列を手番へ戻す" },
  "引数": { "text": "black か white" },
  "戻り値": { "Player": "読んだ手番" },
  "エラー": { "std::invalid_argument": "それ以外の文字列の時" }
}
*/
Player parse_side_name(std::string_view text) {
    if (text == "black") {
        return Player::Black;
    }
    if (text == "white") {
        return Player::White;
    }
    throw std::invalid_argument("手番は black か white のみです");
}

/*
{
  "責務": { "origin_name": "ImportOrigin を書式用の文字列にする" },
  "引数": { "origin": "経路" },
  "戻り値": { "string": "self_solved か imported_public_result" }
}
*/
std::string origin_name(ImportOrigin origin) {
    return origin == ImportOrigin::SelfSolved ? "self_solved" : "imported_public_result";
}

/*
{
  "責務": { "parse_origin_name": "書式の文字列を経路へ戻す" },
  "引数": { "text": "self_solved か imported_public_result" },
  "戻り値": { "ImportOrigin": "読んだ経路" },
  "エラー": { "std::invalid_argument": "それ以外の文字列の時" }
}
*/
ImportOrigin parse_origin_name(std::string_view text) {
    if (text == "self_solved") {
        return ImportOrigin::SelfSolved;
    }
    if (text == "imported_public_result") {
        return ImportOrigin::ImportedPublicResult;
    }
    throw std::invalid_argument("origin は self_solved か imported_public_result のみです");
}

/*
{
  "責務": { "position_to_notation": "マスの位置を a1 形式の文字列にする（列は a 起点、行は 1 起点）" },
  "引数": { "position": "マス" },
  "戻り値": { "string": "列の文字と行の数字の2文字" }
}
*/
std::string position_to_notation(Position position) {
    std::string text;
    text.push_back(static_cast<char>('a' + position.col));
    text.push_back(static_cast<char>('1' + position.row));
    return text;
}

/*
{
  "責務": { "notation_to_position": "a1 形式の文字列をマスの位置へ戻す" },
  "処理": ["盤の一辺の範囲外の文字・長さ違いは拒否する"],
  "引数": {
    "text": "a1 形式の文字列",
    "size": "盤の一辺"
  },
  "戻り値": { "Position": "読んだマス" },
  "エラー": { "std::invalid_argument": "形式が不正・盤の外の時" }
}
*/
Position notation_to_position(std::string_view text, std::size_t size) {
    if (text.size() != 2) {
        throw std::invalid_argument("手は a1 形式の2文字です");
    }
    const char column = text[0];
    const char row = text[1];
    if (column < 'a' || column >= static_cast<char>('a' + size)) {
        throw std::invalid_argument("手の列が盤の外です");
    }
    if (row < '1' || row >= static_cast<char>('1' + size)) {
        throw std::invalid_argument("手の行が盤の外です");
    }
    return Position{static_cast<std::size_t>(row - '1'), static_cast<std::size_t>(column - 'a')};
}

/*
{
  "責務": { "position_less": "マスを行優先（row, col）の昇順で比べる。手の集合を決定的に並べるため" },
  "引数": { "lhs": "左", "rhs": "右" },
  "戻り値": { "bool": "lhs が先なら真" }
}
*/
bool position_less(Position lhs, Position rhs) {
    if (lhs.row != rhs.row) {
        return lhs.row < rhs.row;
    }
    return lhs.col < rhs.col;
}

/*
{
  "責務": { "require_int_token": "JSON の数値を、小数・指数の無い整数として読む" },
  "処理": ["数字の字句だけを受け付ける（先頭の - を許す）。字句の形を見るので丸めない"],
  "引数": {
    "value": "JSON の値",
    "what": "項目名（エラー文に使う）"
  },
  "戻り値": { "long long": "読んだ整数" },
  "エラー": { "std::invalid_argument": "数値でない、小数・指数を含む、または int を超える時" }
}
*/
long long require_int_token(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument(std::string(what) + " は数値である必要があります");
    }
    const std::string& token = value.number_token;
    std::size_t index = 0;
    if (!token.empty() && token[0] == '-') {
        index = 1;
    }
    if (index >= token.size()) {
        throw std::invalid_argument(std::string(what) + " は整数である必要があります");
    }
    for (std::size_t i = index; i < token.size(); ++i) {
        if (token[i] < '0' || token[i] > '9') {
            throw std::invalid_argument(std::string(what) + " は整数である必要があります");
        }
    }
    if (token.size() - index > 1 && token[index] == '0') {
        throw std::invalid_argument(std::string(what) + " の先頭に0は書けません");
    }
    const long long parsed = std::stoll(token);
    if (parsed > 2147483647LL || parsed < -2147483647LL) {
        throw std::invalid_argument(std::string(what) + " が範囲外です");
    }
    return parsed;
}

/*
{
  "責務": { "require_field": "JSON オブジェクトから必須の項目を探す" },
  "引数": {
    "object": "探す対象のオブジェクト",
    "key": "項目名"
  },
  "戻り値": { "JsonValue": "見つかった値への参照" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または項目が無い時" }
}
*/
const JsonValue& require_field(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("検証用 book の行はオブジェクトである必要があります");
    }
    const JsonValue* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("必須の項目がありません: " + std::string(key));
    }
    return *found;
}

/*
{
  "責務": { "require_string": "JSON の文字列を読む" },
  "引数": { "value": "JSON の値", "what": "項目名" },
  "戻り値": { "string": "文字列の中身" },
  "エラー": { "std::invalid_argument": "文字列でない時" }
}
*/
std::string require_string(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument(std::string(what) + " は文字列である必要があります");
    }
    return value.string;
}

/*
{
  "責務": { "require_notation_array": "JSON の配列から a1 形式の手の文字列を読む" },
  "引数": { "value": "配列の JSON 値", "what": "項目名" },
  "戻り値": { "vector<string>": "読んだ手の文字列" },
  "エラー": { "std::invalid_argument": "配列でない・文字列でない要素がある時" }
}
*/
std::vector<std::string> require_notation_array(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument(std::string(what) + " は配列である必要があります");
    }
    std::vector<std::string> moves;
    for (const JsonValue& item : value.array) {
        moves.push_back(require_string(item, what));
    }
    return moves;
}

/*
{
  "責務": { "entry_body_json": "検証用 book の entry を checksum を除いた正準の JSON オブジェクトにする" },
  "処理": [
    "項目の順序を固定し、同じ entry なら同じ文字列になるようにする",
    "best_moves と move_values は座標の昇順で書く（entry の並びに依らない）"
  ],
  "引数": { "entry": "書き出す entry" },
  "戻り値": { "string": "閉じ括弧で終わる JSON オブジェクト（checksum を含まない）" },
  "副作用": "なし",
  "補足": ["checksum はこの文字列の fnv1a64 で、読み込み時にも同じ関数で作り直して照合する"]
}
*/
std::string entry_body_json(const VerifiedExactEntry& entry) {
    std::vector<Position> best = entry.best_moves;
    std::sort(best.begin(), best.end(), position_less);
    std::vector<bitboard_exact::BitboardExactMove> values = entry.move_values;
    std::sort(values.begin(), values.end(),
        [](const bitboard_exact::BitboardExactMove& lhs, const bitboard_exact::BitboardExactMove& rhs) {
            return position_less(lhs.move, rhs.move);
        });

    std::ostringstream out;
    out << "{\"format\":" << json_quote(kVerifiedExactBookFormat)
        << ",\"board_size\":" << entry.board_size
        << ",\"board\":" << json_quote(entry.board_text)
        << ",\"side\":" << json_quote(side_name(entry.side))
        << ",\"disc_difference\":" << entry.disc_difference
        << ",\"best_moves\":[";
    for (std::size_t i = 0; i < best.size(); ++i) {
        out << (i == 0 ? "" : ",") << json_quote(position_to_notation(best[i]));
    }
    out << "],\"move_values\":[";
    for (std::size_t i = 0; i < values.size(); ++i) {
        out << (i == 0 ? "" : ",") << "[" << json_quote(position_to_notation(values[i].move))
            << "," << values[i].disc_difference << "]";
    }
    out << "],\"nodes\":" << entry.nodes
        << ",\"origin\":" << json_quote(origin_name(entry.origin))
        << ",\"provenance\":{"
        << "\"source_name\":" << json_quote(entry.provenance.source_name)
        << ",\"source_version\":" << json_quote(entry.provenance.source_version)
        << ",\"license\":" << json_quote(entry.provenance.license)
        << ",\"source_checksum\":" << json_quote(entry.provenance.source_checksum)
        << "},\"verification\":{"
        << "\"engine_id\":" << json_quote(entry.verification.engine_id)
        << ",\"max_nodes\":" << entry.verification.max_nodes
        << ",\"self_verified\":" << (entry.verification.self_verified ? "true" : "false")
        << "}}";
    return out.str();
}

/*
{
  "責務": { "checksum_of_body": "正準の本体から checksum を作る" },
  "引数": { "body": "entry_body_json の結果" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
std::string checksum_of_body(const std::string& body) {
    return fnv1a64_checksum(body);
}

/*
{
  "責務": { "validate_entry": "entry の整合（盤・手・値・最善手）を確かめる。読み込みと書き出しの両方で使う" },
  "処理": [
    "盤の一辺が対応範囲で、盤面の文字列が盤と一致するか確かめる",
    "手番に最善手として与えられた手が合法で、値が石差と一致するか確かめる",
    "move_values の全ての手が合法で、値が石差以下か確かめる",
    "self_solved の時は、最善手の集合が値の最大（石差）の手の集合と一致するか確かめる（全合法手が入っているため）"
  ],
  "引数": { "entry": "確かめる entry" },
  "エラー": { "std::invalid_argument": "整合が取れない時" }
}
*/
void validate_entry(const VerifiedExactEntry& entry) {
    require_supported_size(entry.board_size);
    const Board board = parse_board_text(entry.board_size, entry.board_text);
    if (entry.best_moves.empty()) {
        throw std::invalid_argument("最善手が空の entry は扱えません");
    }
    if (entry.move_values.empty()) {
        throw std::invalid_argument("手の値が空の entry は扱えません");
    }
    std::set<std::pair<std::size_t, std::size_t>> value_moves;
    for (const auto& value : entry.move_values) {
        if (!rules::is_legal_move(board, value.move, entry.side)) {
            throw std::invalid_argument("手の値に非合法手があります");
        }
        if (value.disc_difference > entry.disc_difference) {
            throw std::invalid_argument("手の値が entry の石差を超えています");
        }
        value_moves.insert({value.move.row, value.move.col});
    }
    for (const Position move : entry.best_moves) {
        if (!rules::is_legal_move(board, move, entry.side)) {
            throw std::invalid_argument("最善手が非合法です");
        }
        if (value_moves.count({move.row, move.col}) == 0) {
            throw std::invalid_argument("最善手の値が手の値の一覧にありません");
        }
    }
    if (entry.origin == ImportOrigin::SelfSolved) {
        // 全合法手の値が入っているので、最善手の集合は値の最大の手と一致しなければならない
        std::vector<Position> expected;
        for (const auto& value : entry.move_values) {
            if (value.disc_difference == entry.disc_difference) {
                expected.push_back(value.move);
            }
        }
        std::sort(expected.begin(), expected.end(), position_less);
        std::vector<Position> actual = entry.best_moves;
        std::sort(actual.begin(), actual.end(), position_less);
        if (expected != actual) {
            throw std::invalid_argument("最善手の集合が値の最大の手と一致しません");
        }
    }
}

}  // namespace

std::string fnv1a64_checksum(std::string_view text) {
    // FNV-1a 64bit。改変の検出だけに使う（暗号学的な用途には使わない）
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char ch : text) {
        hash ^= static_cast<std::uint8_t>(ch);
        hash *= 1099511628211ULL;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "fnv1a64:%016llx", static_cast<unsigned long long>(hash));
    return std::string(buffer);
}

Board parse_board_text(std::size_t board_size, std::string_view board_text) {
    require_supported_size(board_size);
    if (board_text.size() != board_size * board_size) {
        throw std::invalid_argument("盤面の文字列の長さが盤の大きさと一致しません");
    }
    Board board(board_size);
    for (std::size_t index = 0; index < board_text.size(); ++index) {
        const Position position{index / board_size, index % board_size};
        switch (board_text[index]) {
            case 'X':
                board.set(position, Cell::Black);
                break;
            case 'O':
                board.set(position, Cell::White);
                break;
            case '-':
                board.set(position, Cell::Empty);
                break;
            default:
                throw std::invalid_argument("盤面の文字は X・O・- のみです");
        }
    }
    return board;
}

std::string board_to_text(const Board& board) {
    std::string text;
    text.reserve(board.size() * board.size());
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Cell cell = board.at(Position{row, col});
            text.push_back(cell == Cell::Black ? 'X' : cell == Cell::White ? 'O' : '-');
        }
    }
    return text;
}

VerifiedExactEntry solve_verified_entry(
    const Board& board,
    Player side,
    std::uint64_t max_nodes) {
    require_supported_size(board.size());
    if (!rules::has_legal_move(board, side)) {
        throw std::invalid_argument("合法手が無い局面は検証用 book に入れません");
    }
    const bitboard_exact::BitboardExactResult result =
        bitboard_exact::solve_root(board, side, max_nodes);
    if (!result.completed) {
        throw std::runtime_error("ノード上限のため完全読みが終わりませんでした（部分結果は使いません）");
    }
    VerifiedExactEntry entry;
    entry.board_size = board.size();
    entry.board_text = board_to_text(board);
    entry.side = side;
    entry.move_values = result.moves;
    // 合法手がある時、最善値は全合法手の値の最大（手番側視点の石差）
    entry.disc_difference = result.moves.front().disc_difference;
    for (const auto& value : result.moves) {
        entry.disc_difference = std::max(entry.disc_difference, value.disc_difference);
    }
    for (const auto& value : result.moves) {
        if (value.disc_difference == entry.disc_difference) {
            entry.best_moves.push_back(value.move);
        }
    }
    std::sort(entry.best_moves.begin(), entry.best_moves.end(), position_less);
    entry.nodes = result.nodes;
    entry.origin = ImportOrigin::SelfSolved;
    entry.provenance = SourceProvenance{
        "kadoka_self_solved", kVerificationEngineId, "not_applicable", ""};
    entry.verification = VerificationRecord{kVerificationEngineId, max_nodes, true};
    entry.checksum = checksum_of_body(entry_body_json(entry));
    validate_entry(entry);
    return entry;
}

ExternalOracleRecord parse_external_oracle_line(std::string_view line) {
    const JsonValue root = parse_json_strict(line);
    const std::string format = require_string(require_field(root, "format"), "format");
    if (format != kExternalOracleFormat) {
        throw std::invalid_argument("外部オラクルの format が対応外です");
    }
    ExternalOracleRecord record;
    const long long size = require_int_token(require_field(root, "board_size"), "board_size");
    if (size != 6 && size != 8) {
        throw std::invalid_argument("外部オラクルの board_size は 6 か 8 のみです");
    }
    record.board_size = static_cast<std::size_t>(size);
    record.board_text = require_string(require_field(root, "board"), "board");
    record.side = parse_side_name(require_string(require_field(root, "side"), "side"));
    record.disc_difference = static_cast<int>(
        require_int_token(require_field(root, "value"), "value"));
    record.best_moves = require_notation_array(require_field(root, "best_moves"), "best_moves");
    record.provenance.source_name = require_string(require_field(root, "source_name"), "source_name");
    record.provenance.source_version = require_string(require_field(root, "source_version"), "source_version");
    record.provenance.license = require_string(require_field(root, "license"), "license");
    record.provenance.source_checksum = fnv1a64_checksum(line);
    // 石差の範囲は盤の大きさから決まる（空きを含む盤の全マス以下）
    const int cells = static_cast<int>(record.board_size * record.board_size);
    if (record.disc_difference < -cells || record.disc_difference > cells) {
        throw std::invalid_argument("外部オラクルの value が盤の範囲外です");
    }
    return record;
}

VerifiedExactEntry import_external_oracle(
    const ExternalOracleRecord& record,
    const ImportOptions& options) {
    if (record.provenance.source_name.empty() || record.provenance.source_version.empty()) {
        throw std::invalid_argument("出所の source_name と source_version は空にできません");
    }
    if (record.provenance.license.empty()) {
        throw std::invalid_argument("外部の入力には license の記録が必要です");
    }
    const Board board = parse_board_text(record.board_size, record.board_text);
    if (record.best_moves.empty()) {
        throw std::invalid_argument("最善手が空の外部結果は取り込めません");
    }
    std::vector<Position> best;
    for (const std::string& notation : record.best_moves) {
        const Position move = notation_to_position(notation, record.board_size);
        if (!rules::is_legal_move(board, move, record.side)) {
            throw std::invalid_argument("外部結果の最善手が非合法です");
        }
        best.push_back(move);
    }
    std::sort(best.begin(), best.end(), position_less);
    if (std::adjacent_find(best.begin(), best.end()) != best.end()) {
        throw std::invalid_argument("外部結果の最善手に重複があります");
    }

    VerifiedExactEntry entry;
    entry.board_size = record.board_size;
    entry.board_text = record.board_text;
    entry.side = record.side;
    entry.disc_difference = record.disc_difference;
    entry.best_moves = best;
    entry.origin = ImportOrigin::ImportedPublicResult;
    entry.provenance = record.provenance;
    if (options.self_verify) {
        const bitboard_exact::BitboardExactResult self =
            bitboard_exact::solve_root(board, record.side, options.max_nodes);
        if (!self.completed) {
            throw std::runtime_error("ノード上限のため自前の完全読みで検証できませんでした");
        }
        int self_best = self.moves.empty() ? 0 : self.moves.front().disc_difference;
        for (const auto& value : self.moves) {
            self_best = std::max(self_best, value.disc_difference);
        }
        std::vector<Position> self_best_moves;
        for (const auto& value : self.moves) {
            if (value.disc_difference == self_best) {
                self_best_moves.push_back(value.move);
            }
        }
        std::sort(self_best_moves.begin(), self_best_moves.end(), position_less);
        if (self_best != record.disc_difference || self_best_moves != best) {
            throw std::runtime_error("外部結果と自前の完全読みが一致しません");
        }
        entry.move_values = self.moves;
        entry.nodes = self.nodes;
        entry.verification = VerificationRecord{kVerificationEngineId, options.max_nodes, true};
    } else {
        // 検証していない値は、最善手の値だけを記録する（他の手の値は作らない）
        for (const Position move : best) {
            entry.move_values.push_back(bitboard_exact::BitboardExactMove{move, record.disc_difference});
        }
        entry.nodes = 0;
        entry.verification = VerificationRecord{"none", 0, false};
    }
    entry.checksum = checksum_of_body(entry_body_json(entry));
    validate_entry(entry);
    return entry;
}

std::string verified_entry_to_json(const VerifiedExactEntry& entry) {
    validate_entry(entry);
    const std::string body = entry_body_json(entry);
    // 閉じ括弧の前に checksum を足す
    return body.substr(0, body.size() - 1) + ",\"checksum\":" + json_quote(checksum_of_body(body)) + "}";
}

VerifiedExactEntry verified_entry_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    const std::string format = require_string(require_field(root, "format"), "format");
    if (format != kVerifiedExactBookFormat) {
        throw std::invalid_argument("検証用 book の format が対応外です");
    }
    VerifiedExactEntry entry;
    const long long size = require_int_token(require_field(root, "board_size"), "board_size");
    if (size != 6 && size != 8) {
        throw std::invalid_argument("検証用 book の board_size は 6 か 8 のみです");
    }
    entry.board_size = static_cast<std::size_t>(size);
    entry.board_text = require_string(require_field(root, "board"), "board");
    entry.side = parse_side_name(require_string(require_field(root, "side"), "side"));
    entry.disc_difference = static_cast<int>(
        require_int_token(require_field(root, "disc_difference"), "disc_difference"));
    for (const std::string& notation :
         require_notation_array(require_field(root, "best_moves"), "best_moves")) {
        entry.best_moves.push_back(notation_to_position(notation, entry.board_size));
    }
    const JsonValue& values = require_field(root, "move_values");
    if (values.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("move_values は配列である必要があります");
    }
    for (const JsonValue& pair : values.array) {
        if (pair.kind != JsonValue::Kind::Array || pair.array.size() != 2) {
            throw std::invalid_argument("move_values の要素は [手, 値] である必要があります");
        }
        const Position move = notation_to_position(
            require_string(pair.array[0], "move_values の手"), entry.board_size);
        const int value = static_cast<int>(require_int_token(pair.array[1], "move_values の値"));
        entry.move_values.push_back(bitboard_exact::BitboardExactMove{move, value});
    }
    entry.nodes = json_uint64(require_field(root, "nodes"), "nodes");
    entry.origin = parse_origin_name(require_string(require_field(root, "origin"), "origin"));

    const JsonValue& provenance = require_field(root, "provenance");
    entry.provenance.source_name = require_string(require_field(provenance, "source_name"), "source_name");
    entry.provenance.source_version = require_string(require_field(provenance, "source_version"), "source_version");
    entry.provenance.license = require_string(require_field(provenance, "license"), "license");
    entry.provenance.source_checksum = require_string(require_field(provenance, "source_checksum"), "source_checksum");

    const JsonValue& verification = require_field(root, "verification");
    entry.verification.engine_id = require_string(require_field(verification, "engine_id"), "engine_id");
    entry.verification.max_nodes = json_uint64(require_field(verification, "max_nodes"), "max_nodes");
    const JsonValue& verified = require_field(verification, "self_verified");
    if (verified.kind != JsonValue::Kind::Bool) {
        throw std::invalid_argument("self_verified は真偽値である必要があります");
    }
    entry.verification.self_verified = verified.boolean;

    entry.checksum = require_string(require_field(root, "checksum"), "checksum");
    validate_entry(entry);
    // 読んだ内容から本体を作り直し、記録された checksum と一致するか確かめる
    if (checksum_of_body(entry_body_json(entry)) != entry.checksum) {
        throw std::invalid_argument("検証用 book の checksum が一致しません（内容が改変されています）");
    }
    return entry;
}

TeacherLabel to_teacher_label(const VerifiedExactEntry& entry, std::string label_id) {
    if (label_id.empty()) {
        throw std::invalid_argument("教師ラベルの label_id は空にできません");
    }
    validate_entry(entry);
    const Board board = parse_board_text(entry.board_size, entry.board_text);

    TeacherLabel label;
    label.label_id = std::move(label_id);
    label.game_id = "verified_exact:" + entry.board_text + ":" + side_name(entry.side);
    std::size_t stones = board.count(Cell::Black) + board.count(Cell::White);
    label.ply = stones >= 4 ? stones - 4 : 0;
    label.board_size = entry.board_size;
    label.quality = TeacherQuality::T0Exact;
    label.exact = true;

    std::vector<Position> best = entry.best_moves;
    std::sort(best.begin(), best.end(), position_less);
    label.teacher_best_set = best;
    label.selected_move = best.front();

    ScoreValue score;
    score.value = static_cast<double>(entry.disc_difference);
    score.semantic = ScoreSemantic::DiscDifference;
    score.perspective = ScorePerspective::SideToMove;
    score.certainty = ScoreCertainty::Exact;
    score.scale_id = kExactDiscScaleId;
    label.best_value = score;
    label.final_disc_difference = entry.disc_difference;

    // 手の値を、値の降順（同点は座標順）で rank を付けて候補にする
    std::vector<bitboard_exact::BitboardExactMove> values = entry.move_values;
    std::sort(values.begin(), values.end(),
        [](const bitboard_exact::BitboardExactMove& lhs, const bitboard_exact::BitboardExactMove& rhs) {
            if (lhs.disc_difference != rhs.disc_difference) {
                return lhs.disc_difference > rhs.disc_difference;
            }
            return position_less(lhs.move, rhs.move);
        });
    for (std::size_t index = 0; index < values.size(); ++index) {
        TeacherLabelCandidate candidate;
        candidate.move = values[index].move;
        candidate.engine_count = 1;
        candidate.value = static_cast<double>(values[index].disc_difference);
        candidate.regret = static_cast<double>(entry.disc_difference - values[index].disc_difference);
        candidate.rank = index + 1;
        label.candidates.push_back(candidate);
    }

    const CanonicalFamily family = make_canonical_family(
        make_position_identity(board, entry.side, RulesetIdentity{}));
    return with_canonical_position(std::move(label), family);
}

std::string verified_book_to_jsonl(const std::vector<VerifiedExactEntry>& entries) {
    // 盤の一辺の混在と、同じ盤面・手番の重複を確かめる（book は1つの board-size identity に限る）
    std::set<std::string> seen;
    std::string text;
    for (const VerifiedExactEntry& entry : entries) {
        if (entry.board_size != entries.front().board_size) {
            throw std::invalid_argument("検証用 book の盤の一辺が混在しています（6x6 と 8x8 を混ぜない）");
        }
        if (!seen.insert(side_name(entry.side) + ":" + entry.board_text).second) {
            throw std::invalid_argument("検証用 book に同じ盤面・手番の entry が重複しています");
        }
        text += verified_entry_to_json(entry);
        text += '\n';
    }
    return text;
}

std::vector<VerifiedExactEntry> verified_book_from_jsonl(std::string_view text) {
    std::vector<VerifiedExactEntry> entries;
    std::set<std::string> seen;
    std::size_t begin = 0;
    while (begin <= text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = text.substr(begin, end - begin);
        if (!line.empty()) {
            VerifiedExactEntry entry = verified_entry_from_json(line);
            if (!entries.empty() && entry.board_size != entries.front().board_size) {
                throw std::invalid_argument("検証用 book の盤の一辺が混在しています");
            }
            if (!seen.insert(side_name(entry.side) + ":" + entry.board_text).second) {
                throw std::invalid_argument("検証用 book に同じ盤面・手番の entry が重複しています");
            }
            entries.push_back(std::move(entry));
        }
        if (end == text.size()) {
            break;
        }
        begin = end + 1;
    }
    return entries;
}

void write_verified_book_file(const std::string& path, const std::vector<VerifiedExactEntry>& entries) {
    namespace fs = std::filesystem;
    // 既存の内容を上書きしない
    if (fs::exists(path)) {
        throw std::runtime_error("検証用 book の書き出し先に同名のファイルがあります（上書きしません）");
    }
    const std::string text = verified_book_to_jsonl(entries);
    const std::string temp_path = path + ".tmp";
    {
        std::ofstream out(temp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("検証用 book の一時ファイルを開けませんでした");
        }
        out << text;
        out.flush();
        if (!out) {
            out.close();
            std::error_code ignored;
            fs::remove(temp_path, ignored);
            throw std::runtime_error("検証用 book の一時ファイルへの書き込みに失敗しました");
        }
    }
    std::error_code error;
    fs::rename(temp_path, path, error);
    if (error) {
        std::error_code ignored;
        fs::remove(temp_path, ignored);
        throw std::runtime_error("検証用 book の一時ファイルを正式な名前へ置けませんでした");
    }
}

BookRegressionReport check_verified_book_regression(
    const std::vector<VerifiedExactEntry>& entries,
    std::uint64_t max_nodes) {
    BookRegressionReport report;
    for (const VerifiedExactEntry& entry : entries) {
        ++report.checked;
        const std::string label = entry.board_text + ":" + side_name(entry.side);
        try {
            const Board board = parse_board_text(entry.board_size, entry.board_text);
            // 記録の値・最善手を、自前の完全読みで解き直して照合する
            const VerifiedExactEntry solved = solve_verified_entry(board, entry.side, max_nodes);
            if (solved.disc_difference != entry.disc_difference || solved.best_moves != entry.best_moves) {
                report.failures.push_back(label + ": 記録の石差または最善手の集合が完全読みと一致しません");
                continue;
            }
            ++report.passed;
        } catch (const std::exception& error) {
            report.failures.push_back(label + ": 再検証できませんでした（" + error.what() + "）");
        }
    }
    return report;
}

TeacherLabelDatasetEntries make_verified_teacher_split(
    const std::vector<VerifiedExactEntry>& entries,
    const std::string& dataset_prefix,
    const std::string& created_at,
    const FamilySplitRule& rule) {
    if (entries.empty()) {
        throw std::invalid_argument("教師ラベルにする検証用 entry が空です");
    }
    if (dataset_prefix.empty()) {
        throw std::invalid_argument("派生 Dataset Entry の接頭辞は空にできません");
    }
    const std::string license = entries.front().provenance.license;
    std::vector<TeacherLabel> labels;
    labels.reserve(entries.size());
    for (std::size_t index = 0; index < entries.size(); ++index) {
        const VerifiedExactEntry& entry = entries[index];
        if (entry.board_size != entries.front().board_size) {
            throw std::invalid_argument("検証用 book の盤の一辺が混在しています（6x6 と 8x8 を混ぜない）");
        }
        if (entry.provenance.license != license) {
            throw std::invalid_argument("検証用 book の出所のライセンスが entry 間で違います");
        }
        labels.push_back(to_teacher_label(entry, dataset_prefix + "-label-" + std::to_string(index)));
    }

    // 親の Dataset Entry は、全 entry の game_id を持つ（局面単位の game_id を派生の元にする）
    DatasetEntry parent;
    parent.dataset_id = dataset_prefix + "-source";
    parent.usage = DatasetUsage::Training;
    parent.provenance.source_type = "weak_solved_import";
    parent.provenance.board_size = entries.front().board_size;
    parent.provenance.created_at = created_at;
    parent.provenance.license = license;
    for (const TeacherLabel& label : labels) {
        parent.provenance.game_ids.push_back(label.game_id);
    }
    return make_family_split_teacher_datasets(
        parent,
        dataset_prefix + "-train",
        dataset_prefix + "-validation",
        "weak_solved_import",
        created_at,
        labels,
        rule);
}

}  // namespace kadoka::othello::weak_solved
