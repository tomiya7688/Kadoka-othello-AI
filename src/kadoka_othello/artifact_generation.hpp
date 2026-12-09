#pragma once

#include <filesystem>
#include <functional>

namespace kadoka::othello {

/*
{
  "責務": { "write_generation_atomically": "成果物のディレクトリを、一時のディレクトリへ書いてから一度に名前を変えて確定する（#410）" },
  "処理": [
    "<final>.staging へ writer で書く。writer が失敗すれば一時のディレクトリを消し、<final> は作らない",
    "writer が成功した後に <final> を作る。<final> が既にあれば拒否する（既存の世代を上書きしない）",
    "一時のディレクトリは確定の時に名前を変えるので、途中で止まっても <final> は部分的にならない"
  ],
  "引数": {
    "final_directory": "確定させるディレクトリの場所（まだ無いこと）",
    "writer": "一時のディレクトリへ中身を書く関数"
  },
  "副作用": "成功すると <final> を作る。失敗すると一時のディレクトリを消す",
  "エラー": { "runtime_error": "<final> が既にある時、または writer・名前の変更が失敗した時（<final> は作らない）" }
}
*/
void write_generation_atomically(
    const std::filesystem::path& final_directory,
    const std::function<void(const std::filesystem::path&)>& writer);

}  // namespace kadoka::othello
