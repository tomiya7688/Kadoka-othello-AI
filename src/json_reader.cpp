#include "kadoka_othello/json_reader.hpp"

#include <cmath>
#include <cstdlib>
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
                    // ASCII の範囲だけを受理する。それ以外は拒否する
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
                    if (code > 0x7f) fail("non-ASCII unicode escape is not supported");
                    out.push_back(static_cast<char>(code));
                    break;
                }
                default:
                    fail("unknown escape");
            }
        }
        return out;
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
