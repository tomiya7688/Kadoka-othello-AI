#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/game_record.hpp"

namespace kadoka::othello::pgn {

/*
{
  "責務": { "PgnGame": "PGN の1局を、ヘッダと手順トークンの並びとして保持する" },
  "フィールド": {
    "headers": "タグ名と値の対応（例: Result）。同じ名前が複数あれば後の値が残る",
    "tokens": "手番番号・結果記号・注釈を除いた手順トークン（例: f5, d6）の並び"
  },
  "補足": [
    "変換の前段であり、合法性はまだ確かめない",
    "結果トークン（1-0・0-1・1/2-1/2・*・31-33 形式の石数）は tokens に入れない"
  ]
}
*/
struct PgnGame {
    std::map<std::string, std::string> headers;
    std::vector<std::string> tokens;
};

/*
{
  "責務": { "PgnConversionStatus": "1局の変換結果の種類を表す" },
  "処理": [
    "Converted: 終局まで合法に再生でき、GameRecord を作れた",
    "Malformed: 解釈できないトークンがあった",
    "Illegal: 非合法手、または終局後の手があった",
    "Unfinished: 手順は合法だが、まだ打てる手が残っている（未終局）"
  ]
}
*/
enum class PgnConversionStatus {
    Converted,
    Malformed,
    Illegal,
    Unfinished,
};

/*
{
  "責務": { "PgnResultCheck": "結果トークン（ヘッダ Result）と、再生で得た石数の照合結果を表す" },
  "処理": [
    "Match: 空きマスを勝者に加えた石数が Result と一致した",
    "Mismatch: 一致しなかった（記録の不整合の疑い。局の変換は続ける）",
    "Absent: Result が無い、または石数の形式でない。終局していない局も Absent"
  ]
}
*/
enum class PgnResultCheck {
    Match,
    Mismatch,
    Absent,
};

/*
{
  "責務": { "PgnConversionOptions": "PGN から GameRecord へ変換する時の方針を指定する" },
  "フィールド": {
    "include_unfinished": "未終局の局も GameRecord にするかどうか。既定は捨てる（false）"
  }
}
*/
struct PgnConversionOptions {
    bool include_unfinished{false};
};

/*
{
  "責務": { "PgnConversion": "1局の変換結果と内訳を保持する" },
  "フィールド": {
    "status": "変換結果の種類",
    "record": "作った GameRecord。Converted、または include_unfinished 指定時の Unfinished でだけ入る",
    "moves": "再生できた指し手の数（パスを除く）。Converted の時だけ意味がある",
    "passes": "推定して記録したパスの数。Converted の時だけ意味がある",
    "result_check": "Result ヘッダとの照合結果",
    "detail": "Converted 以外の時の理由（トークン位置と内容など）。個人情報を含まない"
  }
}
*/
struct PgnConversion {
    PgnConversionStatus status{PgnConversionStatus::Malformed};
    std::optional<GameRecord> record;
    std::size_t moves{};
    std::size_t passes{};
    PgnResultCheck result_check{PgnResultCheck::Absent};
    std::string detail;
};

/*
{
  "責務": { "PgnImportSummary": "複数局の変換件数の内訳を保持する" },
  "フィールド": {
    "games": "読んだ局数",
    "converted": "GameRecord にできた局数",
    "unfinished": "未終局の局数",
    "illegal": "非合法手・終局後の手があった局数",
    "malformed": "解釈できないトークンがあった局数",
    "moves": "変換済みの局の指し手の合計（パスを除く）",
    "passes": "変換済みの局で推定したパスの合計",
    "result_match": "Result と石数が一致した変換済みの局数",
    "result_mismatch": "Result と石数が一致しなかった変換済みの局数",
    "result_absent": "Result が無い、または石数の形式でない変換済みの局数"
  },
  "補足": ["局数の合計は converted + unfinished + illegal + malformed に一致する"]
}
*/
struct PgnImportSummary {
    std::size_t games{};
    std::size_t converted{};
    std::size_t unfinished{};
    std::size_t illegal{};
    std::size_t malformed{};
    std::size_t moves{};
    std::size_t passes{};
    std::size_t result_match{};
    std::size_t result_mismatch{};
    std::size_t result_absent{};

    /*
    {
      "責務": { "add": "1局の変換結果を内訳に足す" },
      "処理": [
        "局数を1増やし、変換結果の種類に応じて対応する件数を増やす",
        "変換済みの局では、指し手・パス・Result の照合結果を足す"
      ],
      "引数": { "conversion": "足す1局の変換結果" },
      "副作用": { "PgnImportSummary": "各件数が増える" }
    }
    */
    void add(const PgnConversion& conversion);
};

/*
{
  "責務": { "parse_pgn_games": "PGN テキストを局の並びに分ける" },
  "処理": [
    "行ごとに読み、角括弧で始まる行をヘッダとして集める",
    "空行の後に手順が続いていれば、そこで1局を終える",
    "中括弧の注釈、セミコロン以降の行末注釈、丸括弧の変化手順、NAG（$記号）を取り除く",
    "手番番号（例: 12. や 12...）を取り除き、結果トークンを除く"
  ],
  "引数": { "text": "PGN のテキスト全体（UTF-8 想定）" },
  "戻り値": { "vector<PgnGame>": "出現順の局の並び。空の局は含めない" },
  "補足": [
    "変化手順（丸括弧）は本譜だけを使うため無視する",
    "同じ局が続けて現れても、ヘッダと手順の組で別の局として扱う"
  ]
}
*/
[[nodiscard]] std::vector<PgnGame> parse_pgn_games(std::string_view text);

/*
{
  "責務": { "convert_pgn_game": "1局の PGN を、合法性を確かめながら GameRecord に変換する" },
  "処理": [
    "初期局面（標準配置、黒番）を ply 0 の BoardStateRecord にする",
    "手番側に打てる手が無い時だけ、パスとして記録して相手番にする",
    "各手トークンを座標にし、rules::is_legal_move で合法性を確かめてから打つ",
    "全手を再生した後、両者とも打てない時だけ終局とし、terminal を書く",
    "終局の石数は盤面の実数とし、勝者は decide_winner（標準規則）で決める",
    "Result ヘッダがあれば、空きマスを勝者に加えた石数と照合する"
  ],
  "引数": {
    "game": "変換する PGN の1局",
    "game_id": "記録の識別子。空であってはならず、局ごとに一意であることが望ましい",
    "options": "未終局の局を残すかどうかの方針"
  },
  "戻り値": { "PgnConversion": "変換結果と内訳。失敗時も例外にせず status で返す" },
  "エラー": {
    "std::invalid_argument": "game_id が空"
  },
  "補足": [
    "ply は、その事象を行った後の手数（指し手とパスの数）。Recorder の accepted_move と同じ規約",
    "GameAuxRecord の event_type は既存の取り込み（import_game_record）と同じ move・pass・terminal を使う",
    "未終局は既定で捨てる。include_unfinished が真なら terminal の無い記録を返す"
  ]
}
*/
[[nodiscard]] PgnConversion convert_pgn_game(
    const PgnGame& game,
    const std::string& game_id,
    const PgnConversionOptions& options);

}  // namespace kadoka::othello::pgn
