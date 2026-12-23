#include "simple_learning/path_history.hpp"

#include <cstddef>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::simple_learning {

namespace {

/*
{
  "責務": { "player_name": "側を JSON 上の名前（black / white）にする" },
  "引数": { "player": "側" },
  "戻り値": { "string_view": "black か white" }
}
*/
std::string_view player_name(Player player) {
    return player == Player::Black ? "black" : "white";
}

/*
{
  "責務": { "parse_player_name": "JSON の文字列から側を読む" },
  "引数": { "name": "black か white の文字列" },
  "戻り値": { "Player": "対応する側" },
  "エラー": { "invalid_argument": "black と white 以外の時" }
}
*/
Player parse_player_name(const std::string& name) {
    if (name == "black") {
        return Player::Black;
    }
    if (name == "white") {
        return Player::White;
    }
    throw std::invalid_argument("path history の側は black か white でなければならない: " + name);
}

/*
{
  "責務": { "fnv_byte": "1 バイトを FNV-1a の状態に流す" },
  "引数": {
    "hash": "FNV-1a の状態（更新される）",
    "value": "流す 1 バイト"
  },
  "副作用": "hash を更新する"
}
*/
void fnv_byte(std::uint64_t& hash, std::uint8_t value) {
    hash ^= static_cast<std::uint64_t>(value);
    hash *= 0x100000001b3ULL;
}

/*
{
  "責務": { "fnv_u64": "64 bit の値をリトルエンディアンの 8 バイトとして流す（環境のバイト順に依らない）" },
  "引数": {
    "hash": "FNV-1a の状態（更新される）",
    "value": "流す値"
  },
  "副作用": "hash を更新する"
}
*/
void fnv_u64(std::uint64_t& hash, std::uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        fnv_byte(hash, static_cast<std::uint8_t>((value >> shift) & 0xffU));
    }
}

/*
{
  "責務": { "fnv_step": "経路の 1 手を同一性の計算に流す（pass の有無・行・列）" },
  "引数": {
    "hash": "FNV-1a の状態（更新される）",
    "step": "流す 1 手"
  },
  "副作用": "hash を更新する"
}
*/
void fnv_step(std::uint64_t& hash, const PathStep& step) {
    fnv_byte(hash, step.pass ? 1 : 0);
    fnv_u64(hash, static_cast<std::uint64_t>(step.position.row));
    fnv_u64(hash, static_cast<std::uint64_t>(step.position.col));
}

}  // namespace

PathHistoryRecord make_empty_path_history(std::size_t board_size, Player root_side) {
    // 盤面の一辺が受理できない値なら例外にする（square_cell_count と同じ判定）
    if (!is_valid_board_size(board_size)) {
        throw std::invalid_argument("path history の盤面の一辺は偶数で 4 以上 32 以下でなければならない");
    }
    PathHistoryRecord record;
    record.board_size = board_size;
    record.root_side = root_side;
    return record;
}

void validate_path_history(const PathHistoryRecord& record) {
    if (!is_valid_board_size(record.board_size)) {
        throw std::invalid_argument("path history の盤面の一辺は偶数で 4 以上 32 以下でなければならない");
    }
    for (const PathStep& step : record.steps) {
        if (step.pass) {
            // pass は座標を持たないので、{0, 0} 以外は表現として不正
            if (step.position != Position{0, 0}) {
                throw std::invalid_argument("pass の座標は {0, 0} でなければならない");
            }
            continue;
        }
        if (step.position.row >= record.board_size || step.position.col >= record.board_size) {
            throw std::invalid_argument("着手の座標が盤面の外にある");
        }
    }
}

Player step_player(const PathHistoryRecord& record, std::size_t index) {
    // 添字が偶数なら根の手番、奇数なら相手。pass も 1 手として交互の規則に含める
    return index % 2 == 0 ? record.root_side : opponent(record.root_side);
}

std::size_t path_ply(const PathHistoryRecord& record) {
    return record.steps.size();
}

std::size_t path_pass_count(const PathHistoryRecord& record) {
    std::size_t count = 0;
    for (const PathStep& step : record.steps) {
        if (step.pass) {
            ++count;
        }
    }
    return count;
}

void append_path_step(PathHistoryRecord& record, const PathStep& step) {
    // 追加後の経路を先に作って確かめ、問題があれば元の経路を変えない
    PathHistoryRecord next = record;
    next.steps.push_back(step);
    validate_path_history(next);
    record = std::move(next);
}

std::vector<PathStep> path_view(const PathHistoryRecord& record, const RouteIdentityOptions& options) {
    if (options.view == PathViewKind::kFull) {
        return record.steps;
    }
    // 直近 N 手。N が経路より長ければ全手を使う
    const std::size_t total = record.steps.size();
    const std::size_t count = options.last_n < total ? options.last_n : total;
    return std::vector<PathStep>(
        record.steps.end() - static_cast<std::ptrdiff_t>(count),
        record.steps.end());
}

Board replay_path_history(const PathHistoryRecord& record, const Board& start) {
    validate_path_history(record);
    if (start.size() != record.board_size) {
        throw std::invalid_argument("開始局面の一辺が path history の board_size と一致しない");
    }
    Board board = start;
    for (std::size_t index = 0; index < record.steps.size(); ++index) {
        const PathStep& step = record.steps[index];
        const Player player = step_player(record, index);
        if (step.pass) {
            // pass は、その側に合法手が無い時だけ正しい
            if (rules::has_legal_move(board, player)) {
                throw std::invalid_argument("合法手がある側は pass できない");
            }
            continue;
        }
        if (!rules::is_legal_move(board, step.position, player)) {
            throw std::invalid_argument("非合法な着手がある");
        }
        rules::apply_move(board, step.position, player);
    }
    return board;
}

std::string serialize_path_history(const PathHistoryRecord& record) {
    validate_path_history(record);
    std::string out;
    out += "{\"schema\":" + json_quote(kPathHistorySchemaV1);
    out += ",\"board_size\":" + std::to_string(record.board_size);
    out += ",\"root_side\":" + json_quote(player_name(record.root_side));
    out += ",\"steps\":[";
    for (std::size_t index = 0; index < record.steps.size(); ++index) {
        const PathStep& step = record.steps[index];
        if (index > 0) {
            out += ",";
        }
        out += "{\"player\":" + json_quote(player_name(step_player(record, index)));
        if (step.pass) {
            out += ",\"pass\":true}";
        } else {
            out += ",\"pass\":false,\"row\":" + std::to_string(step.position.row);
            out += ",\"col\":" + std::to_string(step.position.col) + "}";
        }
    }
    out += "]}";
    return out;
}

PathHistoryRecord parse_path_history(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    const std::string& schema = json_string_of(json_member(root, "schema"), "schema");
    // 版が違うものは読まない（将来の版を黙って読み違えないため）
    if (schema != kPathHistorySchemaV1) {
        throw std::invalid_argument("知らない path history の版です: " + schema);
    }

    PathHistoryRecord record;
    const std::uint64_t board_size = json_uint64(json_member(root, "board_size"), "board_size");
    if (!is_valid_board_size(board_size)) {
        throw std::invalid_argument("path history の盤面の一辺が不正です");
    }
    record.board_size = static_cast<std::size_t>(board_size);
    record.root_side = parse_player_name(json_string_of(json_member(root, "root_side"), "root_side"));

    const std::vector<JsonValue>& steps = json_array_of(json_member(root, "steps"), "steps");
    record.steps.reserve(steps.size());
    for (std::size_t index = 0; index < steps.size(); ++index) {
        const JsonValue& item = steps[index];
        // 手番は根の手番と偶奇から決まる。書かれた手番が違えば、交互の規則に反するので拒否する
        const Player written = parse_player_name(json_string_of(json_member(item, "player"), "player"));
        if (written != step_player(record, index)) {
            throw std::invalid_argument("path history の手番が交互になっていない");
        }
        const JsonValue& pass = json_member(item, "pass");
        if (pass.kind != JsonValue::Kind::Bool) {
            throw std::invalid_argument("pass は真偽値でなければならない");
        }
        PathStep step;
        step.pass = pass.boolean;
        if (!step.pass) {
            step.position.row = static_cast<std::size_t>(json_uint64(json_member(item, "row"), "row"));
            step.position.col = static_cast<std::size_t>(json_uint64(json_member(item, "col"), "col"));
        }
        record.steps.push_back(step);
    }
    validate_path_history(record);
    return record;
}

std::uint64_t route_identity(const PathHistoryRecord& record, const RouteIdentityOptions& options) {
    constexpr std::uint64_t kFnvOffset = 0xcbf29ce484222325ULL;
    std::uint64_t hash = kFnvOffset;
    fnv_u64(hash, static_cast<std::uint64_t>(record.board_size));
    fnv_byte(hash, record.root_side == Player::Black ? 1 : 2);

    const std::vector<PathStep> view = path_view(record, options);
    fnv_u64(hash, static_cast<std::uint64_t>(view.size()));
    for (const PathStep& step : view) {
        fnv_step(hash, step);
    }
    return hash;
}

RouteIdentityHook make_route_identity_hook(const RouteIdentityOptions& options) {
    // 見方は値で持つ。呼び出し元の変数が後で変わっても、この hook の結果は変わらない
    return [options](const PathHistoryRecord& record) { return route_identity(record, options); };
}

}  // namespace kadoka::othello::simple_learning
