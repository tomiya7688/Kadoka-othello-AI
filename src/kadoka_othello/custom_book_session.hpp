#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/custom_opening_book.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::custom_book {

// 対局中の book 滞在の記録の書式の識別子（Issue #66・#477）
inline constexpr const char* kBookSessionFormat = "kadoka.book_session.v1";

/*
{
  "責務": { "OffBookReason": "対局中に book を外れた理由の種類（#477）" },
  "処理": [
    "miss は局面に entry が無い（通常の off-book）",
    "illegal は局面に entry はあるが固定手が元の盤面で非合法（診断の区別のため残す）"
  ]
}
*/
enum class OffBookReason : std::uint8_t {
    Miss,
    Illegal,
};

/*
{
  "責務": { "BookSessionState": "1対局の中で、特定定石 book に滞在した状態と最初の離脱の記録（#477）" },
  "フィールド": {
    "book_version": "参照した runtime book の content_checksum（版の文字列ではなく内容の同一性）",
    "route_id": "経路の識別子。呼び出し側が与える（Dataset provenance へ渡す）",
    "in_book": "まだ book の中か。一度外れたら false のまま戻らない（sticky）",
    "book_hit_count": "book の固定手で応じた手数",
    "first_offbook_ply": "最初に book を外れた局面の手数（外れていなければ空）",
    "first_offbook_position": "最初に外れた局面の局面キー（serialize_position_identity の正準形の文字列）",
    "first_offbook_reason": "最初に外れた理由（miss か illegal）",
    "opponent_move_before_offbook": "最初に外れた局面へつながった直前の相手の着手（元の盤面の座標）。無ければ空"
  },
  "補足": ["外れた後は参照しない。よって Book 外の対局では局面キーの作成や文字列化を行わない"]
}
*/
struct BookSessionState {
    std::string book_version;
    std::string route_id;
    bool in_book{true};
    std::size_t book_hit_count{0};
    std::optional<std::size_t> first_offbook_ply;
    std::string first_offbook_position;
    std::optional<OffBookReason> first_offbook_reason;
    std::optional<Position> opponent_move_before_offbook;
};

/*
{
  "責務": { "BookSession": "1対局の book 滞在を、手ごとに sticky に記録する（#477）" },
  "処理": [
    "observe_turn ごとに runtime book を 1 回引き、hit なら hit 数を増やす",
    "miss・illegal で初めて外れた時に、局面キーと直前の相手の着手を残す",
    "外れた後は book を引かず、状態も変えない"
  ],
  "フィールド": {
    "state": "記録の状態（BookSessionState）"
  },
  "補足": ["book 自体は変更しない。対局ごとに新しい BookSession を作る"]
}
*/
class BookSession {
public:
    /*
    {
      "責務": { "BookSession": "route_id と book_version を持つ、book 滞在前の記録を作る" },
      "引数": {
        "route_id": "経路の識別子",
        "book_version": "参照する runtime book の content_checksum"
      },
      "副作用": "なし"
    }
    */
    BookSession(std::string route_id, std::string book_version);

    /*
    {
      "責務": { "observe_turn": "自分の手番で book を引き、まだ book の中なら記録を進める（#477）" },
      "処理": [
        "in_book が false なら何もせず false を返す（book を引かない）",
        "lookup_runtime_book で盤面を引く",
        "hit なら book_hit_count を 1 増やし、true を返す",
        "miss・illegal なら in_book を false にし、局面キー・理由・直前の相手の着手を残す。false を返す"
      ],
      "引数": {
        "book": "検査済みの runtime book（変更しない）",
        "board": "現在の盤面",
        "side_to_move": "自分の手番",
        "rules": "勝敗規則",
        "ply": "現在の局面の手数（呼び出し側が数える）",
        "opponent_move": "直前の相手の着手（元の盤面の座標）。初手などで無ければ空"
      },
      "戻り値": { "bool": "この手番が book の中（hit）だった時は真" },
      "副作用": "state を更新する。初めて外れた時だけ局面キーを作る",
      "エラー": { "std::invalid_argument": "盤面サイズが特定定石の対応外の時（lookup_runtime_book と同じ）" }
    }
    */
    [[nodiscard]] bool observe_turn(const RuntimeBook& book, const Board& board, Player side_to_move,
                                    RulesetIdentity rules, std::size_t ply,
                                    std::optional<Position> opponent_move);

    /*
    {
      "責務": { "state": "現在の記録を返す" },
      "戻り値": { "BookSessionState": "記録の参照" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] const BookSessionState& state() const noexcept;

private:
    BookSessionState state_;
};

/*
{
  "責務": { "book_session_to_json": "記録を kadoka.book_session.v1 の 1 行の JSON にする（#477）" },
  "処理": [
    "format・book_version・route_id・in_book・book_hit_count を先頭に書く",
    "最初の離脱の項目（ply・局面キー・理由・直前の相手の着手）は、無ければ null にする",
    "文字列は json_escape_string で書く"
  ],
  "引数": { "state": "記録" },
  "戻り値": { "string": "改行を含まない JSON の 1 行" },
  "副作用": "なし",
  "補足": ["盤面の全体は書かない。局面は正準形の局面キーで一意に表す"]
}
*/
[[nodiscard]] std::string book_session_to_json(const BookSessionState& state);

}  // namespace kadoka::othello::custom_book
