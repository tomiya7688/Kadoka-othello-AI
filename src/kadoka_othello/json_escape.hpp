#pragma once

#include <string>
#include <string_view>

namespace kadoka::othello {

/*
{
  "責務": { "json_escape_string": "文字列を JSON の文字列の中身として安全な形へ変換する。全writerはこの共通実装を使う（#24）" },
  "引数": { "value": "変換前の文字列。UTF-8 のバイト列として扱い、0x80 以上のバイトはそのまま通す" },
  "戻り値": { "escaped": "前後の引用符を含まない、JSON の文字列の中身として使える文字列" },
  "補足": [
    "引用符とバックスラッシュは \\\" と \\\\ にする",
    "U+0000〜U+001F の制御文字は、\\n・\\r・\\t・\\b・\\f の短縮形、それ以外は \\u00XX（小文字の16進）にする",
    "既存の通常の文字（ASCII の印字可能文字と UTF-8 の多バイト文字）の出力は変えない"
  ]
}
*/
[[nodiscard]] std::string json_escape_string(std::string_view value);

}  // namespace kadoka::othello
