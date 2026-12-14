#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::simple_learning {

// 固定の architecture の識別名（mlp10 の v1）
inline constexpr std::string_view kArchitectureIdMlp10V1 = "kadoka.simple_learning.mlp10.v1";
// 手の表現の版（#407 の kadoka.move.row_col.v1 と同じ識別名。Creator 側の定義とは tests で一致を確かめる）
inline constexpr std::string_view kSimpleLearningMoveEncodingV1 = "kadoka.move.row_col.v1";
// 入力契約の識別名（runtime の core_state の版と同じ。盤面は kadoka.core_state.v1 の意味で読む）
inline constexpr std::string_view kSimpleLearningInputContractV1 = "kadoka.core_state.v1";
// artifact の engine 識別名
inline constexpr std::string_view kEngineSimpleLearningV1 = "kadoka.simple_learning.v1";
// network.json の形式の識別名
inline constexpr std::string_view kNetworkFormatV1 = "kadoka.simple_learning.network.v1";
// v1 が扱う盤面の一辺（10x10 だけを扱う）
inline constexpr std::size_t kBoardSize10 = 10;
// 盤面のマス数（0..99 が row-major の位置、100 が pass）
inline constexpr std::size_t kSquareCount = 100;
// pass を表す policy の添字
inline constexpr std::size_t kPassIndex = 100;
// policy の logit 数（マス 100 + pass 1）
inline constexpr std::size_t kPolicySize = 101;
// 入力の長さ（自石 100・相手石 100・合法手マスク 100・段階 1）
inline constexpr std::size_t kInputSize = 301;
// 第一隠れ層の幅
inline constexpr std::size_t kHidden1Size = 128;
// 第二隠れ層の幅
inline constexpr std::size_t kHidden2Size = 64;
// 全パラメータ数（重みと偏りの合計）
inline constexpr std::size_t kParameterCount = 53542;

// 入力の各区間の開始位置（自石・相手石・合法手・段階）
inline constexpr std::size_t kOwnOffset = 0;
inline constexpr std::size_t kOpponentOffset = 100;
inline constexpr std::size_t kLegalOffset = 200;
inline constexpr std::size_t kPhaseOffset = 300;

// 301 次元の入力
using EncodedInput = std::array<float, kInputSize>;
// 101 個の policy の合法性マスク（true の添字だけが選べる）
using LegalMask = std::array<bool, kPolicySize>;

/*
{
  "責務": { "Network": "固定 architecture（301→128→64、policy 101、value 1）の重みと偏りを保持する（#313）" },
  "フィールド": {
    "dense1_weight": "128 x 301 の重み（行が出力、row-major）",
    "dense1_bias": "128 個の偏り",
    "dense2_weight": "64 x 128 の重み（row-major）",
    "dense2_bias": "64 個の偏り",
    "policy_weight": "101 x 64 の重み（row-major）",
    "policy_bias": "101 個の偏り",
    "value_weight": "1 x 64 の重み（row-major）",
    "value_bias": "1 個の偏り"
  },
  "補足": "形の検査は validate_network_shapes で行う。artifact の tensor order は flatten_network の順と同じ"
}
*/
struct Network {
    std::vector<float> dense1_weight;
    std::vector<float> dense1_bias;
    std::vector<float> dense2_weight;
    std::vector<float> dense2_bias;
    std::vector<float> policy_weight;
    std::vector<float> policy_bias;
    std::vector<float> value_weight;
    std::vector<float> value_bias;
};

/*
{
  "責務": { "EncodedPosition": "1 局面の入力と policy の合法性マスクを保持する（#313）" },
  "フィールド": {
    "input": "301 次元の入力（自石・相手石・合法手・段階）",
    "legal": "policy の 101 個の添字のうち選べるもの（合法手、または手が無い時の pass）"
  }
}
*/
struct EncodedPosition {
    EncodedInput input{};
    LegalMask legal{};
};

/*
{
  "責務": { "ForwardOutput": "推論の出力（policy の raw logits と tanh 済みの value）を保持する（#313）" },
  "フィールド": {
    "logits": "101 個の policy の raw logits（softmax 前）",
    "value": "側に手番の期待 WDL 値（-1 以上 1 以下、手番側視点）"
  }
}
*/
struct ForwardOutput {
    std::array<float, kPolicySize> logits{};
    float value{0.0f};
};

/*
{
  "責務": { "ForwardCache": "学習の逆伝播に必要な中間値（隠れ層の出力）を保持する（#313）" },
  "フィールド": {
    "hidden1": "第一隠れ層の ReLU 後の出力（128）",
    "hidden2": "第二隠れ層の ReLU 後の出力（64）",
    "output": "推論の出力"
  }
}
*/
struct ForwardCache {
    std::array<float, kHidden1Size> hidden1{};
    std::array<float, kHidden2Size> hidden2{};
    ForwardOutput output{};
};

/*
{
  "責務": { "encode_position": "盤面を手番側視点の 301 次元入力と合法性マスクに変換する（#313）" },
  "処理": [
    "自石（手番側）と相手石を各 100 マスの row-major で並べる",
    "手番側の合法手を合法手マスクに立てる。合法手が無い時は pass の添字を立てる",
    "段階は空きマス数を 100 で割った値とする"
  ],
  "引数": {
    "board": "盤面（一辺は 10 でなければならない）",
    "side": "手番側（視点の側）"
  },
  "戻り値": { "EncodedPosition": "入力と合法性マスク" },
  "エラー": { "invalid_argument": "盤面の一辺が 10 でない時" },
  "補足": "色反転と手番反転の両方をした局面は、同じ入力になる（対称性の検査で固定）"
}
*/
[[nodiscard]] EncodedPosition encode_position(const Board& board, Player side);

/*
{
  "責務": { "validate_network_shapes": "各層の重み・偏りの要素数が固定 architecture と一致するかを検査する（#313）" },
  "引数": { "network": "検査する重み" },
  "エラー": { "invalid_argument": "いずれかの要素数が一致しない時" }
}
*/
void validate_network_shapes(const Network& network);

/*
{
  "責務": { "network_is_finite": "全ての重みと偏りが有限値（NaN・Inf でない）かを返す（#313）" },
  "引数": { "network": "検査する重み（形は検査済みであること）" },
  "戻り値": { "bool": "全て有限なら true" }
}
*/
[[nodiscard]] bool network_is_finite(const Network& network);

/*
{
  "責務": { "initialize_network": "seed から Xavier/Glorot uniform で重みを初期化する（#313）" },
  "処理": [
    "乱数は SplitMix64 の自前実装を使い、処理系の分布実装に依らず同じ値を得る",
    "各重みは一様分布 [-limit, limit] で、limit は sqrt(6 / (入力数 + 出力数))",
    "偏りは 0 とする"
  ],
  "引数": { "seed": "初期化の seed（Training Run の metadata に保存する）" },
  "戻り値": { "Network": "初期化した重み" }
}
*/
[[nodiscard]] Network initialize_network(std::uint64_t seed);

/*
{
  "責務": { "flatten_network": "重みを canonical tensor order（dense1 w/b, dense2 w/b, policy w/b, value w/b）の一次元配列にする（#313）" },
  "引数": { "network": "重み（形は検査済みであること）" },
  "戻り値": { "vector<float>": "parameter 数の要素を持つ配列" },
  "エラー": { "invalid_argument": "形が一致しない時" }
}
*/
[[nodiscard]] std::vector<float> flatten_network(const Network& network);

/*
{
  "責務": { "unflatten_network": "canonical tensor order の一次元配列から重みを作る（#313）" },
  "引数": { "values": "parameter 数の要素を持つ配列" },
  "戻り値": { "Network": "作った重み" },
  "エラー": { "invalid_argument": "要素数が parameter 数と一致しない時" }
}
*/
[[nodiscard]] Network unflatten_network(const std::vector<float>& values);

/*
{
  "責務": { "forward_cached": "推論を行い、学習に必要な中間値も返す（#313）" },
  "処理": [
    "301 → 128（ReLU）→ 64（ReLU）の隠れ層を通す",
    "64 → 101 の policy logits（raw）と 64 → 1 の value（tanh）を求める"
  ],
  "引数": {
    "network": "重み（形は検査済みであること）",
    "input": "301 次元の入力"
  },
  "戻り値": { "ForwardCache": "出力と隠れ層の値" },
  "補足": "浮動小数の演算順を固定し、同じ入力と重みなら同じビットの結果になる"
}
*/
[[nodiscard]] ForwardCache forward_cached(const Network& network, const EncodedInput& input);

/*
{
  "責務": { "forward": "推論を行い、policy の raw logits と value を返す（#313）" },
  "引数": {
    "network": "重み（形は検査済みであること）",
    "input": "301 次元の入力"
  },
  "戻り値": { "ForwardOutput": "logits と tanh 済みの value" }
}
*/
[[nodiscard]] ForwardOutput forward(const Network& network, const EncodedInput& input);

/*
{
  "責務": { "select_legal_index": "合法な添字のうち logit が最大のものを選ぶ（softmax は使わない）（#313）" },
  "処理": [
    "合法性マスクが立つ添字だけを比べ、最大の logit の添字を返す",
    "同点なら小さい添字を選ぶ（決定的な結果にする）"
  ],
  "引数": {
    "output": "推論の出力",
    "legal": "選べる添字のマスク"
  },
  "戻り値": { "size_t": "選んだ添字（0 以上 101 未満）" },
  "エラー": { "invalid_argument": "合法な添字が 1 つも無い時" }
}
*/
[[nodiscard]] std::size_t select_legal_index(const ForwardOutput& output, const LegalMask& legal);

/*
{
  "責務": { "index_to_square": "policy の添字（0..99）を盤面の位置（row-major）に変換する（#313）" },
  "引数": { "index": "policy の添字（0 以上 100 未満）" },
  "戻り値": { "Position": "行と列（row = index / 10, col = index % 10）" },
  "エラー": { "invalid_argument": "添字が 0 以上 100 未満でない時（pass は含まない）" }
}
*/
[[nodiscard]] Position index_to_square(std::size_t index);

}  // namespace kadoka::othello::simple_learning
