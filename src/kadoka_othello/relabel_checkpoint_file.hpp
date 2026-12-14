#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "kadoka_othello/relabel_checkpoint.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "CheckpointFileStatus": "checkpoint ファイルを読んだ結果の区分を表す" },
  "補足": [
    "Missing: ファイルが無い。新しい run として最初から実行する",
    "Loaded: 読めて検証も通った。run_id が今回の入力と一致するかは呼び出し側が確かめる",
    "Rejected: 読めない・旧形式・破損。checkpoint を使わず、最初から実行する"
  ]
}
*/
enum class CheckpointFileStatus {
    Missing,
    Loaded,
    Rejected,
};

/*
{
  "責務": { "CheckpointFileLoad": "checkpoint ファイルの読み込み結果を保持する" },
  "フィールド": {
    "status": "読んだ結果の区分",
    "checkpoint": "Loaded の時の checkpoint。それ以外では空",
    "raw_text": "読んだ生のテキスト。Rejected の時に世代の識別子を作るために使う",
    "rejection_reason": "Rejected の時の理由（JSON の検証エラーの文言など）"
  }
}
*/
struct CheckpointFileLoad {
    CheckpointFileStatus status{CheckpointFileStatus::Missing};
    RelabelCheckpoint checkpoint;
    std::string raw_text;
    std::string rejection_reason;
};

/*
{
  "責務": { "fnv1a64_hex": "文字列から決定的な 64 bit の hash を作り、16 桁の小文字 hex で返す" },
  "処理": [
    "FNV-1a 64 bit で全バイトを畳み込む",
    "値を上位桁から 16 桁の hex にする"
  ],
  "引数": { "text": "hash を取る文字列" },
  "戻り値": { "string": "16 桁の小文字 hex" },
  "副作用": "なし",
  "補足": ["run_id の採番と、破損した checkpoint の世代の識別子に使う。暗号学的な強さは求めない"]
}
*/
[[nodiscard]] std::string fnv1a64_hex(std::string_view text);

/*
{
  "責務": { "load_relabel_checkpoint_file": "checkpoint ファイルを読み、状態を区分して返す" },
  "処理": [
    "ファイルが存在しなければ Missing を返す",
    "読めなければ Rejected を返す（理由に読めない旨を入れる）",
    "relabel_checkpoint_from_json で読み、失敗したら Rejected を返す（旧形式・破損を含む）"
  ],
  "引数": { "path": "checkpoint ファイルのパス" },
  "戻り値": { "CheckpointFileLoad": "読み込みの区分と内容" },
  "エラー": "例外は投げない。読めない・不正な内容はすべて Rejected として返す",
  "副作用": "ファイルを読むだけで書き換えない"
}
*/
[[nodiscard]] CheckpointFileLoad load_relabel_checkpoint_file(
    const std::string& path);

/*
{
  "責務": { "write_relabel_checkpoint_file": "checkpoint を一時ファイルに書いてから rename で置き換え、途中で壊れた内容を残さない" },
  "処理": [
    "relabel_checkpoint_to_json の結果に改行を付けて '<path>.tmp' に書く",
    "書き込みの状態を確かめてから閉じる",
    "std::filesystem::rename で path へ置き換える（同じ親ディレクトリ内なので原子的な置き換えになる）"
  ],
  "引数": {
    "path": "書き出し先のパス",
    "checkpoint": "書き出す checkpoint"
  },
  "エラー": { "std::runtime_error": "一時ファイルを作れない・書けない・置き換えられない時。checkpoint の内容が不正なら std::invalid_argument" },
  "副作用": "path を置き換える。成功時は一時ファイルを残さない",
  "補足": ["fsync は行わない。電源断への耐性は対象外（プロセスの中断に対する耐性のみ）"]
}
*/
void write_relabel_checkpoint_file(
    const std::string& path,
    const RelabelCheckpoint& checkpoint);

}  // namespace kadoka::othello
