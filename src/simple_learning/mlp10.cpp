#include "simple_learning/mlp10.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>

#include "kadoka_othello/rules.hpp"
#include "simple_learning/rng.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 形の要素数（重みと偏り）。fixed architecture の値をここに一度だけ書く
constexpr std::size_t kDense1WeightCount = kHidden1Size * kInputSize;
constexpr std::size_t kDense2WeightCount = kHidden2Size * kHidden1Size;
constexpr std::size_t kPolicyWeightCount = kPolicySize * kHidden2Size;
constexpr std::size_t kValueWeightCount = 1 * kHidden2Size;

static_assert(kDense1WeightCount + kHidden1Size + kDense2WeightCount + kHidden2Size +
                  kPolicyWeightCount + kPolicySize + kValueWeightCount + 1 ==
              kParameterCount,
              "パラメータ数の定数が形の合計と一致しない");

// 要素の数を検査し、違えば例外を投げる
/*
{
  "責務": {
    "require_size": "重みの要素数が期待と違う時に例外を投げる（#313）"
  },
  "エラー": {
    "invalid_argument": "要素数が一致しない時"
  }
}
*/
void require_size(const std::vector<float>& values, std::size_t expected, const char* name) {
    if (values.size() != expected) {
        throw std::invalid_argument(std::string("重みの要素数が一致しない: ") + name);
    }
}

// 一つの値の ReLU（負なら 0）
/*
{
  "責務": {
    "relu": "一つの値の ReLU（負なら 0、それ以外は値のまま）を返す（#313）"
  }
}
*/
float relu(float value) noexcept {
    return value > 0.0f ? value : 0.0f;
}

}  // namespace

EncodedPosition encode_position(const Board& board, Player side) {
    if (board.size() != kBoardSize10) {
        throw std::invalid_argument("simple_learning は 10x10 の盤面だけを扱う");
    }

    EncodedPosition encoded;
    const Cell own = to_cell(side);
    const Cell opp = to_cell(opponent(side));
    std::size_t empty_count = 0;

    for (std::size_t row = 0; row < kBoardSize10; ++row) {
        for (std::size_t col = 0; col < kBoardSize10; ++col) {
            const std::size_t square = row * kBoardSize10 + col;
            const Cell cell = board.at({row, col});
            if (cell == own) {
                encoded.input[kOwnOffset + square] = 1.0f;
            } else if (cell == opp) {
                encoded.input[kOpponentOffset + square] = 1.0f;
            } else {
                ++empty_count;
            }
        }
    }

    // 合法手は手番側の視点で数える。合法手が無い時だけ pass を選べる
    const std::vector<Position> moves = rules::legal_moves(board, side);
    for (const Position& move : moves) {
        const std::size_t square = move.row * kBoardSize10 + move.col;
        encoded.input[kLegalOffset + square] = 1.0f;
        encoded.legal[square] = true;
    }
    if (moves.empty()) {
        encoded.legal[kPassIndex] = true;
    }

    encoded.input[kPhaseOffset] = static_cast<float>(empty_count) / 100.0f;
    return encoded;
}

void validate_network_shapes(const Network& network) {
    require_size(network.dense1_weight, kDense1WeightCount, "dense1.weight");
    require_size(network.dense1_bias, kHidden1Size, "dense1.bias");
    require_size(network.dense2_weight, kDense2WeightCount, "dense2.weight");
    require_size(network.dense2_bias, kHidden2Size, "dense2.bias");
    require_size(network.policy_weight, kPolicyWeightCount, "policy.weight");
    require_size(network.policy_bias, kPolicySize, "policy.bias");
    require_size(network.value_weight, kValueWeightCount, "value.weight");
    require_size(network.value_bias, 1, "value.bias");
}

bool network_is_finite(const Network& network) {
    const std::vector<float>* tensors[] = {
        &network.dense1_weight, &network.dense1_bias,
        &network.dense2_weight, &network.dense2_bias,
        &network.policy_weight, &network.policy_bias,
        &network.value_weight, &network.value_bias,
    };
    for (const std::vector<float>* tensor : tensors) {
        for (float value : *tensor) {
            if (!std::isfinite(value)) {
                return false;
            }
        }
    }
    return true;
}

Network initialize_network(std::uint64_t seed) {
    SplitMix64 rng{seed};

    // Xavier/Glorot uniform: 一様分布 [-limit, limit]、limit = sqrt(6 / (fan_in + fan_out))
    auto fill = [&rng](std::size_t count, std::size_t fan_in, std::size_t fan_out) {
        const double limit = std::sqrt(6.0 / static_cast<double>(fan_in + fan_out));
        std::vector<float> values(count);
        for (float& value : values) {
            value = static_cast<float>((rng.next_unit() * 2.0 - 1.0) * limit);
        }
        return values;
    };

    Network network;
    // 呼び出し順を固定する（テンソルごとに同じ乱数列を使うため）
    network.dense1_weight = fill(kDense1WeightCount, kInputSize, kHidden1Size);
    network.dense1_bias.assign(kHidden1Size, 0.0f);
    network.dense2_weight = fill(kDense2WeightCount, kHidden1Size, kHidden2Size);
    network.dense2_bias.assign(kHidden2Size, 0.0f);
    network.policy_weight = fill(kPolicyWeightCount, kHidden2Size, kPolicySize);
    network.policy_bias.assign(kPolicySize, 0.0f);
    network.value_weight = fill(kValueWeightCount, kHidden2Size, 1);
    network.value_bias.assign(1, 0.0f);
    return network;
}

std::vector<float> flatten_network(const Network& network) {
    validate_network_shapes(network);
    std::vector<float> flat;
    flat.reserve(kParameterCount);
    // canonical tensor order（artifact の network.json と同じ順）
    for (const std::vector<float>* tensor : {
             &network.dense1_weight, &network.dense1_bias,
             &network.dense2_weight, &network.dense2_bias,
             &network.policy_weight, &network.policy_bias,
             &network.value_weight, &network.value_bias}) {
        flat.insert(flat.end(), tensor->begin(), tensor->end());
    }
    return flat;
}

Network unflatten_network(const std::vector<float>& values) {
    if (values.size() != kParameterCount) {
        throw std::invalid_argument("パラメータの要素数が固定 architecture と一致しない");
    }
    Network network;
    auto take = [&values](std::size_t& offset, std::size_t count) {
        std::vector<float> part(values.begin() + static_cast<std::ptrdiff_t>(offset),
                                values.begin() + static_cast<std::ptrdiff_t>(offset + count));
        offset += count;
        return part;
    };
    std::size_t offset = 0;
    network.dense1_weight = take(offset, kDense1WeightCount);
    network.dense1_bias = take(offset, kHidden1Size);
    network.dense2_weight = take(offset, kDense2WeightCount);
    network.dense2_bias = take(offset, kHidden2Size);
    network.policy_weight = take(offset, kPolicyWeightCount);
    network.policy_bias = take(offset, kPolicySize);
    network.value_weight = take(offset, kValueWeightCount);
    network.value_bias = take(offset, 1);
    return network;
}

ForwardCache forward_cached(const Network& network, const EncodedInput& input) {
    validate_network_shapes(network);
    ForwardCache cache;

    // 第一隠れ層: 128 x 301 の行ごとに内積を取り、ReLU を通す
    for (std::size_t k = 0; k < kHidden1Size; ++k) {
        float sum = network.dense1_bias[k];
        const float* row = &network.dense1_weight[k * kInputSize];
        for (std::size_t m = 0; m < kInputSize; ++m) {
            sum += row[m] * input[m];
        }
        cache.hidden1[k] = relu(sum);
    }

    // 第二隠れ層: 64 x 128
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        float sum = network.dense2_bias[j];
        const float* row = &network.dense2_weight[j * kHidden1Size];
        for (std::size_t k = 0; k < kHidden1Size; ++k) {
            sum += row[k] * cache.hidden1[k];
        }
        cache.hidden2[j] = relu(sum);
    }

    // policy: 101 x 64 の raw logits（softmax は推論では使わない）
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        float sum = network.policy_bias[i];
        const float* row = &network.policy_weight[i * kHidden2Size];
        for (std::size_t j = 0; j < kHidden2Size; ++j) {
            sum += row[j] * cache.hidden2[j];
        }
        cache.output.logits[i] = sum;
    }

    // value: 1 x 64 の内積を tanh に通し、手番側視点の [-1, 1] にする
    float value_sum = network.value_bias[0];
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        value_sum += network.value_weight[j] * cache.hidden2[j];
    }
    cache.output.value = std::tanh(value_sum);
    return cache;
}

ForwardOutput forward(const Network& network, const EncodedInput& input) {
    return forward_cached(network, input).output;
}

std::size_t select_legal_index(const ForwardOutput& output, const LegalMask& legal) {
    bool found = false;
    std::size_t best = 0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) {
            continue;
        }
        // 厳密な > にして、同点なら先に見た（小さい）添字を残す
        if (!found || output.logits[i] > output.logits[best]) {
            best = i;
            found = true;
        }
    }
    if (!found) {
        throw std::invalid_argument("合法な添字が一つも無い");
    }
    return best;
}

Position index_to_square(std::size_t index) {
    if (index >= kSquareCount) {
        throw std::invalid_argument("盤面の添字は 0 以上 100 未満である必要がある");
    }
    return Position{index / kBoardSize10, index % kBoardSize10};
}

}  // namespace kadoka::othello::simple_learning
