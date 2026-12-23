#pragma once
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/path_heads.hpp"

namespace kadoka::othello::simple_learning {

// 状態表現の種類。position-only は局面（盤面と手番）だけを入力にし、history-aware は経路の補助特徴を後ろに足す（#101）
enum class StateRepresentation {
    kPositionOnly,
    kHistoryAware,
};

// history-aware の入力次元（局面の 301 次元の後ろに経路の補助特徴 4 次元を足した 305）
inline constexpr std::size_t kHistoryAwareInputSize = kInputSize + kPathFeatureSize;

// 表現の版の識別子。artifact へ書く時の名前に使う（経路の schema の版 kPathHistorySchemaV1 とは別の識別子）
inline constexpr std::string_view kStateRepresentationPositionOnlyV1 = "kadoka.simple_learning.state.position_only.v1";
inline constexpr std::string_view kStateRepresentationHistoryAwareV1 = "kadoka.simple_learning.state.history_aware.v1";

/*
{
  "責務": { "state_input_size": "状態表現ごとの入力ベクトルの次元を返す（#101）" },
  "引数": { "representation": "状態表現の種類" },
  "戻り値": { "size_t": "position-only は 301、history-aware は 305" }
}
*/
[[nodiscard]] std::size_t state_input_size(StateRepresentation representation);

/*
{
  "責務": { "state_representation_name": "状態表現の版の識別子（文字列）を返す（#101）" },
  "引数": { "representation": "状態表現の種類" },
  "戻り値": { "string_view": "position-only・history-aware の版の識別子" }
}
*/
[[nodiscard]] std::string_view state_representation_name(StateRepresentation representation);

/*
{
  "責務": { "parse_state_representation": "版の識別子から状態表現の種類を求める（#101）" },
  "引数": { "name": "state_representation_name が返した識別子" },
  "戻り値": { "StateRepresentation": "対応する種類" },
  "エラー": { "invalid_argument": "知らない識別子の時" }
}
*/
[[nodiscard]] StateRepresentation parse_state_representation(const std::string& name);

/*
{
  "責務": { "encode_state_input": "盤面・手番・経路から、指定した状態表現の入力ベクトルを作る（#101）" },
  "処理": [
    "encode_position で局面の 301 次元の入力を作る（position-only はこの値そのもの）",
    "history-aware の時だけ、encode_path_features で経路の補助特徴 4 次元を後ろに足す",
    "position-only は経路を読まない。同じ盤面なら、どの経路でも同じベクトルになる"
  ],
  "引数": {
    "board": "盤面（一辺は 10 でなければならない）",
    "side": "手番側（視点の側）",
    "history": "この局面に至った経路（既定は空。position-only では使わない）",
    "representation": "状態表現の種類（既定は position-only）"
  },
  "戻り値": { "vector<float>": "状態表現の次元（state_input_size と同じ長さ）の入力ベクトル" },
  "エラー": { "invalid_argument": "盤面の一辺が 10 でない時、または history-aware で経路の添字が pass を超える時" },
  "補足": "history-aware の空の経路は、局面の入力の後ろに 0 が 4 個並ぶ。経路が違えば、history-aware の入力は（特徴が違う時に）変わる"
}
*/
[[nodiscard]] std::vector<float> encode_state_input(
    const Board& board,
    Player side,
    const PathHistory& history = {},
    StateRepresentation representation = StateRepresentation::kPositionOnly);

}  // namespace kadoka::othello::simple_learning
