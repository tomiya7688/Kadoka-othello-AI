#include "kadoka_othello/json_reader.hpp"

#include <cmath>
#include <cstdlib>
#include <limits>
#include <stdexcept>

namespace kadoka::othello {

namespace {

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    JsonValue read_document() {
        JsonValue value = read_value();
        skip_space();
        if (pos_ != text_.size()) fail("trailing characters");
        return value;
    }

private:
    [[noreturn]] void fail(const char* what) const {
        throw std::invalid_argument(std::string("invalid JSON: ") + what + " at " + std::to_string(pos_));
    }

    void skip_space() {
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    char peek() const {
        if (pos_ >= text_.size()) fail("unexpected end");
        return text_[pos_];
    }

    void expect(char expected) {
        if (peek() != expected) fail("unexpected character");
        ++pos_;
    }

    JsonValue read_value() {
        skip_space();
        const char c = peek();
        if (c == '{') return read_object();
        if (c == '[') return read_array();
        if (c == '"') {
            JsonValue value;
            value.kind = JsonValue::Kind::String;
            value.string = read_string();
            return value;
        }
        if (c == 't' || c == 'f' || c == 'n') return read_literal();
        if (c == '-' || (c >= '0' && c <= '9')) return read_number();
        fail("unexpected token");
    }

    JsonValue read_literal() {
        JsonValue value;
        if (text_.substr(pos_, 4) == "true") {
            value.kind = JsonValue::Kind::Bool;
            value.boolean = true;
            pos_ += 4;
        } else if (text_.substr(pos_, 5) == "false") {
            value.kind = JsonValue::Kind::Bool;
            value.boolean = false;
            pos_ += 5;
        } else if (text_.substr(pos_, 4) == "null") {
            value.kind = JsonValue::Kind::Null;
            pos_ += 4;
        } else {
            fail("unknown literal");
        }
        return value;
    }

    JsonValue read_number() {
        const std::size_t start = pos_;
        if (peek() == '-') ++pos_;
        if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') fail("malformed number");
        while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') fail("malformed fraction");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') fail("malformed exponent");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        const std::string token(text_.substr(start, pos_ - start));
        JsonValue value;
        value.kind = JsonValue::Kind::Number;
        value.number = std::strtod(token.c_str(), nullptr);
        value.number_token = token;
        if (!std::isfinite(value.number)) fail("number out of range");
        return value;
    }

    std::string read_string() {
        expect('"');
        std::string out;
        while (true) {
            const char c = peek();
            ++pos_;
            if (c == '"') break;
            if (static_cast<unsigned char>(c) < 0x20) fail("control character in string");
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            const char escaped = peek();
            ++pos_;
            switch (escaped) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    // \uXXXX は UTF-8 のバイト列へ直す。サロゲート対は組にしてだけ受理する
                    const unsigned int code = read_hex4();
                    if (code >= 0xDC00 && code <= 0xDFFF) fail("lone low surrogate");
                    if (code >= 0xD800 && code <= 0xDBFF) {
                        if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                            fail("lone high surrogate");
                        }
                        pos_ += 2;
                        const unsigned int low = read_hex4();
                        if (low < 0xDC00 || low > 0xDFFF) fail("invalid surrogate pair");
                        append_utf8(out, 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00));
                    } else {
                        append_utf8(out, code);
                    }
                    break;
                }
                default:
                    fail("unknown escape");
            }
        }
        return out;
    }

    // 4 桁の 16 進数を読む
    unsigned int read_hex4() {
        if (pos_ + 4 > text_.size()) fail("short unicode escape");
        unsigned int code = 0;
        for (int i = 0; i < 4; ++i) {
            const char hex = text_[pos_++];
            code <<= 4;
            if (hex >= '0' && hex <= '9') code |= static_cast<unsigned int>(hex - '0');
            else if (hex >= 'a' && hex <= 'f') code |= static_cast<unsigned int>(hex - 'a' + 10);
            else if (hex >= 'A' && hex <= 'F') code |= static_cast<unsigned int>(hex - 'A' + 10);
            else fail("bad unicode escape");
        }
        return code;
    }

    // コードポイントを UTF-8 のバイト列にして追加する
    static void append_utf8(std::string& out, unsigned int code) {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else if (code < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (code >> 18)));
            out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }

    JsonValue read_array() {
        expect('[');
        JsonValue value;
        value.kind = JsonValue::Kind::Array;
        skip_space();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            value.array.push_back(read_value());
            skip_space();
            const char c = peek();
            ++pos_;
            if (c == ']') break;
            if (c != ',') fail("expected , or ]");
        }
        return value;
    }

    JsonValue read_object() {
        expect('{');
        JsonValue value;
        value.kind = JsonValue::Kind::Object;
        skip_space();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            skip_space();
            std::string key = read_string();
            for (const auto& entry : value.object) {
                if (entry.first == key) fail("duplicate key");
            }
            skip_space();
            expect(':');
            value.object.emplace_back(std::move(key), read_value());
            skip_space();
            const char c = peek();
            ++pos_;
            if (c == '}') break;
            if (c != ',') fail("expected , or }");
        }
        return value;
    }

    std::string_view text_;
    std::size_t pos_{0};
};

}  // namespace

const JsonValue* JsonValue::find(std::string_view key) const noexcept {
    for (const auto& entry : object) {
        if (entry.first == key) return &entry.second;
    }
    return nullptr;
}

JsonValue parse_json_strict(std::string_view text) {
    return Reader(text).read_document();
}

std::uint64_t json_uint64(const JsonValue& value, std::string_view what) {
    const std::string error = "JSON value must be an unsigned integer: " + std::string(what);
    if (value.kind != JsonValue::Kind::Number || value.number_token.empty()) {
        throw std::invalid_argument(error);
    }
    // 字句の数字だけを見る。double を経由すると大きな整数が丸まるため使わない
    constexpr std::uint64_t kMax = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t result = 0;
    for (const char c : value.number_token) {
        if (c < '0' || c > '9') throw std::invalid_argument(error);
        const auto digit = static_cast<std::uint64_t>(c - '0');
        if (result > (kMax - digit) / 10) throw std::invalid_argument(error);
        result = result * 10 + digit;
    }
    return result;
}

const JsonValue& json_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("JSON value must be an object: " + std::string(key));
    }
    const JsonValue* found = object.find(key);
    if (found == nullptr) {
        throw std::invalid_argument("JSON missing field: " + std::string(key));
    }
    return *found;
}

const std::string& json_string_of(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("JSON value must be a string: " + std::string(what));
    }
    return value.string;
}

double json_number_of(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("JSON value must be a number: " + std::string(what));
    }
    return value.number;
}

const std::vector<JsonValue>& json_array_of(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("JSON value must be an array: " + std::string(what));
    }
    return value.array;
}

const JsonValue& json_object_of(const JsonValue& value, std::string_view what) {
    if (value.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("JSON value must be an object: " + std::string(what));
    }
    return value;
}

std::string json_quote(std::string_view value) {
    std::string out = "\"";
    for (const char c : value) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    static constexpr char kHex[] = "0123456789abcdef";
                    out += "\\u00";
                    out.push_back(kHex[(static_cast<unsigned char>(c) >> 4) & 0xf]);
                    out.push_back(kHex[static_cast<unsigned char>(c) & 0xf]);
                } else {
                    out.push_back(c);
                }
        }
    }
    out.push_back('"');
    return out;
}

}  // namespace kadoka::othello
