#include "kadoka_othello/custom_opening_book.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::custom_book {

namespace {

// 文字列を sha256:<hex> の形の checksum にする
std::string sha256_tagged(const std::string& text) {
    Sha256Hasher hasher;
    hasher.update(reinterpret_cast<const unsigned char*>(text.data()), text.size());
    return "sha256:" + hasher.finish_hex();
}

// JSON 文字列の中で使えるように引用符で囲む
std::string quote(const std::string& value) {
    return json_quote(value);
}

// 盤面サイズ・手番・石の配置が有効かを確かめ、盤面を作る
Board board_from_identity(const PositionIdentity& identity) {
    if (!is_supported_board_size(identity.board_size)) {
        throw std::invalid_argument("custom book: 対応していない盤面サイズです");
    }
    const std::size_t n = identity.board_size;
    if (identity.board.size() != n * n) {
        throw std::invalid_argument("custom book: 盤面の石数が盤面サイズと一致しません");
    }
    Board board(n);
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const char ch = identity.board[r * n + c];
            Cell cell = Cell::Empty;
            if (ch == 'B') {
                cell = Cell::Black;
            } else if (ch == 'W') {
                cell = Cell::White;
            } else if (ch != '.') {
                throw std::invalid_argument("custom book: 盤面に不正な文字があります");
            }
            board.set(Position{r, c}, cell);
        }
    }
    return board;
}

// 手番を JSON 用の 1 文字にする
std::string side_text(Player side) {
    if (side == Player::Black) return "B";
    if (side == Player::White) return "W";
    throw std::invalid_argument("custom book: 手番が不正です");
}

// JSON の 1 文字から手番を読む
Player side_from_text(const std::string& text) {
    if (text == "B") return Player::Black;
    if (text == "W") return Player::White;
    throw std::invalid_argument("custom book: 手番の文字が不正です");
}

// 盤面サイズ・手番・盤面・規則が、対応する局面と一致して正準形であることを確かめる。
// 固定手の盤内・合法性も確かめ、違反なら例外にする
void check_entry(const PositionIdentity& position, Position fixed_move,
                 const std::string& entry_id, const RuntimeBookHeader& header) {
    if (entry_id.empty()) {
        throw std::invalid_argument("custom book: entry_id が空です");
    }
    if (!(position.rules.variant == header.rules.variant &&
          position.rules.rules_version == header.rules.rules_version)) {
        throw std::invalid_argument("custom book: entry の規則が book の規則と一致しません");
    }
    if (std::find(header.board_sizes.begin(), header.board_sizes.end(), position.board_size) ==
        header.board_sizes.end()) {
        throw std::invalid_argument("custom book: entry の盤面サイズが book の対象外です");
    }
    // 正準形であること。canonicalize しても変わらないことを要求する
    const CanonicalPositionIdentity canon = canonicalize_position_identity(position);
    if (canon.canonical.board != position.board ||
        canon.canonical.side_to_move != position.side_to_move) {
        throw std::invalid_argument("custom book: entry の局面が正準形ではありません");
    }
    const Board board = board_from_identity(position);
    if (fixed_move.row >= position.board_size || fixed_move.col >= position.board_size) {
        throw std::invalid_argument("custom book: 固定手が盤外です");
    }
    if (!rules::is_legal_move(board, fixed_move, position.side_to_move)) {
        throw std::invalid_argument("custom book: 固定手が正準形の局面で合法ではありません");
    }
}

// 見出しの値を検査する
void check_header(const RuntimeBookHeader& header) {
    if (header.book_id.empty() || header.code_version.empty()) {
        throw std::invalid_argument("custom book: book_id と code_version は空にできません");
    }
    if (header.board_sizes.empty()) {
        throw std::invalid_argument("custom book: board_sizes が空です");
    }
    for (std::size_t i = 0; i < header.board_sizes.size(); ++i) {
        if (!is_supported_board_size(header.board_sizes[i])) {
            throw std::invalid_argument("custom book: 対応していない盤面サイズです");
        }
        if (i > 0 && header.board_sizes[i] <= header.board_sizes[i - 1]) {
            throw std::invalid_argument("custom book: board_sizes は昇順で重複なしにしてください");
        }
    }
}

// source entry を監査用の決定的な文字列にする（source_checksum の入力）
std::string source_text(const std::vector<SourceEntry>& source) {
    std::vector<std::string> lines;
    for (const auto& e : source) {
        std::ostringstream line;
        line << serialize_position_identity(e.position) << "|" << e.entry_id << "|"
             << e.fixed_move.row << "," << e.fixed_move.col << "|" << entry_origin_name(e.origin)
             << "|" << trust_level_name(e.trust_level) << "|" << e.created_generation << "|"
             << e.parent_book_version << "|" << e.analysis_ref.value_or("") << "|"
             << e.supersedes.value_or("") << "|";
        for (const auto& id : e.lineage_ids) line << id << ",";
        lines.push_back(line.str());
    }
    std::sort(lines.begin(), lines.end());
    std::string text;
    for (const auto& l : lines) text += l + "\n";
    return text;
}

// JSON の数値を非負の整数として読む
std::uint64_t uint_of(const JsonValue* v, const char* name) {
    if (v == nullptr || v->kind != JsonValue::Kind::Number || v->number < 0.0 ||
        std::floor(v->number) != v->number) {
        throw std::invalid_argument(std::string("custom book: 整数の項目が不正です: ") + name);
    }
    return static_cast<std::uint64_t>(v->number);
}

// JSON の文字列を読む
std::string string_of(const JsonValue* v, const char* name) {
    if (v == nullptr || v->kind != JsonValue::Kind::String) {
        throw std::invalid_argument(std::string("custom book: 文字列の項目が不正です: ") + name);
    }
    return v->string;
}

// JSON の文字列配列を読む
std::vector<std::string> strings_of(const JsonValue* v, const char* name) {
    if (v == nullptr || v->kind != JsonValue::Kind::Array) {
        throw std::invalid_argument(std::string("custom book: 配列の項目が不正です: ") + name);
    }
    std::vector<std::string> out;
    for (const auto& item : v->array) {
        if (item.kind != JsonValue::Kind::String) {
            throw std::invalid_argument(std::string("custom book: 配列の要素が不正です: ") + name);
        }
        out.push_back(item.string);
    }
    return out;
}

// 本文（content_checksum を除く JSON オブジェクト）を固定の順序で作る
std::string body_text(const RuntimeBook& book) {
    const auto& h = book.header;
    std::ostringstream out;
    out << "{\"format\":" << quote(kCustomOpeningBookFormat) << ",\"header\":{";
    out << "\"book_id\":" << quote(h.book_id) << ",";
    out << "\"generation\":" << h.generation << ",";
    out << "\"code_version\":" << quote(h.code_version) << ",";
    out << "\"seed_checksum\":" << quote(h.seed_checksum) << ",";
    out << "\"source_checksum\":" << quote(h.source_checksum) << ",";
    out << "\"parent_book_version\":" << quote(h.parent_book_version) << ",";
    out << "\"rules\":{\"variant\":" << quote(std::string(game_variant_name(h.rules.variant)))
        << ",\"rules_version\":" << h.rules.rules_version << "},";
    out << "\"board_sizes\":[";
    for (std::size_t i = 0; i < h.board_sizes.size(); ++i) {
        out << (i == 0 ? "" : ",") << h.board_sizes[i];
    }
    out << "]},\"entries\":[";
    bool first = true;
    for (const auto& [key, entry] : book.entries) {
        out << (first ? "" : ",") << "\n{\"key\":" << quote(key)
            << ",\"board_size\":" << entry.position.board_size
            << ",\"side\":" << quote(side_text(entry.position.side_to_move))
            << ",\"board\":" << quote(entry.position.board)
            << ",\"fixed_move\":[" << entry.fixed_move.row << "," << entry.fixed_move.col << "]"
            << ",\"entry_id\":" << quote(entry.entry_id) << ",\"lineage_ids\":[";
        for (std::size_t i = 0; i < entry.lineage_ids.size(); ++i) {
            out << (i == 0 ? "" : ",") << quote(entry.lineage_ids[i]);
        }
        out << "]}";
        first = false;
    }
    out << "]}";
    return out.str();
}

}  // namespace

/*
{
  "責務": { "is_supported_board_size": "定石 book が対象とする盤面の一辺（6・8・10）かを返す（#284）" },
  "引数": { "board_size": "盤面の一辺" },
  "戻り値": { "bool": "6・8・10 のいずれかなら true" },
  "副作用": "なし"
}
*/
bool is_supported_board_size(std::size_t board_size) noexcept {
    return board_size == 6 || board_size == 8 || board_size == 10;
}

/*
{
  "責務": { "entry_origin_name": "EntryOrigin を書式用の snake_case 文字列にする" },
  "引数": { "origin": "経路" },
  "戻り値": { "string": "seed_locked または promoted" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string entry_origin_name(EntryOrigin origin) {
    switch (origin) {
        case EntryOrigin::SeedLocked: return "seed_locked";
        case EntryOrigin::Promoted: return "promoted";
    }
    throw std::invalid_argument("custom book: 未知の entry origin です");
}

/*
{
  "責務": { "trust_level_name": "TrustLevel を書式用の snake_case 文字列にする" },
  "引数": { "trust": "信頼の段階" },
  "戻り値": { "string": "manual・searched・exact のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string trust_level_name(TrustLevel trust) {
    switch (trust) {
        case TrustLevel::Manual: return "manual";
        case TrustLevel::Searched: return "searched";
        case TrustLevel::Exact: return "exact";
    }
    throw std::invalid_argument("custom book: 未知の trust level です");
}

/*
{
  "責務": { "make_runtime_position_key": "盤面・手番・規則から、book の局面キーになる正準形の文字列を作る（#284）" },
  "処理": [
    "make_position_identity で局面の同一性を作る",
    "canonicalize_position_identity で正準形にする",
    "serialize_position_identity で文字列にする"
  ],
  "引数": { "board": "盤面", "side_to_move": "手番", "rules": "勝敗規則" },
  "戻り値": { "string": "局面キー。手順・時間・経路は含まない" },
  "副作用": "なし"
}
*/
std::string make_runtime_position_key(const Board& board, Player side_to_move,
                                      RulesetIdentity rules) {
    const PositionIdentity identity = make_position_identity(board, side_to_move, rules);
    return serialize_position_identity(canonicalize_position_identity(identity).canonical);
}

/*
{
  "責務": { "compile_runtime_book": "source entry から runtime book を決定的に作る。不正な entry が 1 つでもあれば例外にする（#284）" },
  "処理": [
    "見出しを検査する",
    "各 entry の局面を検査する（正準形・盤面サイズ・規則・固定手の盤内と合法性）",
    "局面キーと entry_id の重複を拒否する（seed_locked の衝突を含む）",
    "source の決定的な文字列から source_checksum を作る",
    "本文から content_checksum を計算する"
  ],
  "引数": { "header": "見出し（source_checksum は作り直す）", "source": "source entry の一覧" },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "見出しが不正、盤面が対応外、非正準、非合法、キー・entry_id の重複のいずれか" }
}
*/
RuntimeBook compile_runtime_book(RuntimeBookHeader header, const std::vector<SourceEntry>& source) {
    check_header(header);
    RuntimeBook book;
    std::set<std::string> ids;
    for (const auto& e : source) {
        check_entry(e.position, e.fixed_move, e.entry_id, header);
        if (!ids.insert(e.entry_id).second) {
            throw std::invalid_argument("custom book: entry_id が重複しています");
        }
        const std::string key = serialize_position_identity(e.position);
        if (book.entries.count(key) != 0) {
            throw std::invalid_argument("custom book: 局面キーが重複しています（seed 衝突を含む）");
        }
        book.entries[key] = RuntimeEntry{e.position, e.fixed_move, e.entry_id, e.lineage_ids};
    }
    header.source_checksum = sha256_tagged(source_text(source));
    book.header = header;
    book.content_checksum = compute_content_checksum(book);
    return book;
}

/*
{
  "責務": { "compute_content_checksum": "runtime book の本文（content_checksum を除く）の sha256 を返す（#284）" },
  "処理": ["本文を固定の書式の文字列にし、sha256 で hex にする"],
  "引数": { "book": "runtime book" },
  "戻り値": { "string": "sha256:<64桁の小文字 16 進数>" },
  "副作用": "なし",
  "補足": ["同じ内容なら再 build しても同じ値になる。版の文字列より優先して同一性を判定する"]
}
*/
std::string compute_content_checksum(const RuntimeBook& book) {
    return sha256_tagged(body_text(book));
}

/*
{
  "責務": { "serialize_runtime_book": "runtime book を kadoka.custom_opening_book.v1 の JSON 文字列にする" },
  "処理": ["本文の末尾に content_checksum を付ける"],
  "引数": { "book": "runtime book" },
  "戻り値": { "string": "JSON 文字列" },
  "副作用": "なし"
}
*/
std::string serialize_runtime_book(const RuntimeBook& book) {
    const std::string body = body_text(book);
    // 本文は 1 つの JSON オブジェクトなので、末尾の } の前に checksum を足す
    return body.substr(0, body.size() - 1) + ",\"content_checksum\":" +
           quote(compute_content_checksum(book)) + "}\n";
}

/*
{
  "責務": { "parse_runtime_book": "JSON 文字列から runtime book を読み、全体を検査する（fail closed）（#284）" },
  "処理": [
    "厳密な JSON として読み、format が kadoka.custom_opening_book.v1 であることを確認する",
    "見出しの型と値を確認する",
    "各 entry の局面キーを盤面・手番・盤面サイズから作り直し、記録されたキーと一致することを確認する（board/side mismatch）",
    "固定手が盤内・合法であることを確認する",
    "本文から checksum を計算し直して content_checksum と一致することを確認する"
  ],
  "引数": { "text": "JSON 文字列" },
  "戻り値": { "RuntimeBook": "検査済みの runtime book" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "形式の不一致・未知の版・型不正・キー不一致・非合法手・checksum 不一致のいずれか" }
}
*/
RuntimeBook parse_runtime_book(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("custom book: 最上位はオブジェクトである必要があります");
    }
    if (string_of(root.find("format"), "format") != kCustomOpeningBookFormat) {
        throw std::invalid_argument("custom book: 未知の format または版です");
    }

    const JsonValue* hv = root.find("header");
    if (hv == nullptr || hv->kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("custom book: header がありません");
    }
    RuntimeBookHeader header;
    header.book_id = string_of(hv->find("book_id"), "book_id");
    header.generation = uint_of(hv->find("generation"), "generation");
    header.code_version = string_of(hv->find("code_version"), "code_version");
    header.seed_checksum = string_of(hv->find("seed_checksum"), "seed_checksum");
    header.source_checksum = string_of(hv->find("source_checksum"), "source_checksum");
    header.parent_book_version = string_of(hv->find("parent_book_version"), "parent_book_version");
    const JsonValue* rv = hv->find("rules");
    if (rv == nullptr || rv->kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("custom book: rules がありません");
    }
    header.rules.variant = parse_game_variant(string_of(rv->find("variant"), "variant"));
    header.rules.rules_version = static_cast<std::uint32_t>(uint_of(rv->find("rules_version"), "rules_version"));
    const JsonValue* sizes = hv->find("board_sizes");
    if (sizes == nullptr || sizes->kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("custom book: board_sizes がありません");
    }
    for (const auto& s : sizes->array) {
        header.board_sizes.push_back(static_cast<std::size_t>(uint_of(&s, "board_sizes")));
    }
    check_header(header);

    RuntimeBook book;
    book.header = header;
    const JsonValue* ev = root.find("entries");
    if (ev == nullptr || ev->kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("custom book: entries がありません");
    }
    for (const auto& item : ev->array) {
        if (item.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("custom book: entry がオブジェクトではありません");
        }
        PositionIdentity position;
        position.rules = header.rules;
        position.board_size = static_cast<std::size_t>(uint_of(item.find("board_size"), "board_size"));
        position.side_to_move = side_from_text(string_of(item.find("side"), "side"));
        position.board = string_of(item.find("board"), "board");
        const JsonValue* mv = item.find("fixed_move");
        if (mv == nullptr || mv->kind != JsonValue::Kind::Array || mv->array.size() != 2) {
            throw std::invalid_argument("custom book: fixed_move が不正です");
        }
        const Position fixed_move{static_cast<std::size_t>(uint_of(&mv->array[0], "fixed_move")),
                                  static_cast<std::size_t>(uint_of(&mv->array[1], "fixed_move"))};
        const std::string entry_id = string_of(item.find("entry_id"), "entry_id");
        const std::string key = string_of(item.find("key"), "key");
        check_entry(position, fixed_move, entry_id, header);
        // 記録された局面キーが、盤面・手番・盤面サイズから作り直した値と一致しなければ拒否する
        if (serialize_position_identity(position) != key) {
            throw std::invalid_argument("custom book: 局面キーが盤面・手番と一致しません");
        }
        if (book.entries.count(key) != 0) {
            throw std::invalid_argument("custom book: 局面キーが重複しています");
        }
        book.entries[key] = RuntimeEntry{position, fixed_move, entry_id, strings_of(item.find("lineage_ids"), "lineage_ids")};
    }

    // 本文の checksum を計算し直し、記録された値と一致することを確かめる
    const std::string stored = string_of(root.find("content_checksum"), "content_checksum");
    book.content_checksum = stored;
    if (compute_content_checksum(book) != stored) {
        throw std::invalid_argument("custom book: content_checksum が一致しません");
    }
    return book;
}

/*
{
  "責務": { "inverse_symmetry": "対称変換の逆変換を返す（正準形の手を元の盤面へ戻すのに使う）（#285）" },
  "引数": { "symmetry": "対称変換" },
  "戻り値": { "BoardSymmetry": "逆変換。Rotate90 と Rotate270 は互いに逆、その他は自分自身" },
  "副作用": "なし"
}
*/
BoardSymmetry inverse_symmetry(BoardSymmetry symmetry) noexcept {
    switch (symmetry) {
        case BoardSymmetry::Rotate90: return BoardSymmetry::Rotate270;
        case BoardSymmetry::Rotate270: return BoardSymmetry::Rotate90;
        default: return symmetry;
    }
}

/*
{
  "責務": { "lookup_runtime_book": "盤面と手番から正準形を作り、runtime book を引いて元の盤面の手へ戻す（stateless）（#285）" },
  "処理": [
    "盤面・手番・規則から局面キーを作る（時間・履歴は入力に含まれない）",
    "局面キーで entry を引く。無ければ miss",
    "固定手を正準形から元の盤面の座標へ逆変換する",
    "元の盤面で合法なら hit、非合法なら illegal を返す"
  ],
  "引数": { "book": "検査済みの runtime book（変更しない）", "board": "現在の盤面", "side_to_move": "手番", "rules": "勝敗規則" },
  "戻り値": { "CustomLookupResult": "参照結果" },
  "副作用": "なし（stateless）",
  "エラー": { "std::invalid_argument": "盤面サイズが対応外の時" }
}
*/
CustomLookupResult lookup_runtime_book(const RuntimeBook& book, const Board& board,
                                       Player side_to_move, RulesetIdentity rules) {
    if (!is_supported_board_size(board.size())) {
        throw std::invalid_argument("custom book: 対応していない盤面サイズです");
    }
    const PositionIdentity raw = make_position_identity(board, side_to_move, rules);
    const CanonicalPositionIdentity canon = canonicalize_position_identity(raw);

    CustomLookupResult result;
    result.transform = canon.transform_from_raw;
    const auto it = book.entries.find(serialize_position_identity(canon.canonical));
    if (it == book.entries.end()) {
        result.kind = CustomLookupKind::Miss;
        return result;
    }

    // 正準形の手を、元の盤面の座標へ戻す
    result.move = map_position_under_symmetry(inverse_symmetry(canon.transform_from_raw),
                                              it->second.fixed_move, board.size());
    result.entry_id = it->second.entry_id;
    result.lineage_ids = it->second.lineage_ids;
    const bool legal = board.in_bounds(result.move) && rules::is_legal_move(board, result.move, side_to_move);
    result.kind = legal ? CustomLookupKind::Hit : CustomLookupKind::Illegal;
    return result;
}

/*
{
  "責務": { "book_version_label": "runtime book の版を対局ログ・モデル metadata に残す文字列にする（#64）" },
  "処理": ["book_id・generation・content_checksum を連結して返す"],
  "引数": { "book": "検査済みの runtime book" },
  "戻り値": { "string": "<book_id>@g<generation>#<content_checksum>" },
  "副作用": "なし"
}
*/
std::string book_version_label(const RuntimeBook& book) {
    return book.header.book_id + "@g" + std::to_string(book.header.generation) + "#" + book.content_checksum;
}

/*
{
  "責務": { "require_pinned_version": "読み込んだ book の content_checksum が固定した値と一致することを確かめる（#64）" },
  "処理": ["content_checksum を expected と比べ、違えば例外にする"],
  "引数": {
    "book": "検査済みの runtime book",
    "expected_content_checksum": "固定した content_checksum"
  },
  "戻り値": { "なし": "一致した時だけ正常に返る" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "checksum が一致しない時" }
}
*/
void require_pinned_version(const RuntimeBook& book, std::string_view expected_content_checksum) {
    if (book.content_checksum != expected_content_checksum) {
        throw std::invalid_argument("custom book: 固定した版と book の content_checksum が一致しません");
    }
}

/*
{
  "責務": { "CustomOpeningBookAI": "book と fallback から独自定石 AI を作る（#64）" },
  "引数": {
    "package_id": "実体の識別子",
    "book": "検査済みの runtime book",
    "fallback": "通常推論の実体（null は不可）"
  },
  "副作用": "book と fallback を所有する",
  "エラー": { "std::invalid_argument": "fallback が null の時" }
}
*/
CustomOpeningBookAI::CustomOpeningBookAI(std::string package_id, RuntimeBook book,
                                         std::unique_ptr<IAIEngine> fallback)
    : package_id_(std::move(package_id)), book_(std::move(book)), fallback_(std::move(fallback)) {
    if (!fallback_) {
        throw std::invalid_argument("CustomOpeningBookAI requires a fallback engine");
    }
}

std::string CustomOpeningBookAI::id() const {
    return package_id_;
}

/*
{
  "責務": { "decide": "盤面から book の判断を求める（stateless）（#64）" },
  "処理": [
    "盤面が無ければ invalid_input にする",
    "盤面サイズが対応外なら unsupported_board_size にする",
    "lookup_runtime_book で引き、hit なら固定手を、miss・illegal ならその理由を返す"
  ],
  "引数": { "input": "盤面・手番・規則" },
  "戻り値": { "Decision": "判断の結果" },
  "副作用": "なし"
}
*/
CustomOpeningBookAI::Decision CustomOpeningBookAI::decide(const AIInput& input) const {
    Decision decision;
    if (input.board == nullptr) {
        decision.reason = "invalid_input";
        return decision;
    }
    const Board& board = *input.board;
    if (!is_supported_board_size(board.size())) {
        decision.reason = "unsupported_board_size";
        return decision;
    }

    const CustomLookupResult lookup = lookup_runtime_book(book_, board, input.side_to_move, input.rules);
    decision.entry_id = lookup.entry_id;
    switch (lookup.kind) {
        case CustomLookupKind::Hit:
            decision.hit = true;
            decision.move = lookup.move;
            decision.reason = "hit";
            break;
        case CustomLookupKind::Miss:
            decision.reason = "miss";
            break;
        case CustomLookupKind::Illegal:
            decision.reason = "illegal";
            break;
    }
    return decision;
}

/*
{
  "責務": { "think": "book に登録された固定手、または fallback の手を返す（#64）" },
  "処理": [
    "decide で判断する。hit なら固定手を返し、fallback の think は呼ばない",
    "それ以外は fallback の think の結果をそのまま返す"
  ],
  "引数": { "input": "盤面・手番・規則" },
  "戻り値": { "AIOutput": "手または判断結果" },
  "副作用": "なし（hit 以外では fallback の think が副作用を持つことがある）"
}
*/
AIOutput CustomOpeningBookAI::think(const AIInput& input) {
    const Decision decision = decide(input);
    if (decision.hit) {
        return AIOutput(*decision.move);
    }
    // 盤面が無い入力は fallback へ渡さず Error にする（例外は投げない）
    if (decision.reason == "invalid_input") {
        AIOutput error;
        error.decision = decision_error("invalid_input", "custom opening book AI requires a board");
        return error;
    }
    // 非命中・非合法 entry・対応外の盤面は通常推論へ渡す
    return fallback_->think(input);
}

/*
{
  "責務": { "inspect": "think と同じ判断を行い、book の診断を付けて返す（#64）" },
  "処理": [
    "decide で判断し、診断（custom_book.version・custom_book.hit・custom_book.reason・custom_book.entry_id）を作る",
    "hit の時は固定手を output にして返す",
    "それ以外は fallback の inspect に診断を足して返す"
  ],
  "引数": { "input": "盤面・手番・規則" },
  "戻り値": { "AIInspection": "判断と診断" },
  "副作用": "なし（fallback の inspect の副作用を除く）"
}
*/
AIInspection CustomOpeningBookAI::inspect(const AIInput& input) {
    const Decision decision = decide(input);
    std::vector<AIDiagnostic> diagnostics = {
        AIDiagnostic{"custom_book.version", book_version_label(book_)},
        AIDiagnostic{"custom_book.hit", decision.hit ? "true" : "false"},
        AIDiagnostic{"custom_book.reason", decision.reason},
        AIDiagnostic{"custom_book.entry_id", decision.entry_id},
    };
    if (decision.hit) {
        AIInspection inspection;
        inspection.output = AIOutput(*decision.move);
        inspection.diagnostics = std::move(diagnostics);
        return inspection;
    }
    if (decision.reason == "invalid_input") {
        AIInspection error;
        error.output.decision = decision_error("invalid_input", "custom opening book AI requires a board");
        error.diagnostics = std::move(diagnostics);
        return error;
    }
    AIInspection inspection = fallback_->inspect(input);
    inspection.diagnostics.insert(inspection.diagnostics.end(), diagnostics.begin(), diagnostics.end());
    return inspection;
}

/*
{
  "責務": { "start_game": "対局の開始を fallback へ伝える（#64）" },
  "処理": ["book は対局の状態を持たないので、fallback の start_game を呼ぶだけにする"],
  "引数": { "context": "対局の文脈" },
  "副作用": "fallback の start_game を呼ぶ"
}
*/
void CustomOpeningBookAI::start_game(const MatchAIContext& context) {
    fallback_->start_game(context);
}

/*
{
  "責務": { "end_game": "対局の終了を fallback へ伝える（#64）" },
  "副作用": "fallback の end_game を呼ぶ"
}
*/
void CustomOpeningBookAI::end_game() {
    fallback_->end_game();
}

}  // namespace kadoka::othello::custom_book
