#include "kadoka_othello/opening_book.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/board_size.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::opening {

namespace {

/*
{
  "責務": { "format_double": "数値を fingerprint と診断に使える固定書式の文字列にする" },
  "引数": { "value": "書式化する数値" },
  "戻り値": { "string": "%.17g の書式の文字列（精度を落とさない）" },
  "副作用": "なし"
}
*/
std::string format_double(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/*
{
  "責務": { "same_rules": "勝敗規則の識別子が同じかを比べる" },
  "引数": { "lhs": "比較する規則", "rhs": "比較する規則" },
  "戻り値": { "bool": "variant と版が両方同じなら true" },
  "副作用": "なし"
}
*/
bool same_rules(RulesetIdentity lhs, RulesetIdentity rhs) noexcept {
    return lhs.variant == rhs.variant && lhs.rules_version == rhs.rules_version;
}

/*
{
  "責務": { "row_major_index": "マスを行優先の index に変換する" },
  "引数": { "position": "変換するマス", "board_size": "盤面の一辺" },
  "戻り値": { "size_t": "row * board_size + col" },
  "副作用": "なし"
}
*/
std::size_t row_major_index(Position position, std::size_t board_size) noexcept {
    return position.row * board_size + position.col;
}

/*
{
  "責務": { "board_from_identity": "局面の同一性の盤面文字列から Board を作る" },
  "処理": [
    "盤面文字列の長さが board_size の二乗と一致するか確かめる",
    "1文字ずつ . B W を Cell に変えて設定する"
  ],
  "引数": { "identity": "盤面文字列を持つ局面の同一性" },
  "戻り値": { "Board": "同じ盤面の Board" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "長さが合わない、未知の文字がある" }
}
*/
Board board_from_identity(const PositionIdentity& identity) {
    const std::size_t size = identity.board_size;
    // overflow しても一致しないよう、飽和する版で比べる
    if (identity.board.size() != saturating_square_cell_count(size)) {
        throw std::invalid_argument("opening book position board size does not match board_size");
    }
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const char ch = identity.board[row * size + col];
            Cell cell{Cell::Empty};
            if (ch == '.') {
                cell = Cell::Empty;
            } else if (ch == 'B') {
                cell = Cell::Black;
            } else if (ch == 'W') {
                cell = Cell::White;
            } else {
                throw std::invalid_argument("opening book position has an unknown cell character");
            }
            board.set(Position{row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "sorted_by_position": "候補を手の位置（行優先）の昇順に並べ直す" },
  "処理": ["row、col の辞書順で安定ソートする"],
  "引数": { "candidates": "並べ直す候補" },
  "戻り値": { "vector<BookCandidate>": "昇順に並んだ候補" },
  "副作用": "なし",
  "補足": ["候補列挙の順序に結果が依らないようにするため（CandidateOrderPolicy::MovePositionAscendingV1）"]
}
*/
std::vector<BookCandidate> sorted_by_position(std::vector<BookCandidate> candidates) {
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const BookCandidate& lhs, const BookCandidate& rhs) {
                         if (lhs.move.row != rhs.move.row) return lhs.move.row < rhs.move.row;
                         return lhs.move.col < rhs.move.col;
                     });
    return candidates;
}

}  // namespace

// 検査済みの entry から表を組み立てる。検査は from_entries が済ませている
OpeningBook::OpeningBook(std::size_t board_size, RulesetIdentity rules,
                         std::map<std::string, BookEntry> entries, std::string fingerprint)
    : board_size_(board_size),
      rules_(rules),
      entries_(std::move(entries)),
      fingerprint_(std::move(fingerprint)) {}

// entry を1つずつ検査し、表の内容から fingerprint を作る
OpeningBook OpeningBook::from_entries(std::size_t board_size, RulesetIdentity rules,
                                      std::vector<BookEntry> entries) {
    // 定石 adapter は 8x8 だけを扱う（6x6・10x10 は対象外）
    if (board_size != kOpeningBookBoardSize) {
        throw std::invalid_argument("opening book supports only 8x8 boards");
    }

    std::map<std::string, BookEntry> table;
    for (BookEntry& entry : entries) {
        const PositionIdentity& canonical = entry.canonical;
        if (canonical.board_size != board_size) {
            throw std::invalid_argument("opening book entry board size does not match the table");
        }
        if (!same_rules(canonical.rules, rules)) {
            throw std::invalid_argument("opening book entry rules do not match the table");
        }

        // 正準形でない局面は、同じ局面の別キーになって引けなくなるため拒否する
        const std::string key = serialize_position_identity(canonical);
        const CanonicalPositionIdentity canon = canonicalize_position_identity(canonical);
        if (serialize_position_identity(canon.canonical) != key) {
            throw std::invalid_argument("opening book entry is not in canonical form");
        }

        if (entry.candidates.empty()) {
            throw std::invalid_argument("opening book entry has no candidates");
        }

        // 候補は、正準形の盤面で合法な手だけを受け付ける
        const Board board = board_from_identity(canonical);
        std::set<std::size_t> seen;
        for (const BookCandidate& candidate : entry.candidates) {
            if (candidate.move.row >= board_size || candidate.move.col >= board_size) {
                throw std::invalid_argument("opening book candidate is outside the board");
            }
            if (!seen.insert(row_major_index(candidate.move, board_size)).second) {
                throw std::invalid_argument("opening book entry has a duplicate candidate move");
            }
            if (!std::isfinite(candidate.weight) || candidate.weight <= 0.0) {
                throw std::invalid_argument("opening book candidate weight must be finite and positive");
            }
            if (candidate.confidence && !std::isfinite(*candidate.confidence)) {
                throw std::invalid_argument("opening book candidate confidence must be finite");
            }
            if (!rules::is_legal_move(board, candidate.move, canonical.side_to_move)) {
                throw std::invalid_argument("opening book candidate is illegal in its canonical position");
            }
        }

        if (table.count(key) != 0) {
            throw std::invalid_argument("opening book has duplicate canonical keys");
        }
        table.emplace(key, std::move(entry));
    }

    // 表の内容を、キーの順・候補の順に並べた文字列にして fingerprint を作る
    std::string text;
    for (const auto& [key, entry] : table) {
        text += key;
        text += '\n';
        for (const BookCandidate& candidate : entry.candidates) {
            text += "move=" + std::to_string(candidate.move.row) + "," +
                    std::to_string(candidate.move.col);
            text += ";weight=" + format_double(candidate.weight);
            text += ";confidence=" +
                    (candidate.confidence ? format_double(*candidate.confidence) : std::string("-"));
            text += ";exact=" + std::string(candidate.exact ? "1" : "0");
            text += ";forced=" + std::string(candidate.forced ? "1" : "0");
            text += '\n';
        }
    }
    std::string fingerprint = fingerprint_bytes(text);
    return OpeningBook(board_size, rules, std::move(table), std::move(fingerprint));
}

// 正準形の書式をキーにして entry を探す
const BookEntry* OpeningBook::find(const PositionIdentity& canonical) const {
    const auto it = entries_.find(serialize_position_identity(canonical));
    if (it == entries_.end()) return nullptr;
    return &it->second;
}

// 盤面を正準形にして引き、候補を元の盤面の合法手へ戻す
BookLookup lookup_book(
    const OpeningBook& book,
    const Board& board,
    Player side_to_move,
    RulesetIdentity rules) {
    if (board.size() != book.board_size()) {
        throw std::invalid_argument("lookup_book requires a board of the book's size");
    }

    // 手数や履歴を含まない局面の同一性から、対称変換で正準形を作る
    const PositionIdentity identity = make_position_identity(board, side_to_move, rules);
    const CanonicalPositionIdentity canon = canonicalize_position_identity(identity);

    BookLookup lookup;
    lookup.canonical_transform = canon.transform_from_raw;

    const BookEntry* entry = book.find(canon.canonical);
    if (entry == nullptr) {
        // entry が無いのは正常な miss
        lookup.kind = BookLookupKind::Miss;
        return lookup;
    }

    lookup.entry_candidate_count = entry->candidates.size();
    for (const BookCandidate& candidate : entry->candidates) {
        // 正準形の手を、元の盤面の座標へ逆変換する
        const Position raw_move = map_move_from_canonical(
            canon.transform_from_raw, candidate.move, board.size());
        // 元の盤面で合法な候補だけを使う。非合法な候補は数えて捨てる
        if (!rules::is_legal_move(board, raw_move, side_to_move)) {
            ++lookup.invalid_candidate_count;
            continue;
        }
        BookCandidate mapped = candidate;
        mapped.move = raw_move;
        lookup.candidates.push_back(mapped);
    }

    // 使える候補が1つも無ければ、entry はあるが壊れている（miss とは区別する）
    lookup.kind = lookup.candidates.empty() ? BookLookupKind::Corrupt : BookLookupKind::Hit;
    return lookup;
}

// 候補を選ぶ。weighted は opening_choice の stream から1つ乱数を引く
BookCandidate select_book_candidate(
    std::vector<BookCandidate> candidates,
    SelectionMode mode,
    const std::optional<SeedContext>& seed) {
    if (candidates.empty()) {
        throw std::invalid_argument("select_book_candidate requires at least one candidate");
    }
    const std::vector<BookCandidate> ordered = sorted_by_position(std::move(candidates));

    if (mode == SelectionMode::Deterministic) {
        // 重みが厳密に大きい時だけ差し替えるため、同点は手の位置が小さい方が残る
        BookCandidate best = ordered.front();
        for (const BookCandidate& candidate : ordered) {
            if (candidate.weight > best.weight) best = candidate;
        }
        return best;
    }

    if (!seed) {
        throw std::invalid_argument("weighted selection requires a seed context");
    }

    double total = 0.0;
    for (const BookCandidate& candidate : ordered) total += candidate.weight;

    // 2^53 で割って [0, 1) の一様な値にする。処理系の分布実装に依存させない
    std::mt19937_64 rng = make_seed_rng(*seed);
    const double unit = static_cast<double>(rng() >> 11) * 0x1.0p-53;
    const double target = unit * total;

    double accumulated = 0.0;
    for (const BookCandidate& candidate : ordered) {
        accumulated += candidate.weight;
        if (target < accumulated) return candidate;
    }
    // 浮動小数の誤差で届かなかった時は最後の候補にする（重みは正なので候補は必ずある）
    return ordered.back();
}

// 設定の書式を固定して fingerprint にする
std::string opening_config_fingerprint(const OpeningBookConfig& config) {
    std::string text = "kadoka.opening_book_config.v1|enabled=";
    text += config.enabled ? "1" : "0";
    text += "|opening_max_ply=" + std::to_string(config.opening_max_ply);
    text += "|reenter_book=";
    text += config.reenter_book ? "1" : "0";
    text += "|selection=";
    text += config.selection == SelectionMode::Weighted ? "weighted" : "deterministic";
    return fingerprint_bytes(text);
}

OpeningBookAI::OpeningBookAI(std::string package_id, OpeningBook book, OpeningBookConfig config,
                             std::unique_ptr<IAIEngine> fallback)
    : package_id_(std::move(package_id)),
      book_(std::move(book)),
      config_(config),
      fallback_(std::move(fallback)) {
    // fallback が無いと、miss の時に手を返せない。ランダム手へ逃げないため必ず要求する
    if (!fallback_) {
        throw std::invalid_argument("OpeningBookAI requires a midgame fallback engine");
    }
}

std::string OpeningBookAI::id() const {
    return package_id_;
}

AIOutput OpeningBookAI::think(const AIInput& input) {
    const Plan result = plan(input);
    switch (result.route) {
        case Plan::Route::Book: {
            AIOutput output(*result.move);
            return output;
        }
        case Plan::Route::Error: {
            AIOutput output;
            output.decision = *result.error;
            return output;
        }
        case Plan::Route::Fallback:
            break;
    }
    // 定石を外れた・無効な時は midgame の評価器へ渡す
    return fallback_->think(input);
}

AIInspection OpeningBookAI::inspect(const AIInput& input) {
    const Plan result = plan(input);
    if (result.route == Plan::Route::Fallback) {
        AIInspection inspection = fallback_->inspect(input);
        inspection.diagnostics.insert(inspection.diagnostics.end(),
                                      result.diagnostics.begin(), result.diagnostics.end());
        return inspection;
    }

    AIInspection inspection;
    inspection.diagnostics = result.diagnostics;
    if (result.route == Plan::Route::Book) {
        inspection.output = AIOutput(*result.move);
    } else {
        inspection.output.decision = *result.error;
    }
    return inspection;
}

void OpeningBookAI::start_game(const MatchAIContext& context) {
    // 対局ごとに seed と対局 ID を置き換え、一度外れた状態も戻す
    root_seed_ = context.seed;
    game_id_ = context.game_id;
    book_closed_ = false;
    fallback_->start_game(context);
}

void OpeningBookAI::end_game() {
    fallback_->end_game();
}

OpeningBookAI::Plan OpeningBookAI::plan(const AIInput& input) {
    Plan result;
    auto add = [&result](std::string key, std::string value) {
        result.diagnostics.push_back(AIDiagnostic{std::move(key), std::move(value)});
    };

    // 常に出す診断（設定と表の識別子）
    add("book.enabled", config_.enabled ? "true" : "false");
    add("book.version", book_.fingerprint());
    add("book.config_fingerprint", opening_config_fingerprint(config_));
    add("book.reentry_policy", config_.reenter_book ? "reenter" : "sticky");
    add("book.selection", config_.selection == SelectionMode::Weighted ? "weighted" : "deterministic");

    // 盤面が無い入力は例外ではなく Error にする
    if (input.board == nullptr) {
        result.route = Plan::Route::Error;
        result.error = decision_error("invalid_input", "opening book AI requires a board");
        add("book.exit_reason", "invalid_input");
        return result;
    }
    const Board& board = *input.board;

    // 盤面と手番から合法手を求める。pass は Runner 側の責務なので、ここでは合法手が無いのを Error にする
    const std::vector<Position> legal = rules::legal_moves(board, input.side_to_move);
    if (legal.empty()) {
        result.route = Plan::Route::Error;
        result.error = decision_error("no_legal_move", "opening book AI was asked with no legal move");
        add("book.exit_reason", "no_legal_move");
        return result;
    }

    // 合法手が1つだけなら、定石を引かずにその手を返す（book は閉じない）
    if (legal.size() == 1) {
        result.route = Plan::Route::Book;
        result.move = legal.front();
        add("book.hit", "false");
        add("book.exit_reason", "single_legal_move");
        return result;
    }

    // 定石は 8x8 だけを扱い、その他の盤面は midgame へ渡す
    if (board.size() != kOpeningBookBoardSize) {
        add("book.hit", "false");
        add("book.exit_reason", "unsupported_board_size");
        result.route = Plan::Route::Fallback;
        return result;
    }

    if (!config_.enabled) {
        add("book.hit", "false");
        add("book.exit_reason", "book_disabled");
        result.route = Plan::Route::Fallback;
        return result;
    }

    // 手数は石数から求める（標準の開始局面の石数を引く）
    const std::size_t discs = board.count(Cell::Black) + board.count(Cell::White);
    const std::size_t ply = discs > kInitialDiscCount ? discs - kInitialDiscCount : 0;
    add("book.ply", std::to_string(ply));

    // 手数の上限を超えたら、定石の中身が残っていても使わない
    if (ply > config_.opening_max_ply) {
        book_closed_ = true;
        add("book.hit", "false");
        add("book.exit_reason", "phase_end");
        result.route = Plan::Route::Fallback;
        return result;
    }

    // 一度外れた対局は midgame に固定する（reenter_book が false の標準 profile）
    if (book_closed_ && !config_.reenter_book) {
        add("book.hit", "false");
        add("book.exit_reason", "sticky_book_off");
        result.route = Plan::Route::Fallback;
        return result;
    }

    const BookLookup lookup = lookup_book(book_, board, input.side_to_move, input.rules);
    add("book.hit", lookup.kind == BookLookupKind::Hit ? "true" : "false");
    add("book.canonical_transform", std::string(board_symmetry_name(lookup.canonical_transform)));
    add("book.entry_candidate_count", std::to_string(lookup.entry_candidate_count));
    add("book.invalid_candidate_count", std::to_string(lookup.invalid_candidate_count));

    switch (lookup.kind) {
        case BookLookupKind::Miss:
            // miss は正常な状態。以降の対局は midgame に固定する
            book_closed_ = true;
            add("book.exit_reason", "miss");
            result.route = Plan::Route::Fallback;
            return result;
        case BookLookupKind::Corrupt:
            // entry はあるのに使える手が無いのは異常。黙って midgame へ流さず Error にする
            result.route = Plan::Route::Error;
            result.error = decision_error(
                "book_corrupt", "opening book entry has no legal candidate in the current position");
            add("book.exit_reason", "invalid_entry");
            return result;
        case BookLookupKind::Hit:
            break;
    }

    // weighted の時だけ、opening_choice の stream を手数ごとに作る（対局の root seed と対局 ID から決まる）
    std::optional<SeedContext> seed;
    if (config_.selection == SelectionMode::Weighted) {
        SeedContext context;
        context.root_seed = root_seed_;
        context.game_id = game_id_;
        context.ply = ply;
        context.component_id = package_id_;
        context.purpose = std::string(kSeedPurposeOpeningChoice);
        context.derivation_version = kSeedDerivationVersion;
        seed = context;
    }
    const BookCandidate chosen = select_book_candidate(lookup.candidates, config_.selection, seed);

    result.route = Plan::Route::Book;
    result.move = chosen.move;
    add("book.selected_weight", format_double(chosen.weight));
    add("book.exit_reason", "in_book");
    return result;
}

}  // namespace kadoka::othello::opening
