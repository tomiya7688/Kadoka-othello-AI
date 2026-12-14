#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace kadoka::othello {

/*
{
  "責務": { "Sha256Hasher": "SHA-256 を分割して計算する（大きな重みファイルを一度に読まないため）（#337）" },
  "処理": [
    "update で入力を追加し、64 バイトごとに圧縮関数を通す",
    "finish_hex で残りをパディングし、64 桁の小文字 16 進数を返す"
  ],
  "フィールド": {
    "state_": "中間ハッシュ値（8 語）",
    "buffer_": "まだ 64 バイトに満たない入力",
    "buffered_": "buffer_ に入っているバイト数",
    "total_bytes_": "これまでに入力したバイト数"
  },
  "補足": ["finish_hex の後は再利用しない。新しい計算は新しいインスタンスで行う"]
}
*/
class Sha256Hasher {
public:
    // 入力を追加する
    void update(const unsigned char* data, std::size_t size) noexcept;

    // パディングを行い、ハッシュ値を 64 桁の小文字 16 進数で返す
    [[nodiscard]] std::string finish_hex() noexcept;

private:
    // 64 バイトのブロック 1 つを圧縮する
    void compress(const unsigned char* block) noexcept;

    std::array<std::uint32_t, 8> state_{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};
    std::array<unsigned char, 64> buffer_{};
    std::size_t buffered_{0};
    std::uint64_t total_bytes_{0};
};

/*
{
  "責務": { "sha256_hex": "バイト列の SHA-256 を 64 桁の小文字 16 進数で返す（#337）" },
  "引数": { "bytes": "計算する入力" },
  "戻り値": { "string": "64 桁の小文字 16 進数（接頭辞なし）" }
}
*/
[[nodiscard]] std::string sha256_hex(std::string_view bytes);

/*
{
  "責務": { "sha256_of_file": "ファイルの内容の SHA-256 を、宣言と同じ『sha256:』付きの形式で返す（#337）" },
  "処理": ["ファイルを小さな単位で読みながら計算する"],
  "引数": { "path": "読むファイルのパス" },
  "戻り値": { "string": "sha256:<64桁>" },
  "エラー": { "runtime_error": "ファイルを開けない時・読み取りに失敗した時" }
}
*/
[[nodiscard]] std::string sha256_of_file(const std::string& path);

}  // namespace kadoka::othello
