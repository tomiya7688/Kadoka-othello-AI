#include "kadoka_othello/artifact_fingerprint.hpp"

#include <array>
#include <fstream>
#include <stdexcept>

namespace kadoka::othello {

namespace {

constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
constexpr std::size_t kHexDigits = 16;

// 既存の内容ハッシュと同じ FNV-1a の更新を行う
std::uint64_t update(std::uint64_t hash, const char* data, std::size_t size) noexcept {
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= static_cast<unsigned char>(data[i]);
        hash *= kFnvPrime;
    }
    return hash;
}

// 値を接頭辞付きの 16 桁の小文字の 16 進数にする
std::string format(std::uint64_t hash) {
    static constexpr std::array<char, 16> kDigits{
        '0', '1', '2', '3', '4', '5', '6', '7',
        '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};
    std::string out(kFingerprintPrefix);
    for (std::size_t shift = kHexDigits; shift-- > 0;) {
        out.push_back(kDigits[(hash >> (shift * 4)) & 0xF]);
    }
    return out;
}

}  // namespace

std::string fingerprint_bytes(std::string_view bytes) noexcept {
    return format(update(kFnvOffset, bytes.data(), bytes.size()));
}

std::string fingerprint_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to open artifact for fingerprint: " + path);
    }

    std::array<char, 4096> buffer{};
    std::uint64_t hash = kFnvOffset;
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hash = update(hash, buffer.data(), static_cast<std::size_t>(count));
        }
    }
    if (input.bad()) {
        throw std::runtime_error("failed to read artifact for fingerprint: " + path);
    }
    return format(hash);
}

bool is_valid_fingerprint(std::string_view text) noexcept {
    if (text.size() != kFingerprintPrefix.size() + kHexDigits ||
        text.substr(0, kFingerprintPrefix.size()) != kFingerprintPrefix) {
        return false;
    }
    for (const char c : text.substr(kFingerprintPrefix.size())) {
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        if (!digit && !lower) {
            return false;
        }
    }
    return true;
}

}  // namespace kadoka::othello
