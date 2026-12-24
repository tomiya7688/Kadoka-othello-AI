#include "kadoka_othello/custom_book_session.hpp"

#include <string>
#include <utility>

#include "kadoka_othello/json_escape.hpp"

namespace kadoka::othello::custom_book {

namespace {

// 離脱の理由を JSON の文字列にする
std::string reason_text(OffBookReason reason) {
    return reason == OffBookReason::Miss ? "miss" : "illegal";
}

// 座標を {"row":r,"col":c} の JSON にする
std::string position_json(Position position) {
    return "{\"row\":" + std::to_string(position.row) + ",\"col\":" + std::to_string(position.col) + "}";
}

}  // namespace

BookSession::BookSession(std::string route_id, std::string book_version) {
    // 対局の初めは book の中。経路と版は後で見られるように最初に入れる
    state_.route_id = std::move(route_id);
    state_.book_version = std::move(book_version);
}

bool BookSession::observe_turn(const RuntimeBook& book, const Board& board, Player side_to_move,
                               RulesetIdentity rules, std::size_t ply,
                               std::optional<Position> opponent_move) {
    // 一度外れた対局は book を引かない（sticky）。hot path に余計な処理を足さない
    if (!state_.in_book) {
        return false;
    }

    const CustomLookupResult result = lookup_runtime_book(book, board, side_to_move, rules);
    if (result.kind == CustomLookupKind::Hit) {
        ++state_.book_hit_count;
        return true;
    }

    // 初めて外れた局面を一意に残す。局面キーは正準形なので、対称な局面は同じ文字列になる
    state_.in_book = false;
    state_.first_offbook_ply = ply;
    state_.first_offbook_position = make_runtime_position_key(board, side_to_move, rules);
    state_.first_offbook_reason =
        result.kind == CustomLookupKind::Illegal ? OffBookReason::Illegal : OffBookReason::Miss;
    state_.opponent_move_before_offbook = opponent_move;
    return false;
}

const BookSessionState& BookSession::state() const noexcept {
    return state_;
}

std::string book_session_to_json(const BookSessionState& state) {
    std::string out = "{";
    out += "\"format\":\"";
    out += kBookSessionFormat;
    out += "\",\"book_version\":\"" + json_escape_string(state.book_version) + "\"";
    out += ",\"route_id\":\"" + json_escape_string(state.route_id) + "\"";
    out += std::string(",\"in_book\":") + (state.in_book ? "true" : "false");
    out += ",\"book_hit_count\":" + std::to_string(state.book_hit_count);

    if (state.first_offbook_ply) {
        out += ",\"first_offbook_ply\":" + std::to_string(*state.first_offbook_ply);
        out += ",\"first_offbook_position\":\"" + json_escape_string(state.first_offbook_position) + "\"";
        out += ",\"first_offbook_reason\":\"" + reason_text(*state.first_offbook_reason) + "\"";
    } else {
        out += ",\"first_offbook_ply\":null,\"first_offbook_position\":null,\"first_offbook_reason\":null";
    }

    if (state.opponent_move_before_offbook) {
        out += ",\"opponent_move_before_offbook\":" + position_json(*state.opponent_move_before_offbook);
    } else {
        out += ",\"opponent_move_before_offbook\":null";
    }
    out += "}";
    return out;
}

}  // namespace kadoka::othello::custom_book
