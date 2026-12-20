#include "kadoka_othello/pgn_import.hpp"

#include <cstddef>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::pgn {
namespace {

/*
{
  "責務": { "is_space": "PGN の区切りになる空白文字かを判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": { "bool": "空白なら true" }
}
*/
bool is_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

/*
{
  "責務": { "trim": "前後の空白を取り除いた部分文字列を返す" },
  "引数": { "text": "整える文字列" },
  "戻り値": { "string_view": "前後の空白を除いた部分" }
}
*/
std::string_view trim(std::string_view text) noexcept {
    std::size_t begin = 0;
    while (begin < text.size() && is_space(text[begin])) ++begin;
    std::size_t end = text.size();
    while (end > begin && is_space(text[end - 1])) --end;
    return text.substr(begin, end - begin);
}

/*
{
  "責務": { "all_digits": "空でない文字列が、すべて10進の数字かを判定する" },
  "引数": { "text": "判定する文字列" },
  "戻り値": { "bool": "空でなく、すべて数字なら true" }
}
*/
bool all_digits(std::string_view text) noexcept {
    if (text.empty()) return false;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

/*
{
  "責務": { "is_score_token": "結果記号、または石数の形式（例: 31-33）かを判定する" },
  "処理": [
    "1-0・0-1・1/2-1/2・* は結果記号として真にする",
    "数字の並び、ハイフン、数字の並びの形は石数として真にする"
  ],
  "引数": { "word": "判定する語" },
  "戻り値": { "bool": "手順ではなく結果を表すなら true" }
}
*/
bool is_score_token(std::string_view word) noexcept {
    if (word == "1-0" || word == "0-1" || word == "1/2-1/2" || word == "*") return true;
    const std::size_t dash = word.find('-');
    if (dash == std::string_view::npos) return false;
    return all_digits(word.substr(0, dash)) && all_digits(word.substr(dash + 1));
}

/*
{
  "責務": { "strip_move_number": "語の先頭にある手番番号（例: 12. や 12...）を取り除く" },
  "処理": [
    "先頭が数字で、その直後に . が続く時だけ番号として取り除く",
    "番号の後に手が続けば、その手の部分を返す",
    "番号だけの語は空の部分を返す"
  ],
  "引数": { "word": "手番番号が付いているかもしれない語" },
  "戻り値": { "string_view": "番号を除いた語。番号でなければ元の語" }
}
*/
std::string_view strip_move_number(std::string_view word) noexcept {
    std::size_t index = 0;
    while (index < word.size() && word[index] >= '0' && word[index] <= '9') ++index;
    // 数字の直後が . でなければ、手番番号ではない（例: 31-33 の石数）
    if (index == 0 || index >= word.size() || word[index] != '.') return word;
    while (index < word.size() && word[index] == '.') ++index;
    return word.substr(index);
}

/*
{
  "責務": { "parse_move_token": "手のトークン（例: f5）を盤上の座標にする。大文字の列記号も受け付ける" },
  "処理": [
    "長さが2で、列記号が a から h、行記号が 1 から 8 であることを確かめる",
    "列を col（a=0）、行を row（1段目=0）として返す"
  ],
  "引数": { "token": "手のトークン", "out": "座標の出力先" },
  "戻り値": { "bool": "座標に直せたら true" },
  "補足": ["初期配置は Board::reset と同じ（d4 が白、e4 が黒）であることを前提にする"]
}
*/
bool parse_move_token(std::string_view token, Position& out) noexcept {
    if (token.size() != 2) return false;
    char file = token[0];
    if (file >= 'A' && file <= 'H') file = static_cast<char>(file - 'A' + 'a');
    const char rank = token[1];
    if (file < 'a' || file > 'h') return false;
    if (rank < '1' || rank > '8') return false;
    out.col = static_cast<std::size_t>(file - 'a');
    out.row = static_cast<std::size_t>(rank - '1');
    return true;
}

/*
{
  "責務": { "parse_header_line": "[Name \"value\"] 形式のヘッダ行を読み、ヘッダの対応に入れる" },
  "処理": [
    "行末が ] で、最初の空白の前がタグ名、最初と最後の引用符の間が値であるかを確かめる",
    "形式が違う行は無視する"
  ],
  "引数": { "line": "前後の空白を除いたヘッダ行", "headers": "タグの出力先" },
  "副作用": { "headers": "タグ名と値を入れる。同名があれば上書きする" }
}
*/
void parse_header_line(std::string_view line, std::map<std::string, std::string>& headers) {
    if (line.size() < 3 || line.back() != ']') return;
    const std::size_t space = line.find(' ', 1);
    if (space == std::string_view::npos) return;
    const std::size_t open_quote = line.find('"', space);
    const std::size_t close_quote = line.rfind('"');
    if (open_quote == std::string_view::npos || close_quote <= open_quote) return;
    headers[std::string(line.substr(1, space - 1))] =
        std::string(line.substr(open_quote + 1, close_quote - open_quote - 1));
}

/*
{
  "責務": { "check_result": "Result ヘッダと、終局の盤面から得た石数を照合する" },
  "処理": [
    "Result が石数の形式（黒-白）でなければ Absent とする",
    "空きマスは、石数の多い側の勝者に加える。同数なら半分ずつ加える",
    "加えた石数が Result と一致すれば Match、違えば Mismatch とする"
  ],
  "引数": { "game": "照合する PGN の1局", "board": "終局の盤面" },
  "戻り値": { "PgnResultCheck": "照合結果" },
  "補足": ["同数で空きマスが奇数になる場合は起きない（8x8 の盤は 64 マスで偶数）が、念のため後の側へ寄せる"]
}
*/
PgnResultCheck check_result(const PgnGame& game, const Board& board) {
    const auto found = game.headers.find("Result");
    if (found == game.headers.end()) return PgnResultCheck::Absent;

    const std::string& value = found->second;
    const std::size_t dash = value.find('-');
    if (dash == std::string::npos || !all_digits(std::string_view(value).substr(0, dash)) ||
        !all_digits(std::string_view(value).substr(dash + 1))) {
        return PgnResultCheck::Absent;
    }
    const std::size_t listed_black = std::stoull(value.substr(0, dash));
    const std::size_t listed_white = std::stoull(value.substr(dash + 1));

    std::size_t black = board.count(Cell::Black);
    std::size_t white = board.count(Cell::White);
    const std::size_t empties = board.size() * board.size() - black - white;
    // 空きマスは勝者の石数に数える（同数なら分け合う）
    if (black > white) {
        black += empties;
    } else if (white > black) {
        white += empties;
    } else {
        black += empties / 2;
        white += empties - empties / 2;
    }
    return (black == listed_black && white == listed_white) ? PgnResultCheck::Match
                                                             : PgnResultCheck::Mismatch;
}

}  // namespace

void PgnImportSummary::add(const PgnConversion& conversion) {
    ++games;
    switch (conversion.status) {
        case PgnConversionStatus::Converted:
            ++converted;
            moves += conversion.moves;
            passes += conversion.passes;
            if (conversion.result_check == PgnResultCheck::Match) {
                ++result_match;
            } else if (conversion.result_check == PgnResultCheck::Mismatch) {
                ++result_mismatch;
            } else {
                ++result_absent;
            }
            break;
        case PgnConversionStatus::Unfinished:
            ++unfinished;
            break;
        case PgnConversionStatus::Illegal:
            ++illegal;
            break;
        case PgnConversionStatus::Malformed:
            ++malformed;
            break;
    }
}

std::vector<PgnGame> parse_pgn_games(std::string_view text) {
    std::vector<PgnGame> games;
    PgnGame current;
    // 本譜の手順を読んでいる最中か（空行で1局が終わる）
    bool in_movetext = false;
    // 中括弧の注釈の途中か（行をまたぐ）
    bool in_brace_comment = false;
    // 丸括弧の変化手順の入れ子の深さ（変化は無視する）
    int variation_depth = 0;

    // 1局を終えて、局の並びに加える
    auto finish_game = [&]() {
        if (!current.headers.empty() || !current.tokens.empty()) {
            games.push_back(std::move(current));
        }
        current = PgnGame{};
        in_movetext = false;
        in_brace_comment = false;
        variation_depth = 0;
    };

    // 手順の1行を読み、語を手順トークンとして加える
    auto scan_movetext = [&](std::string_view line) {
        std::string word;
        auto flush_word = [&]() {
            if (word.empty()) return;
            if (variation_depth == 0) {
                const std::string_view token = strip_move_number(word);
                // NAG（$記号）と結果は手順ではない
                if (!token.empty() && token.front() != '$' && !is_score_token(token)) {
                    current.tokens.emplace_back(token);
                }
            }
            word.clear();
        };

        for (const char c : line) {
            if (in_brace_comment) {
                if (c == '}') in_brace_comment = false;
                continue;
            }
            if (c == '{') {
                flush_word();
                in_brace_comment = true;
                continue;
            }
            // セミコロンから行末までは注釈
            if (c == ';') break;
            if (c == '(') {
                flush_word();
                ++variation_depth;
                continue;
            }
            if (c == ')') {
                flush_word();
                if (variation_depth > 0) --variation_depth;
                continue;
            }
            if (is_space(c)) {
                flush_word();
                continue;
            }
            if (variation_depth == 0) word.push_back(c);
        }
        flush_word();
    };

    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = trim(text.substr(pos, end - pos));
        pos = end + 1;

        // 注釈の途中の行は、空行や見出しとして扱わない
        if (in_brace_comment) {
            scan_movetext(line);
            continue;
        }
        if (line.empty()) {
            if (in_movetext) finish_game();
            continue;
        }
        if (line.front() == '[') {
            // 手順の後に現れたヘッダは、次の局の始まり
            if (in_movetext) finish_game();
            parse_header_line(line, current.headers);
            continue;
        }
        // % で始まる行は拡張用の行なので無視する
        if (line.front() == '%') continue;

        in_movetext = true;
        scan_movetext(line);
    }
    finish_game();
    return games;
}

PgnConversion convert_pgn_game(
    const PgnGame& game,
    const std::string& game_id,
    const PgnConversionOptions& options) {
    if (game_id.empty()) {
        throw std::invalid_argument("PGN 変換: game_id は空にできない");
    }

    PgnConversion out;
    Board board(8);
    Player side = Player::Black;

    GameRecord record;
    record.game_id = game_id;

    // 手数は、パスも含めてこれまでに行われた事象の数
    std::size_t ply = 0;

    // 現在の局面を BoardState として1件追加する（Recorder と同じく、指し手・pass の後ごとに書く。#149）
    auto append_board_state = [&]() {
        BoardStateRecord state;
        state.game_id = game_id;
        state.ply = ply;
        state.state = make_core_state(CoreStateView{&board, side, CoreTimeState{}, RulesetIdentity{}});
        record.board_states.push_back(std::move(state));
    };
    append_board_state();

    // 事象を1件追加する。event_index は並びの位置と一致させる
    auto append_event = [&](std::string type,
                            std::optional<Player> actor,
                            std::optional<GameAuxAction> action,
                            std::optional<GameResult> terminal) {
        GameAuxRecord event;
        event.game_id = game_id;
        event.ply = ply;
        event.event_index = record.aux_events.size();
        event.event_type = std::move(type);
        event.actor = actor;
        event.action = std::move(action);
        event.terminal = std::move(terminal);
        record.aux_events.push_back(std::move(event));
    };

    for (std::size_t index = 0; index < game.tokens.size(); ++index) {
        const std::string& token = game.tokens[index];
        // 理由の文字列は失敗した時だけ作る（大量の局を読むため、毎手は作らない）
        auto where = [&]() { return "手 " + std::to_string(index + 1) + " (" + token + ")"; };

        // 手番側に打てる手が無く、相手には打てる時だけ、パスとして記録して相手番にする
        if (!rules::has_legal_move(board, side) && rules::has_legal_move(board, opponent(side))) {
            // 事象の ply は、そのパスを行った後の手数（Recorder の Pass と同じ）
            ++ply;
            append_event("pass", side, GameAuxAction{GameAuxActionType::Pass, std::nullopt}, std::nullopt);
            ++out.passes;
            side = opponent(side);
            append_board_state();
        }

        // 両者とも打てない後に手があれば、非合法
        if (!rules::has_legal_move(board, side)) {
            out.status = PgnConversionStatus::Illegal;
            out.detail = "終局後の手があります: " + where();
            return out;
        }

        Position position{};
        if (!parse_move_token(token, position)) {
            out.status = PgnConversionStatus::Malformed;
            out.detail = "解釈できないトークン: " + where();
            return out;
        }
        if (!rules::is_legal_move(board, position, side)) {
            out.status = PgnConversionStatus::Illegal;
            out.detail = "非合法手: " + where();
            return out;
        }

        // 事象の ply は、その指した後の手数（Recorder の accepted_move と同じ）
        ++ply;
        append_event("move", side, GameAuxAction{GameAuxActionType::Move, position}, std::nullopt);
        rules::apply_move(board, position, side);
        ++out.moves;
        side = opponent(side);
        append_board_state();
    }

    // 両者とも打てない時だけ終局とする。打てる手が残れば未終局
    const bool finished = !rules::has_legal_move(board, Player::Black) &&
                          !rules::has_legal_move(board, Player::White);
    if (!finished) {
        out.status = PgnConversionStatus::Unfinished;
        out.detail = "未終局: 打てる手が残っている";
        if (options.include_unfinished) {
            out.record = std::move(record);
        }
        return out;
    }

    // 終局の石数は盤面の実数。勝者は標準規則で決める
    GameResult result;
    result.black_discs = board.count(Cell::Black);
    result.white_discs = board.count(Cell::White);
    result.winner = decide_winner(result.black_discs, result.white_discs, GameVariant::Standard);
    append_event("terminal", std::nullopt, std::nullopt, result);

    out.result_check = check_result(game, board);
    out.status = PgnConversionStatus::Converted;
    out.record = std::move(record);
    return out;
}

}  // namespace kadoka::othello::pgn
