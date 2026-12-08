#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace kadoka::othello {

/*
{
  "責務": { "artifact fingerprint": "AI package の成果物（モデル・定石・探索木など）の内容を識別する文字列を作る（#445）" },
  "形式": "fnv1a64:<16桁の小文字の16進数>",
  "補足": [
    "FNV-1a 64 bit を使う。改ざんに対する暗号学的な保証はなく、参照の取り違えと破損の検出が目的",
    "リーグの参加者 ID の内容ハッシュと同じ計算を使う"
  ]
}
*/
inline constexpr std::string_view kFingerprintPrefix = "fnv1a64:";

/*
{
  "責務": { "fingerprint_bytes": "メモリ上の内容から fingerprint 文字列を作る（#445）" },
  "引数": { "bytes": "識別する内容" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" }
}
*/
[[nodiscard]] std::string fingerprint_bytes(std::string_view bytes) noexcept;

/*
{
  "責務": { "fingerprint_file": "ファイルの内容から fingerprint 文字列を作る（#445）" },
  "処理": [
    "バイナリとして開き、一定の大きさずつ読んで FNV-1a 64 bit を更新する",
    "ファイル全体をメモリに置かない"
  ],
  "引数": { "path": "識別するファイルのパス" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "エラー": { "runtime_error": "ファイルを開けない、または読めない時" }
}
*/
[[nodiscard]] std::string fingerprint_file(const std::string& path);

/*
{
  "責務": { "is_valid_fingerprint": "文字列が fingerprint の形式に合うかを確かめる（#445）" },
  "処理": [
    "接頭辞 fnv1a64: の後に小文字の16進数が16桁あるかを見る",
    "内容が一致するかは見ない"
  ],
  "引数": { "text": "確かめる文字列" },
  "戻り値": { "bool": "形式が正しければ true" }
}
*/
[[nodiscard]] bool is_valid_fingerprint(std::string_view text) noexcept;

}  // namespace kadoka::othello
