#include "kadoka_othello/sha256.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace kadoka::othello {

namespace {

constexpr std::array<std::uint32_t, 64> kRoundConstants{
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

// 32 ビットの右回転
std::uint32_t rotr(std::uint32_t value, unsigned bits) noexcept {
    return (value >> bits) | (value << (32U - bits));
}

// 値を 16 進数の小文字にする（8 語の並びを連結する）
std::string to_hex(const std::array<std::uint32_t, 8>& state) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const std::uint32_t word : state) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            out.push_back(kDigits[(word >> shift) & 0xFU]);
        }
    }
    return out;
}

}  // namespace

void Sha256Hasher::compress(const unsigned char* block) noexcept {
    // メッセージ・スケジュールを 64 語まで広げる
    std::array<std::uint32_t, 64> w{};
    for (std::size_t i = 0; i < 16; ++i) {
        w[i] = (static_cast<std::uint32_t>(block[i * 4]) << 24) |
               (static_cast<std::uint32_t>(block[i * 4 + 1]) << 16) |
               (static_cast<std::uint32_t>(block[i * 4 + 2]) << 8) |
               static_cast<std::uint32_t>(block[i * 4 + 3]);
    }
    for (std::size_t i = 16; i < 64; ++i) {
        const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    // 作業変数を現在のハッシュ値で初期化し、64 ラウンド回す
    std::uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
    std::uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];
    for (std::size_t i = 0; i < 64; ++i) {
        const std::uint32_t big_s1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
        const std::uint32_t choice = (e & f) ^ (~e & g);
        const std::uint32_t temp1 = h + big_s1 + choice + kRoundConstants[i] + w[i];
        const std::uint32_t big_s0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
        const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        const std::uint32_t temp2 = big_s0 + majority;
        h = g;
        g = f;
        f = e;
        e = d + temp1;
        d = c;
        c = b;
        b = a;
        a = temp1 + temp2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
}

void Sha256Hasher::update(const unsigned char* data, std::size_t size) noexcept {
    total_bytes_ += size;
    std::size_t offset = 0;
    // 途中のブロックがあれば、まず埋めてから圧縮する
    if (buffered_ > 0) {
        const std::size_t take = std::min(size, buffer_.size() - buffered_);
        for (std::size_t i = 0; i < take; ++i) {
            buffer_[buffered_ + i] = data[i];
        }
        buffered_ += take;
        offset += take;
        if (buffered_ == buffer_.size()) {
            compress(buffer_.data());
            buffered_ = 0;
        }
    }
    // 64 バイトずつ直接圧縮する
    while (size - offset >= buffer_.size()) {
        compress(data + offset);
        offset += buffer_.size();
    }
    // 余りは次の呼び出しのために残す
    for (std::size_t i = offset; i < size; ++i) {
        buffer_[buffered_++] = data[i];
    }
}

std::string Sha256Hasher::finish_hex() noexcept {
    const std::uint64_t bit_length = total_bytes_ * 8U;
    // 0x80 を付け、長さ（ビット数の 64 ビット big-endian）が入る位置まで 0 で埋める
    buffer_[buffered_++] = 0x80U;
    if (buffered_ > 56) {
        while (buffered_ < buffer_.size()) buffer_[buffered_++] = 0;
        compress(buffer_.data());
        buffered_ = 0;
    }
    while (buffered_ < 56) buffer_[buffered_++] = 0;
    for (int shift = 56; shift >= 0; shift -= 8) {
        buffer_[buffered_++] = static_cast<unsigned char>((bit_length >> shift) & 0xFFU);
    }
    compress(buffer_.data());
    buffered_ = 0;
    return to_hex(state_);
}

std::string sha256_hex(std::string_view bytes) {
    Sha256Hasher hasher;
    hasher.update(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    return hasher.finish_hex();
}

std::string sha256_of_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("sha256: ファイルを開けません: " + path);
    }
    Sha256Hasher hasher;
    std::vector<unsigned char> chunk(1U << 16U);
    while (input) {
        input.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        const auto got = input.gcount();
        if (got > 0) {
            hasher.update(chunk.data(), static_cast<std::size_t>(got));
        }
    }
    if (input.bad()) {
        throw std::runtime_error("sha256: 読み取りに失敗しました: " + path);
    }
    return "sha256:" + hasher.finish_hex();
}

}  // namespace kadoka::othello
