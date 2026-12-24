#include "kadoka_othello/custom_opening_seed.hpp"

#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::custom_book {

namespace {

// seed route の対象盤面の一辺（8x8 標準盤のみ）
constexpr std::size_t kSeedBoardSize = 8;

/*
{
  "責務": { "standard_initial_board": "標準の初期局面（中央 4 マス、黒番の手番）を作る" },
  "補足": ["戻り値: Board 8x8 の初期盤面"]
}
*/
Board standard_initial_board() {
    Board board(kSeedBoardSize);
    const std::size_t h = kSeedBoardSize / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    board.set(Position{h, h}, Cell::White);
    return board;
}

/*
{
  "責務": { "parse_coordinate": "座標の文字列（例 d3）を盤面の位置にする。列は a–h、行は 1–8" },
  "補足": ["引数: text 座標の文字列。戻り値: Position 行と列（0 始まり）。エラー: 形式が不正な時 invalid_argument"]
}
*/
Position parse_coordinate(const std::string& text) {
    if (text.size() != 2 || text[0] < 'a' || text[0] > 'h' || text[1] < '1' || text[1] > '8') {
        throw std::invalid_argument("seed route: 座標の形式が不正です: " + text);
    }
    return Position{static_cast<std::size_t>(text[1] - '1'), static_cast<std::size_t>(text[0] - 'a')};
}

/*
{
  "責務": { "coordinate_text": "盤面の位置を座標の文字列にする" },
  "補足": ["引数: position 盤面の位置。戻り値: 列の文字と行の番号（例 d3）"]
}
*/
std::string coordinate_text(Position position) {
    std::string text;
    text += static_cast<char>('a' + static_cast<int>(position.col));
    text += static_cast<char>('1' + static_cast<int>(position.row));
    return text;
}

/*
{
  "責務": { "side_text": "手番を 1 字の表記（B または W）にする" },
  "補足": ["引数: side 手番。戻り値: B か W"]
}
*/
std::string side_text(Player side) {
    return side == Player::Black ? "B" : "W";
}

/*
{
  "責務": { "opposite": "手番を交代する" },
  "補足": ["引数: side 現在の手番。戻り値: 相手の手番"]
}
*/
Player opposite(Player side) {
    return side == Player::Black ? Player::White : Player::Black;
}

/*
{
  "責務": { "hex16": "整数を 16 桁の小文字 16 進数にする（局面の hash の表示用）" },
  "補足": ["引数: value 整数。戻り値: 0 埋めの 16 桁"]
}
*/
std::string hex16(std::uint64_t value) {
    std::ostringstream out;
    out << std::hex;
    out.width(16);
    out.fill('0');
    out << value;
    return out.str();
}

/*
{
  "責務": { "check_known_keys": "JSON オブジェクトに許していないキーが無いことを確かめる（fail closed）" },
  "補足": ["引数: object 検査する JSON 値。allowed 許すキーの集合。where 表示用の場所。エラー: オブジェクトでない時・未知のキーがある時 invalid_argument"]
}
*/
void check_known_keys(const JsonValue& object, const std::set<std::string>& allowed, const char* where) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument(std::string("seed route: オブジェクトであるべき箇所が違います: ") + where);
    }
    for (const auto& kv : object.object) {
        if (allowed.count(kv.first) == 0) {
            throw std::invalid_argument(std::string("seed route: 未知のキーです: ") + where + "." + kv.first);
        }
    }
}

/*
{
  "責務": { "parse_kind": "JSON の文字列を route の種類にする" },
  "補足": ["引数: text entry か branch。戻り値: SeedRouteKind。エラー: 他の文字列の時 invalid_argument"]
}
*/
SeedRouteKind parse_kind(const std::string& text) {
    if (text == "entry") return SeedRouteKind::Entry;
    if (text == "branch") return SeedRouteKind::Branch;
    throw std::invalid_argument("seed route: kind は entry か branch のみです: " + text);
}

/*
{
  "責務": { "parse_side": "JSON の 1 字（B または W）を手番にする" },
  "補足": ["引数: text B か W。戻り値: Player。エラー: 他の文字列の時 invalid_argument"]
}
*/
Player parse_side(const std::string& text) {
    if (text == "B") return Player::Black;
    if (text == "W") return Player::White;
    throw std::invalid_argument("seed route: ai_side は B か W のみです: " + text);
}

/*
{
  "責務": { "parse_rules": "勝敗規則の JSON 値を読む" },
  "補足": ["引数: value rules のオブジェクト。戻り値: RulesetIdentity。エラー: 未知のキー・未知の規則名の時 invalid_argument"]
}
*/
RulesetIdentity parse_rules(const JsonValue& value) {
    check_known_keys(value, {"variant", "rules_version"}, "rules");
    RulesetIdentity rules;
    rules.variant = parse_game_variant(json_string_of(json_member(value, "variant"), "rules.variant"));
    rules.rules_version = static_cast<std::uint32_t>(json_uint64(json_member(value, "rules_version"), "rules.rules_version"));
    return rules;
}

/*
{
  "責務": { "parse_route": "1 件の route の JSON 値を読む（キーの検査を含む）" },
  "補足": ["引数: value route のオブジェクト。戻り値: SeedRoute。エラー: 未知のキー・型の不一致の時 invalid_argument"]
}
*/
SeedRoute parse_route(const JsonValue& value) {
    check_known_keys(value, {"route_id", "kind", "label", "parent_route_id", "ai_side", "transcript"}, "routes[]");
    SeedRoute route;
    route.route_id = json_string_of(json_member(value, "route_id"), "route_id");
    route.kind = parse_kind(json_string_of(json_member(value, "kind"), "kind"));
    route.label = json_string_of(json_member(value, "label"), "label");
    if (const JsonValue* parent = value.find("parent_route_id")) {
        route.parent_route_id = json_string_of(*parent, "parent_route_id");
    }
    route.ai_side = parse_side(json_string_of(json_member(value, "ai_side"), "ai_side"));
    for (const JsonValue& item : json_array_of(json_member(value, "transcript"), "transcript")) {
        route.transcript.push_back(json_string_of(item, "transcript[]"));
    }
    return route;
}

}  // namespace

/*
{
  "責務": { "parse_seed_routes": "seed route 文書の JSON を厳密に読み、replay の検査まで行う（fail closed）（#65）" },
  "処理": ["本文を読み、書式と版を確かめ、validate_seed_routes で整合と replay を検査する"],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "SeedRouteFile": "検査済みの文書" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "書式・型・整合・replay のいずれかが不正な時" }
}
*/
SeedRouteFile parse_seed_routes(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    check_known_keys(root, {"format", "book_id", "board_size", "rules", "provenance", "routes"}, "root");
    if (json_string_of(json_member(root, "format"), "format") != kSeedOpeningRoutesFormat) {
        throw std::invalid_argument("seed route: 未知の書式の版です");
    }
    if (json_uint64(json_member(root, "board_size"), "board_size") != kSeedBoardSize) {
        throw std::invalid_argument("seed route: board_size は 8 のみです");
    }

    SeedRouteFile file;
    file.book_id = json_string_of(json_member(root, "book_id"), "book_id");
    file.rules = parse_rules(json_member(root, "rules"));
    file.provenance = json_string_of(json_member(root, "provenance"), "provenance");
    for (const JsonValue& item : json_array_of(json_member(root, "routes"), "routes")) {
        file.routes.push_back(parse_route(item));
    }
    file.seed_checksum = "sha256:" + sha256_hex(text);

    validate_seed_routes(file);
    return file;
}

/*
{
  "責務": { "replay_route": "route の transcript を初期局面から合法手として replay する（validator の中心）（#65）" },
  "処理": [
    "標準の初期局面から黒番で始める",
    "各座標が盤内で、手番の合法手であることを確かめる。非合法なら拒否する",
    "手ごとに手の前の局面と手番を記録し、手番を交代する"
  ],
  "引数": { "route": "検査する route", "rules": "勝敗規則" },
  "戻り値": { "vector<ReplayStep>": "手ごとの記録" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "座標の形式不正、盤外、非合法手、空の transcript のいずれか" }
}
*/
std::vector<ReplayStep> replay_route(const SeedRoute& route, RulesetIdentity rules) {
    if (route.transcript.empty()) {
        throw std::invalid_argument("seed route: transcript が空です: " + route.route_id);
    }
    std::vector<ReplayStep> steps;
    Board board = standard_initial_board();
    Player side = Player::Black;
    for (std::size_t i = 0; i < route.transcript.size(); ++i) {
        const Position move = parse_coordinate(route.transcript[i]);
        // 手の前の局面を記録してから、合法性を確かめて打つ
        ReplayStep step;
        step.ply = i + 1;
        step.side = side;
        step.move = move;
        step.before = make_position_identity(board, side, rules);
        if (!rules::is_legal_move(board, move, side)) {
            throw std::invalid_argument("seed route: 非合法手です: " + route.route_id + " ply " +
                                        std::to_string(i + 1) + " " + route.transcript[i]);
        }
        if (!rules::apply_move(board, move, side)) {
            throw std::logic_error("seed route: 合法と判定した手を適用できません");
        }
        steps.push_back(std::move(step));
        side = opposite(side);
    }
    return steps;
}

/*
{
  "責務": { "find_seed_route": "route_id で route を探す（回帰 test の単位）（#65）" },
  "引数": { "file": "検査済みの seed route 文書", "route_id": "探す識別子" },
  "戻り値": { "SeedRoute": "見つかった route への参照" },
  "エラー": { "std::invalid_argument": "無い route_id の時" }
}
*/
const SeedRoute& find_seed_route(const SeedRouteFile& file, std::string_view route_id) {
    for (const SeedRoute& route : file.routes) {
        if (route.route_id == route_id) {
            return route;
        }
    }
    throw std::invalid_argument("seed route: 無い route_id です: " + std::string(route_id));
}

/*
{
  "責務": { "build_seed_source_entries": "全 route の各局面を source entry にする。対称形は正準形に寄せ、同じ局面は 1 件にまとめる（#65）" },
  "処理": [
    "各 route を replay し、手の前の局面ごとに正準形の局面と、正準形の座標での固定手を作る",
    "同じ正準形の局面が既にあり固定手が同じなら、lineage_ids に route を足して 1 件のままにする",
    "同じ正準形の局面で固定手が違えば拒否する（seed 同士の衝突）"
  ],
  "引数": { "file": "検査済みの seed route 文書" },
  "戻り値": { "vector<SourceEntry>": "seed_locked の source entry の一覧（entry_id は出現順の連番）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "replay 不正、または合流の固定手が食い違う時" }
}
*/
std::vector<SourceEntry> build_seed_source_entries(const SeedRouteFile& file) {
    std::vector<SourceEntry> entries;
    // 正準形の局面キー → entries の添字
    std::map<std::string, std::size_t> index_by_key;
    for (const SeedRoute& route : file.routes) {
        for (const ReplayStep& step : replay_route(route, file.rules)) {
            // 相手の手は経路をたどるための入力なので、entry にしない
            if (step.side != route.ai_side) {
                continue;
            }
            const CanonicalPositionIdentity canon = canonicalize_position_identity(step.before);
            const Position fixed = map_position_under_symmetry(canon.transform_from_raw, step.move, kSeedBoardSize);
            const std::string key = serialize_position_identity(canon.canonical);

            const auto found = index_by_key.find(key);
            if (found != index_by_key.end()) {
                SourceEntry& existing = entries[found->second];
                if (existing.fixed_move != fixed) {
                    throw std::invalid_argument("seed route: 同じ局面で固定手が食い違います: " + route.route_id +
                                                " ply " + std::to_string(step.ply));
                }
                if (std::find(existing.lineage_ids.begin(), existing.lineage_ids.end(), route.route_id) ==
                    existing.lineage_ids.end()) {
                    existing.lineage_ids.push_back(route.route_id);
                }
                continue;
            }

            SourceEntry entry;
            entry.entry_id = "seed-" + std::to_string(entries.size() + 1);
            entry.position = canon.canonical;
            entry.fixed_move = fixed;
            entry.origin = EntryOrigin::SeedLocked;
            entry.lineage_ids = {route.route_id};
            entry.trust_level = TrustLevel::Manual;
            entry.created_generation = 1;
            index_by_key.emplace(key, entries.size());
            entries.push_back(std::move(entry));
        }
    }
    return entries;
}

/*
{
  "責務": { "validate_seed_routes": "route 文書の整合を検査する。replay と合流の固定手の一致を確かめる（#65）" },
  "処理": [
    "route_id の空と重複を拒否する",
    "branch は親を必ず持ち、親の transcript を接頭辞に持つことを確かめる",
    "各 route を replay_route で検査する",
    "build_seed_source_entries を呼び、同一の正準形の局面で固定手が食い違えば拒否する"
  ],
  "引数": { "file": "検査する seed route 文書" },
  "戻り値": { "なし": "検査が通った時だけ正常に返る" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上記のいずれかに当たった時" }
}
*/
void validate_seed_routes(const SeedRouteFile& file) {
    if (file.book_id.empty()) {
        throw std::invalid_argument("seed route: book_id は空にできません");
    }
    std::set<std::string> ids;
    for (const SeedRoute& route : file.routes) {
        if (route.route_id.empty() || route.label.empty()) {
            throw std::invalid_argument("seed route: route_id と label は空にできません");
        }
        if (!ids.insert(route.route_id).second) {
            throw std::invalid_argument("seed route: route_id が重複しています: " + route.route_id);
        }
        if (route.kind == SeedRouteKind::Branch) {
            if (!route.parent_route_id) {
                throw std::invalid_argument("seed route: branch は親 route を必要とします: " + route.route_id);
            }
            const SeedRoute& parent = find_seed_route(file, *route.parent_route_id);
            if (parent.transcript.size() >= route.transcript.size() ||
                !std::equal(parent.transcript.begin(), parent.transcript.end(), route.transcript.begin())) {
                throw std::invalid_argument("seed route: branch は親の transcript を接頭辞に持つ必要があります: " +
                                            route.route_id);
            }
            if (parent.ai_side != route.ai_side) {
                throw std::invalid_argument("seed route: branch の ai_side は親と同じである必要があります: " +
                                            route.route_id);
            }
        } else if (route.parent_route_id) {
            throw std::invalid_argument("seed route: entry は親 route を持てません: " + route.route_id);
        }
    }
    // 全 route の replay と、合流の固定手の一致を確かめる
    (void)build_seed_source_entries(file);
}

/*
{
  "責務": { "build_seed_runtime_book": "seed route 文書から runtime book を作る（#65）" },
  "処理": [
    "build_seed_source_entries で source entry を作る",
    "見出し（book_id・seed_checksum・規則・盤面サイズ 8）を入れて compile_runtime_book に渡す"
  ],
  "引数": {
    "file": "検査済みの seed route 文書",
    "code_version": "book を作ったコードの版",
    "generation": "世代番号"
  },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "compile の検査に落ちた時" }
}
*/
RuntimeBook build_seed_runtime_book(const SeedRouteFile& file, const std::string& code_version,
                                    std::uint64_t generation) {
    RuntimeBookHeader header;
    header.book_id = file.book_id;
    header.generation = generation;
    header.code_version = code_version;
    header.seed_checksum = file.seed_checksum;
    header.rules = file.rules;
    header.board_sizes = {kSeedBoardSize};
    return compile_runtime_book(std::move(header), build_seed_source_entries(file));
}

/*
{
  "責務": { "format_route_report": "route を人が読む手順と、手ごとの正準局面の hash の表にする（#65）" },
  "処理": [
    "1 行目に route_id・kind・label を書く",
    "手ごとに手数・手番・座標・正準形の局面の hash（16 桁の 16 進数）を 1 行で書く"
  ],
  "引数": { "route": "表にする route", "rules": "勝敗規則" },
  "戻り値": { "string": "改行区切りの表。末尾は改行" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "replay に失敗した時" }
}
*/
std::string format_route_report(const SeedRoute& route, RulesetIdentity rules) {
    std::ostringstream out;
    out << "route=" << route.route_id << " kind=" << (route.kind == SeedRouteKind::Entry ? "entry" : "branch")
        << " label=" << route.label << '\n';
    for (const ReplayStep& step : replay_route(route, rules)) {
        const CanonicalPositionIdentity canon = canonicalize_position_identity(step.before);
        out << "ply=" << step.ply << " side=" << side_text(step.side) << " move=" << coordinate_text(step.move)
            << " position_hash=" << hex16(position_identity_hash(canon.canonical)) << '\n';
    }
    return out.str();
}

/*
{
  "責務": { "format_seed_book_report": "seed book の版（hash と version）を出力する（#65）" },
  "処理": ["book_id・generation・seed_checksum・content_checksum・version の label・entry 数を 1 項目ずつ書く"],
  "引数": { "file": "検査済みの seed route 文書", "book": "file から作った runtime book" },
  "戻り値": { "string": "key=value の行の並び。末尾は改行" },
  "副作用": "なし"
}
*/
std::string format_seed_book_report(const SeedRouteFile& file, const RuntimeBook& book) {
    std::ostringstream out;
    out << "book_id=" << book.header.book_id << '\n';
    out << "generation=" << book.header.generation << '\n';
    out << "seed_checksum=" << file.seed_checksum << '\n';
    out << "content_checksum=" << book.content_checksum << '\n';
    out << "version=" << book_version_label(book) << '\n';
    out << "entries=" << book.entries.size() << '\n';
    return out.str();
}

}  // namespace kadoka::othello::custom_book
