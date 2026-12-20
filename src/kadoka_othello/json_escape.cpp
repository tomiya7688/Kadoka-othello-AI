#include "kadoka_othello/json_escape.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "json_escape_string": "文字列を JSON の文字列の中身として安全な形へ変換する（#24）" },
  "処理": [
    "1バイトずつ見て、引用符・バックスラッシュ・短縮形で書ける制御文字を対応する escape にする",
    "残りの U+0000〜U+001F は \\u00XX（小文字の16進2桁）にする",
    "それ以外のバイトはそのまま追加する"
  ],
  "引数": { "value": "変換前の文字列" },
  "戻り値": { "escaped": "JSON の文字列の中身として使える文字列" }
}
*/
std::string json_escape_string(std::string_view value) {
    // 制御文字の16進表記に使う文字
    constexpr char kHex[] = "0123456789abcdef";

    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        // 符号なしで扱い、符号付き char による比較ミスを避ける
        const auto code = static_cast<unsigned char>(ch);
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            default:
                if (code < 0x20U) {
                    // 短縮形が無い残りの制御文字は \u00XX にする
                    escaped += "\\u00";
                    escaped += kHex[code >> 4U];
                    escaped += kHex[code & 0x0FU];
                } else {
                    escaped += ch;
                }
                break;
        }
    }
    return escaped;
}

}  // namespace kadoka::othello
