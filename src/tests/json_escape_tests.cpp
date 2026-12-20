#include <cstddef>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

#include "kadoka_othello/json_escape.hpp"
#include "kadoka_othello/json_reader.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// JSON 文字列として出力し、厳密な読み取りで元の値へ戻ることを確認する
void require_round_trip(const std::string& original) {
    const std::string json = "\"" + json_escape_string(original) + "\"";
    const JsonValue parsed = parse_json_strict(json);
    KADOKA_REQUIRE(parsed.kind == JsonValue::Kind::String);
    KADOKA_REQUIRE(parsed.string == original);
}

// 引用符・バックスラッシュ・改行・復帰・タブは従来どおりの短縮形になることを確認する
void test_existing_short_escapes_are_kept() {
    KADOKA_REQUIRE(json_escape_string("\"") == "\\\"");
    KADOKA_REQUIRE(json_escape_string("\\") == "\\\\");
    KADOKA_REQUIRE(json_escape_string("\n") == "\\n");
    KADOKA_REQUIRE(json_escape_string("\r") == "\\r");
    KADOKA_REQUIRE(json_escape_string("\t") == "\\t");
    KADOKA_REQUIRE(json_escape_string("a\"b\\c") == "a\\\"b\\\\c");
}

// 通常の文字と UTF-8 の多バイト文字は変換されずにそのまま出ることを確認する
void test_plain_text_is_unchanged() {
    KADOKA_REQUIRE(json_escape_string("") == "");
    KADOKA_REQUIRE(json_escape_string("abc XYZ 019 /-_.") == "abc XYZ 019 /-_.");
    KADOKA_REQUIRE(json_escape_string("黒の手番 ○●") == "黒の手番 ○●");
}

// 短縮形が無い制御文字は \u00XX（小文字の16進2桁）になり、バックスペースとフォームフィードは短縮形になることを確認する
void test_all_control_characters_are_encoded() {
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\b')) == "\\b");
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\f')) == "\\f");
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\x00')) == "\\u0000");
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\x01')) == "\\u0001");
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\x1b')) == "\\u001b");
    KADOKA_REQUIRE(json_escape_string(std::string(1, '\x1f')) == "\\u001f");

    for (int code = 0x00; code <= 0x1f; ++code) {
        const std::string escaped = json_escape_string(std::string(1, static_cast<char>(code)));
        // 出力に生の制御文字が残らないことを確認する
        for (const char ch : escaped) {
            KADOKA_REQUIRE(static_cast<unsigned char>(ch) >= 0x20U);
        }
    }
}

// U+0000〜U+001F をすべて含む文字列が、有効な JSON として往復できることを確認する
void test_all_control_characters_round_trip() {
    std::string all_controls;
    for (int code = 0x00; code <= 0x1f; ++code) {
        all_controls.push_back(static_cast<char>(code));
    }
    require_round_trip(all_controls);
    require_round_trip("name\x01 with \"quotes\" and \\slashes\\\n\t\r\b\f end");
    require_round_trip("手番\x1f黒");
    require_round_trip("");
}

// 厳密な読み取りが invalid_argument で拒否することを確認する
void require_rejected(const std::string& json) {
    bool rejected = false;
    try {
        (void)parse_json_strict(json);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// \uXXXX の非 ASCII は UTF-8 のバイト列へ直し、サロゲート対は組として読むことを確認する
void test_unicode_escapes_are_decoded() {
    KADOKA_REQUIRE(parse_json_strict(R"("\u0041")").string == "A");
    KADOKA_REQUIRE(parse_json_strict(R"("\u00e9")").string == "\xC3\xA9");
    KADOKA_REQUIRE(parse_json_strict(R"("\u3042")").string == "\xE3\x81\x82");
    KADOKA_REQUIRE(parse_json_strict(R"("\ud83d\ude00")").string == "\xF0\x9F\x98\x80");
}

// 単独のサロゲートや、続きが低サロゲートでない組は拒否することを確認する
void test_invalid_surrogates_are_rejected() {
    require_rejected(R"("\ud83d")");
    require_rejected(R"("\ude00")");
    require_rejected(R"("\ud83d\u0041")");
    require_rejected(R"("\ud83dx")");
}

}  // namespace

int main() {
    try {
        test_existing_short_escapes_are_kept();
        test_plain_text_is_unchanged();
        test_all_control_characters_are_encoded();
        test_all_control_characters_round_trip();
        test_unicode_escapes_are_decoded();
        test_invalid_surrogates_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "json escape tests: OK\n";
    return 0;
}
