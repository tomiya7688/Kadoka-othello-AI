#pragma once

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::othello {

// 外部 engine の入出力の形式名。1 行 1 局面の入力と、1 行 1 結果の出力を表す
inline constexpr const char* kExternalEngineProtocol = "kadoka.external_engine.v1";

/*
{
  "責務": { "ExternalEngineSpec": "外部 engine（Edax 等）を1つ動かすための設定を保持する（#204）" },
  "フィールド": {
    "id": "engine の識別子（manifest の id と同じ考え方）",
    "version": "engine の版。計測と provenance に残す",
    "command": "実行するコマンド。末尾に入力ファイルの path が付き、結果を標準出力へ書く",
    "license_spdx": "確認したライセンスの SPDX 識別子（例: GPL-3.0-only）。空なら実行しない",
    "license_confirmed": "利用者がライセンスを確認したことを示す印。偽なら実行せず拒否する",
    "work_dir": "入出力ファイルを置く作業用フォルダ。リポジトリの中に置かない"
  },
  "補足": [
    "バイナリとデータはリポジトリに入れない。利用者が作業用フォルダに用意したものだけを command で指す",
    "ライセンスが確認できない engine は、枠があっても動かない（安全側の既定）"
  ]
}
*/
struct ExternalEngineSpec {
    std::string id;
    std::string version;
    std::string command;
    std::string license_spdx;
    bool license_confirmed{false};
    std::string work_dir;
};

/*
{
  "責務": { "ExternalEngineRequest": "外部 engine に渡す1局面（盤面と手番）を保持する（#204）" },
  "フィールド": {
    "board": "盤面。正方形。サイズは 6・8・10 のいずれかを想定する",
    "side": "手番"
  }
}
*/
struct ExternalEngineRequest {
    Board board;
    Player side{Player::Black};
};

/*
{
  "責務": { "ExternalEngineResult": "外部 engine の1局面ぶんの結果を保持する（#204）" },
  "フィールド": {
    "move": "選んだ手。合法手が無い（パス）時は空",
    "score": "engine の評価値（整数）"
  }
}
*/
struct ExternalEngineResult {
    std::optional<Position> move;
    std::int64_t score{0};
};

/*
{
  "責務": { "encode_external_engine_request_line": "1局面を入力ファイルの1行の文字列にする（決定的）" },
  "処理": [
    "盤面を行優先で、黒を X、白を O、空を . として並べる",
    "空白を1つ置き、手番を X（黒）か O（白）で書く"
  ],
  "引数": {
    "board": "書き出す盤面",
    "side": "手番"
  },
  "戻り値": { "string": "改行を含まない1行の文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string encode_external_engine_request_line(const Board& board, Player side);

/*
{
  "責務": { "run_external_engine_batch": "外部 engine に局面の列をまとめて渡し、局面と同じ順の結果を受け取る（#204）" },
  "処理": [
    "spec の license_confirmed が偽、または id・version・command・license_spdx・work_dir のいずれかが空なら拒否する",
    "局面を1行ずつ work_dir の入力ファイルへ書く",
    "command に入力ファイルを渡して実行し、標準出力を work_dir の出力ファイルへ受ける",
    "出力は局面と同じ行数で、各行は「row col score」（手）または「pass score」（パス）の形式とする",
    "手は合法手でなければ拒否する。パスは合法手が無い局面だけで許す"
  ],
  "引数": {
    "spec": "engine の設定",
    "requests": "評価する局面の列"
  },
  "戻り値": { "vector<ExternalEngineResult>": "局面と同じ順の結果" },
  "エラー": {
    "invalid_argument": "ライセンス未確認、必須項目の欠落",
    "runtime_error": "実行が失敗した、出力の行数が違う、形式が不正、合法でない手を返した"
  },
  "副作用": "work_dir に入出力ファイルを書き、command を子プロセスとして実行する",
  "補足": ["検証手順は doc/multi-engine-relabeling.md の外部 engine の節を参照する"]
}
*/
[[nodiscard]] std::vector<ExternalEngineResult> run_external_engine_batch(
    const ExternalEngineSpec& spec,
    const std::vector<ExternalEngineRequest>& requests);

}  // namespace kadoka::othello
