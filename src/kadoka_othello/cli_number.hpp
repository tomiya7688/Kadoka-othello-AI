#pragma once

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>

namespace kadoka::othello::cli {

// CLI 引数の既定上限。値域を限らない引数（seed など）に使う
inline constexpr std::uint64_t kUnsignedMax = std::numeric_limits<std::uint64_t>::max();
inline constexpr std::size_t kSizeMax = std::numeric_limits<std::size_t>::max();

/*
{
  "責務": { "parse_unsigned_strict": "CLI の符号なし整数引数を、全文字が 10 進数字で範囲内の時だけ受理する（#53）" },
  "処理": [
    "null と空文字を拒否する",
    "先頭の空白・符号（+ / -）を含め、10 進数字以外の文字が1つでもあれば拒否する（strtoull の黙った変換を防ぐ）",
    "1文字ずつ積算し、uint64 の上限を超える前に拒否する",
    "最小値未満・最大値超過を拒否する"
  ],
  "引数": {
    "argument_name": "エラー文に出す引数名（例: games）",
    "text": "argv から受け取った文字列",
    "min_value": "受理する最小値",
    "max_value": "受理する最大値"
  },
  "戻り値": { "value": "変換された符号なし整数" },
  "エラー": {
    "std::invalid_argument": "空・非数字・範囲外・オーバーフローのいずれか。メッセージに引数名と値を含む"
  },
  "補足": [
    "errno に依存せず、全文字の消費と桁ごとの上限検査で判定する",
    "負の値（例: -1）は符号なし型へ変換せず、ここで拒否する"
  ]
}
*/
inline std::uint64_t parse_unsigned_strict(
    const char* argument_name,
    const char* text,
    std::uint64_t min_value,
    std::uint64_t max_value) {
    // 引数名と値をエラー文に含めるため、先に表示用の文字列を作る
    const std::string name = argument_name == nullptr ? "argument" : argument_name;
    const std::string shown = text == nullptr ? "(null)" : text;
    if (text == nullptr || *text == '\0') {
        throw std::invalid_argument(name + ": empty value");
    }

    // 1 文字ずつ 10 進数字だけを積算する。途中で上限を超えたら桁あふれ前に止める
    std::uint64_t value = 0;
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        const char digit = *cursor;
        if (digit < '0' || digit > '9') {
            throw std::invalid_argument(name + ": not an unsigned integer '" + shown + "'");
        }
        const std::uint64_t digit_value = static_cast<std::uint64_t>(digit - '0');
        if (value > (std::numeric_limits<std::uint64_t>::max() - digit_value) / 10) {
            throw std::invalid_argument(name + ": out of range '" + shown + "'");
        }
        value = value * 10 + digit_value;
    }

    if (value < min_value || value > max_value) {
        throw std::invalid_argument(
            name + ": out of range '" + shown + "' (allowed " + std::to_string(min_value) +
            ".." + std::to_string(max_value) + ")");
    }
    return value;
}

/*
{
  "責務": { "parse_size_strict": "CLI の個数・サイズ引数を、size_t の範囲で厳密に受理する（#53）" },
  "処理": [
    "parse_unsigned_strict で uint64 として検査する",
    "size_t の上限を max_value と合わせて検査し、narrowing を起こさずに返す"
  ],
  "引数": {
    "argument_name": "エラー文に出す引数名",
    "text": "argv の文字列",
    "min_value": "受理する最小値",
    "max_value": "受理する最大値（size_t へ収まる値に限る）"
  },
  "戻り値": { "value": "変換された size_t" },
  "エラー": { "std::invalid_argument": "parse_unsigned_strict と同じ条件。size_t に収まらない値も含む" }
}
*/
inline std::size_t parse_size_strict(
    const char* argument_name,
    const char* text,
    std::size_t min_value,
    std::size_t max_value) {
    // size_t の上限を超える値は、32bit 環境でも narrowing させずに拒否する
    const std::uint64_t limit = max_value < std::numeric_limits<std::size_t>::max()
        ? static_cast<std::uint64_t>(max_value)
        : static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max());
    return static_cast<std::size_t>(parse_unsigned_strict(
        argument_name, text, static_cast<std::uint64_t>(min_value), limit));
}

/*
{
  "責務": { "parse_finite_double_strict": "CLI の実数引数を、有限値かつ範囲内の時だけ受理する（#53）" },
  "処理": [
    "null と空文字、先頭に空白がある入力を拒否する",
    "strtod の終端位置を確認し、数値の後ろに余計な文字（12junk など）があれば拒否する",
    "errno が ERANGE の時（オーバーフロー・アンダーフロー）は拒否する",
    "NaN と無限大を拒否する（rating などへ入って比較を壊すのを防ぐ）",
    "最小値未満・最大値超過を拒否する"
  ],
  "引数": {
    "argument_name": "エラー文に出す引数名（例: rating）",
    "text": "argv の文字列",
    "min_value": "受理する最小値",
    "max_value": "受理する最大値"
  },
  "戻り値": { "value": "変換された有限の double" },
  "エラー": {
    "std::invalid_argument": "空・数値として不完全・非有限・ERANGE・範囲外のいずれか。メッセージに引数名と値を含む"
  },
  "副作用": "errno を 0 に設定してから strtod を呼ぶ（呼び出し元の errno は書き換わる）",
  "補足": ["16進浮動小数点などの strtod の受理形式は、先頭空白の拒否以外はそのまま許す"]
}
*/
inline double parse_finite_double_strict(
    const char* argument_name,
    const char* text,
    double min_value,
    double max_value) {
    const std::string name = argument_name == nullptr ? "argument" : argument_name;
    const std::string shown = text == nullptr ? "(null)" : text;
    if (text == nullptr || *text == '\0') {
        throw std::invalid_argument(name + ": empty value");
    }
    // strtod は先頭の空白を読み飛ばすため、先に拒否して入力の厳密性を保つ
    if (*text == ' ' || *text == '\t' || *text == '\n' || *text == '\r') {
        throw std::invalid_argument(name + ": not a number '" + shown + "'");
    }

    // 変換が成功しても、数値の後ろに文字が残っていれば不正とみなす
    char* end = nullptr;
    errno = 0;
    const double value = std::strtod(text, &end);
    if (end == text || *end != '\0') {
        throw std::invalid_argument(name + ": not a number '" + shown + "'");
    }
    if (errno == ERANGE) {
        throw std::invalid_argument(name + ": out of range '" + shown + "'");
    }
    if (!std::isfinite(value)) {
        throw std::invalid_argument(name + ": must be finite '" + shown + "'");
    }
    if (value < min_value || value > max_value) {
        throw std::invalid_argument(name + ": out of range '" + shown + "'");
    }
    return value;
}

}  // namespace kadoka::othello::cli
