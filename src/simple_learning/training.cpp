#include "simple_learning/training.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/rules.hpp"
#include "simple_learning/rng.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 目標分布の合計の許容誤差（float の丸めを許す）
constexpr double kTargetSumTolerance = 1e-5;

/*
{
  "責務": { "PendingPosition": "自己対局の途中の局面を、終局の結果を待つ間だけ保持する" },
  "フィールド": {
    "board": "局面",
    "side": "手番側",
    "best": "policy の目標（同値の最善手の添字）"
  }
}
*/
struct PendingPosition {
    Board board;
    Player side{Player::Black};
    std::vector<std::size_t> best;
};

// 手番側視点の WDL（勝ち +1・引き分け 0・負け -1）を石数から求める
/*
{
  "責務": {
    "wdl_from_discs": "手番側視点の WDL（勝ち +1・引き分け 0・負け -1）を石数から求める（#313）"
  },
  "戻り値": {
    "float": "-1・0・+1 のいずれか"
  }
}
*/
float wdl_from_discs(const Board& board, Player side) {
    const std::size_t black = board.count(Cell::Black);
    const std::size_t white = board.count(Cell::White);
    if (black == white) {
        return 0.0f;
    }
    const bool black_wins = black > white;
    const bool side_wins = (side == Player::Black) == black_wins;
    return side_wins ? 1.0f : -1.0f;
}

// 例の検査: 入力・目標・合法性が学習の前提を満たすかを確かめる
/*
{
  "責務": {
    "validate_example": "学習の例が前提（値の範囲・目標の合計・合法性・有限性）を満たすかを検査する（#313）"
  },
  "エラー": {
    "invalid_argument": "いずれかを満たさない時"
  }
}
*/
void validate_example(const TrainingExample& example) {
    if (!std::isfinite(example.value_target) || example.value_target < -1.0f || example.value_target > 1.0f) {
        throw std::invalid_argument("value の目標は -1 以上 1 以下でなければならない");
    }
    double sum = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        const float target = example.policy_target[i];
        if (!std::isfinite(target) || target < 0.0f) {
            throw std::invalid_argument("policy の目標は 0 以上の有限値でなければならない");
        }
        if (target > 0.0f && !example.legal[i]) {
            throw std::invalid_argument("policy の目標が合法でない添字に質量を持つ");
        }
        sum += target;
    }
    if (std::fabs(sum - 1.0) > kTargetSumTolerance) {
        throw std::invalid_argument("policy の目標の合計は 1 でなければならない");
    }
    for (float value : example.input) {
        if (!std::isfinite(value)) {
            throw std::invalid_argument("入力に有限でない値がある");
        }
    }
}

// 1 例で SGD の 1 回の更新を行い、その例の損失を返す
/*
{
  "責務": {
    "sgd_step": "1 例で SGD の 1 回の更新を行い、その例の損失を返す（#313）"
  },
  "副作用": "network の重みを更新する",
  "戻り値": {
    "double": "policy 交差エントロピーと重み付き value 二乗誤差の和"
  }
}
*/
double sgd_step(Network& network, const TrainingExample& example, float learning_rate, float value_weight) {
    const ForwardCache cache = forward_cached(network, example.input);
    const auto& h1 = cache.hidden1;
    const auto& h2 = cache.hidden2;

    // policy: 合法な添字だけの softmax と交差エントロピー（数値安定のため最大値を引く）
    float max_logit = 0.0f;
    bool found = false;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!example.legal[i]) continue;
        if (!found || cache.output.logits[i] > max_logit) {
            max_logit = cache.output.logits[i];
            found = true;
        }
    }
    if (!found) {
        throw std::invalid_argument("合法な添字が無い例は学習できない");
    }
    double partition = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (example.legal[i]) {
            partition += std::exp(static_cast<double>(cache.output.logits[i] - max_logit));
        }
    }
    const double log_partition = std::log(partition);

    double loss = 0.0;
    std::array<float, kPolicySize> grad_logits{};
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!example.legal[i]) continue;
        const double log_p = static_cast<double>(cache.output.logits[i] - max_logit) - log_partition;
        const double target = example.policy_target[i];
        if (target > 0.0) {
            loss -= target * log_p;
        }
        // softmax 交差エントロピーの勾配は（確率 − 目標）
        grad_logits[i] = static_cast<float>(std::exp(log_p) - target);
    }

    // value: tanh 出力と目標の二乗誤差。勾配は tanh の微分を掛けたもの
    const float v = cache.output.value;
    const float diff = v - example.value_target;
    loss += static_cast<double>(value_weight) * static_cast<double>(diff) * static_cast<double>(diff);
    const float grad_value_pre = value_weight * 2.0f * diff * (1.0f - v * v);

    // 逆伝播: 上の層の重みを更新する前に、下の層へ渡す勾配を求める
    std::array<float, kHidden2Size> grad_h2{};
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        float sum = grad_value_pre * network.value_weight[j];
        for (std::size_t i = 0; i < kPolicySize; ++i) {
            if (grad_logits[i] != 0.0f) {
                sum += grad_logits[i] * network.policy_weight[i * kHidden2Size + j];
            }
        }
        grad_h2[j] = sum;
    }

    // 出力層の更新（policy と value）
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (grad_logits[i] == 0.0f) continue;
        float* row = &network.policy_weight[i * kHidden2Size];
        for (std::size_t j = 0; j < kHidden2Size; ++j) {
            row[j] -= learning_rate * grad_logits[i] * h2[j];
        }
        network.policy_bias[i] -= learning_rate * grad_logits[i];
    }
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        network.value_weight[j] -= learning_rate * grad_value_pre * h2[j];
    }
    network.value_bias[0] -= learning_rate * grad_value_pre;

    // 第二隠れ層（ReLU の微分は出力が正の所だけ 1）。下の層へ渡す勾配を先に求める
    std::array<float, kHidden1Size> grad_h1{};
    for (std::size_t k = 0; k < kHidden1Size; ++k) {
        float sum = 0.0f;
        for (std::size_t j = 0; j < kHidden2Size; ++j) {
            if (h2[j] > 0.0f) {
                sum += grad_h2[j] * network.dense2_weight[j * kHidden1Size + k];
            }
        }
        grad_h1[k] = sum;
    }
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        if (h2[j] <= 0.0f) continue;
        const float grad = grad_h2[j];
        float* row = &network.dense2_weight[j * kHidden1Size];
        for (std::size_t k = 0; k < kHidden1Size; ++k) {
            row[k] -= learning_rate * grad * h1[k];
        }
        network.dense2_bias[j] -= learning_rate * grad;
    }

    // 第一隠れ層の更新
    for (std::size_t k = 0; k < kHidden1Size; ++k) {
        if (h1[k] <= 0.0f) continue;
        const float grad = grad_h1[k];
        float* row = &network.dense1_weight[k * kInputSize];
        for (std::size_t m = 0; m < kInputSize; ++m) {
            row[m] -= learning_rate * grad * example.input[m];
        }
        network.dense1_bias[k] -= learning_rate * grad;
    }

    return loss;
}

}  // namespace

TrainingExample make_training_example(
    const Board& board,
    Player side,
    const std::vector<std::size_t>& best_indices,
    double value_target) {
    const EncodedPosition encoded = encode_position(board, side);
    if (best_indices.empty()) {
        throw std::invalid_argument("最善手の添字は一つ以上必要");
    }
    if (!std::isfinite(value_target) || value_target < -1.0 || value_target > 1.0) {
        throw std::invalid_argument("value の目標は -1 以上 1 以下でなければならない");
    }

    TrainingExample example;
    example.input = encoded.input;
    example.legal = encoded.legal;
    example.value_target = static_cast<float>(value_target);

    LegalMask seen{};
    for (std::size_t index : best_indices) {
        if (index >= kPolicySize || !encoded.legal[index]) {
            throw std::invalid_argument("最善手の添字が合法でない");
        }
        if (seen[index]) {
            throw std::invalid_argument("最善手の添字が重複している");
        }
        seen[index] = true;
    }
    // 同値の最善手へ一様に質量を配る
    const float share = 1.0f / static_cast<float>(best_indices.size());
    for (std::size_t index : best_indices) {
        example.policy_target[index] = share;
    }
    return example;
}

TrainReport train(
    Network& network,
    const std::vector<TrainingExample>& examples,
    const TrainOptions& options) {
    validate_network_shapes(network);
    if (!network_is_finite(network)) {
        throw std::invalid_argument("NaN または Inf の重みからは学習できない");
    }
    if (!std::isfinite(options.learning_rate) || options.learning_rate <= 0.0f) {
        throw std::invalid_argument("学習率は 0 より大きく有限でなければならない");
    }
    if (options.epochs == 0) {
        throw std::invalid_argument("epoch 数は 1 以上でなければならない");
    }
    if (!std::isfinite(options.value_loss_weight) || options.value_loss_weight < 0.0f) {
        throw std::invalid_argument("value 損失の重みは 0 以上の有限値でなければならない");
    }
    if (examples.empty()) {
        throw std::invalid_argument("学習の例が無い");
    }
    for (const TrainingExample& example : examples) {
        validate_example(example);
    }

    TrainReport report;
    SplitMix64 rng{options.shuffle_seed};
    std::vector<std::size_t> order(examples.size());
    std::iota(order.begin(), order.end(), std::size_t{0});

    for (std::size_t epoch = 0; epoch < options.epochs; ++epoch) {
        // Fisher-Yates で並べ替える（同じ seed なら同じ順番）
        for (std::size_t i = order.size(); i > 1; --i) {
            std::swap(order[i - 1], order[rng.next_index(i)]);
        }
        double total = 0.0;
        for (std::size_t index : order) {
            total += sgd_step(network, examples[index], options.learning_rate, options.value_loss_weight);
            ++report.updates;
        }
        report.epoch_loss.push_back(total / static_cast<double>(examples.size()));
    }
    return report;
}

void validate_training_example(const TrainingExample& example) {
    validate_example(example);
}

double train_one_example(
    Network& network,
    const TrainingExample& example,
    float learning_rate,
    float value_loss_weight) {
    if (!std::isfinite(learning_rate) || learning_rate <= 0.0f) {
        throw std::invalid_argument("学習率は 0 より大きく有限でなければならない");
    }
    if (!std::isfinite(value_loss_weight) || value_loss_weight < 0.0f) {
        throw std::invalid_argument("value 損失の重みは 0 以上の有限値でなければならない");
    }
    validate_example(example);
    return sgd_step(network, example, learning_rate, value_loss_weight);
}

std::vector<std::vector<TrainingExample>> make_synthetic_games(std::uint64_t seed, std::size_t games) {
    SplitMix64 rng{seed};
    std::vector<std::vector<TrainingExample>> all_games;
    all_games.reserve(games);

    for (std::size_t game = 0; game < games; ++game) {
        std::vector<TrainingExample> examples;
        Board board(kBoardSize10);
        board.reset();
        Player side = Player::Black;
        std::vector<PendingPosition> pending;

        while (true) {
            const std::vector<Position> moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                const Player other = opponent(side);
                if (!rules::has_legal_move(board, other)) {
                    break;  // 両側が打てない：終局
                }
                // 手番側だけが pass する局面も例にする（policy は pass への質量）
                pending.push_back({board, side, {kPassIndex}});
                side = other;
                continue;
            }

            std::vector<std::size_t> best;
            best.reserve(moves.size());
            for (const Position& move : moves) {
                best.push_back(move.row * kBoardSize10 + move.col);
            }
            pending.push_back({board, side, best});

            const Position chosen = moves[rng.next_index(moves.size())];
            rules::apply_move(board, chosen, side);
            side = opponent(side);
        }

        // 終局の石数から、各局面の手番側視点の WDL を決める
        for (const PendingPosition& position : pending) {
            const float wdl = wdl_from_discs(board, position.side);
            examples.push_back(make_training_example(
                position.board, position.side, position.best, static_cast<double>(wdl)));
        }
        all_games.push_back(std::move(examples));
    }
    return all_games;
}

std::vector<TrainingExample> make_synthetic_examples(std::uint64_t seed, std::size_t games) {
    // 局ごとの例を連結する（乱数の進み方は make_synthetic_games と同じ）
    std::vector<TrainingExample> examples;
    for (std::vector<TrainingExample>& game : make_synthetic_games(seed, games)) {
        examples.insert(examples.end(), game.begin(), game.end());
    }
    return examples;
}

}  // namespace kadoka::othello::simple_learning
