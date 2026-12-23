#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "JsonValue": "厳密に読んだ JSON の値を保持する（#445）" },
  "フィールド": {
    "kind": "値の種類",
    "boolean": "真偽値",
    "number": "数値",
    "number_token": "数値の元の字句（整数を精度を失わず読むために使う。数値でない値は空）",
    "string": "文字列",
    "array": "配列の要素",
    "object": "オブジェクトの (キー, 値) の並び。キーは重複しない"
  }
}
*/
struct JsonValue {
    enum class Kind { Null, Bool, Number, String, Array, Object };

    Kind kind{Kind::Null};
    bool boolean{false};
    double number{0.0};
    // 数値の元の字句。64bit 整数を double を経由せずに読むために保持する
    std::string number_token;
    std::string string;
    std::vector<JsonValue> array;
    std::vector<std::pair<std::string, JsonValue>> object;

    // オブジェクトのキーを探す。無ければ nullptr
    [[nodiscard]] const JsonValue* find(std::string_view key) const noexcept;
};

/*
{
  "責務": { "parse_json_strict": "JSON 文字列を厳密に読む。余分な文字・重複キー・未知の書式を拒否する（#445）" },
  "処理": [
    "値の前後の空白だけを許し、末尾に余分な文字があれば拒否する",
    "オブジェクトのキーが重複していれば拒否する",
    "コメントと末尾のカンマを拒否する"
  ],
  "引数": { "text": "読む JSON 文字列" },
  "戻り値": { "JsonValue": "読んだ値" },
  "エラー": { "invalid_argument": "JSON として不正な時" }
}
*/
[[nodiscard]] JsonValue parse_json_strict(std::string_view text);

/*
{
  "責務": { "json_uint64": "JSON の数値を符号なしの 64bit 整数として読む。字句を見るので大きな値も丸めない（#23）" },
  "引数": {
    "value": "数値の JSON 値",
    "what": "項目名などの説明（エラー文に使う）"
  },
  "戻り値": { "uint64_t": "読んだ整数" },
  "エラー": { "invalid_argument": "数値でない、小数・指数・負数の字句、または 64bit を超える時" }
}
*/
[[nodiscard]] std::uint64_t json_uint64(const JsonValue& value, std::string_view what);

/*
{
  "責務": { "json_member": "オブジェクトの必須のキーの値を、現在の階層だけから探す（文字列内・入れ子のキーには一致しない）（#23）" },
  "引数": {
    "object": "読むオブジェクトの JSON 値",
    "key": "探すキー"
  },
  "戻り値": { "JsonValue": "キーに対応する値への参照" },
  "エラー": { "invalid_argument": "オブジェクトでない時、またはキーが無い時" }
}
*/
[[nodiscard]] const JsonValue& json_member(const JsonValue& object, std::string_view key);

/*
{
  "責務": { "json_string_of": "JSON の値を文字列として読む（#23）" },
  "引数": {
    "value": "文字列の JSON 値",
    "what": "項目名などの説明（エラー文に使う）"
  },
  "戻り値": { "string": "読んだ文字列への参照" },
  "エラー": { "invalid_argument": "文字列でない時" }
}
*/
[[nodiscard]] const std::string& json_string_of(const JsonValue& value, std::string_view what);

/*
{
  "責務": { "json_number_of": "JSON の値を数値として読む（#23）" },
  "引数": {
    "value": "数値の JSON 値",
    "what": "項目名などの説明（エラー文に使う）"
  },
  "戻り値": { "double": "読んだ数値" },
  "エラー": { "invalid_argument": "数値でない時" }
}
*/
[[nodiscard]] double json_number_of(const JsonValue& value, std::string_view what);

/*
{
  "責務": { "json_array_of": "JSON の値を配列として読む（#23）" },
  "引数": {
    "value": "配列の JSON 値",
    "what": "項目名などの説明（エラー文に使う）"
  },
  "戻り値": { "vector": "配列の要素への参照" },
  "エラー": { "invalid_argument": "配列でない時" }
}
*/
[[nodiscard]] const std::vector<JsonValue>& json_array_of(const JsonValue& value, std::string_view what);

/*
{
  "責務": { "json_object_of": "JSON の値をオブジェクトとして読む（#23）" },
  "引数": {
    "value": "オブジェクトの JSON 値",
    "what": "項目名などの説明（エラー文に使う）"
  },
  "戻り値": { "JsonValue": "オブジェクトへの参照" },
  "エラー": { "invalid_argument": "オブジェクトでない時" }
}
*/
[[nodiscard]] const JsonValue& json_object_of(const JsonValue& value, std::string_view what);

/*
{
  "責務": { "json_quote": "文字列を JSON の文字列リテラルにする" },
  "引数": { "value": "文字列" },
  "戻り値": { "string": "引用符で囲み、必要な文字をエスケープした文字列" }
}
*/
[[nodiscard]] std::string json_quote(std::string_view value);

}  // namespace kadoka::othello
