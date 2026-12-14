#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"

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

/*
{
  "責務": { "write_generation_manifest": "世代のディレクトリに、envelope と各ファイルの sha256 を書いた generation.json を作る（#410・整合性）" },
  "処理": [
    "envelope を validate_envelope で確かめ、各ファイルの sha256 を sha256_of_file で求める",
    "generation.json に envelope の記録と、ファイル名と sha256 の一覧を書く。ファイル名は相対の単純な名前だけ"
  ],
  "引数": {
    "directory": "世代のディレクトリ（既にあり、ファイルが書かれていること）",
    "envelope": "この世代の envelope",
    "file_names": "世代に含めるファイル名"
  },
  "副作用": "directory/generation.json を作る",
  "エラー": { "invalid_argument": "ファイル名が単純でない、または envelope が不正な時" }
}
*/
void write_generation_manifest(
    const std::filesystem::path& directory,
    const ArtifactEnvelope& envelope,
    const std::vector<std::string>& file_names);

/*
{
  "責務": { "verify_generation_manifest": "generation.json の sha256 と、ファイルの現在の内容が一致することを確かめる（#410・改ざんの検出）" },
  "処理": [
    "generation.json を読み、envelope の fingerprint が内容と一致することを確かめる",
    "記録された各ファイルの sha256 が、今のファイルの内容と一致することを確かめる。欠けたファイルも拒否する"
  ],
  "引数": { "directory": "検査する世代のディレクトリ" },
  "エラー": { "runtime_error": "manifest が無い・読めない、ファイルが欠けた、または sha256 が一致しない時" }
}
*/
void verify_generation_manifest(const std::filesystem::path& directory);

}  // namespace kadoka::othello
