#include "simple_learning/path_heads.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <string>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "simple_learning/rng.hpp"

namespace kadoka::othello::simple_learning {

namespace {

// 有限な値だけを受け付ける（NaN・Inf の学習を防ぐ）
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限な値である必要があります");
    }
}

// 経路の特徴が有限かを確かめる
void require_finite_path(const PathFeatures& path) {
    for (float value : path) {
        require_finite(static_cast<double>(value), "経路の特徴");
    }
}

// 学習の設定を検査する（不正な値で学習を始めない）
void validate_options(const PathHeadOptions& options) {
    require_finite(static_cast<double>(options.learning_rate), "学習率");
    if (options.learning_rate <= 0.0f) {
        throw std::invalid_argument("学習率は 0 より大きい必要があります");
    }
    if (options.epochs == 0) {
        throw std::invalid_argument("epoch 数は 1 以上である必要があります");
    }
    require_finite(static_cast<double>(options.path_penalty), "経路の罰則");
    require_finite(static_cast<double>(options.consistency_weight), "転置一致の重み");
    if (options.path_penalty < 0.0f || options.consistency_weight < 0.0f) {
        throw std::invalid_argument("罰則と転置一致の重みは 0 以上である必要があります");
    }
}

// 残差（経路の特徴と偏りの内積）を求める
double residual_of(const PathResidualHead& head, const PathFeatures& path) {
    double sum = static_cast<double>(head.bias);
    for (std::size_t k = 0; k < kPathFeatureSize; ++k) {
        sum += static_cast<double>(head.weight[k]) * static_cast<double>(path[k]);
    }
    return sum;
}

// 群ごとの value の母分散と最大最小差を求める（2 例以上の群だけ）
TranspositionStats stats_from_groups(const std::vector<PathExample>& examples,
                                     const std::vector<double>& values) {
    TranspositionStats stats;
    stats.example_count = examples.size();
    const auto groups = group_by_transposition(examples);
    stats.group_count = groups.size();
    double variance_sum = 0.0;
    for (const auto& [family_id, members] : groups) {
        (void)family_id;
        if (members.size() < 2) {
            continue;
        }
        // 経路の特徴が全て同じ群は、経路の違いを検査していないので数えない
        const PathFeatures& first = examples[members.front()].path;
        const bool distinct_paths = std::any_of(members.begin(), members.end(), [&](std::size_t index) {
            return examples[index].path != first;
        });
        if (distinct_paths) {
            ++stats.multi_history_group_count;
        }
        double mean = 0.0;
        double low = values[members.front()];
        double high = values[members.front()];
        for (std::size_t index : members) {
            mean += values[index];
            low = std::min(low, values[index]);
            high = std::max(high, values[index]);
        }
        mean /= static_cast<double>(members.size());
        double variance = 0.0;
        for (std::size_t index : members) {
            const double diff = values[index] - mean;
            variance += diff * diff;
        }
        variance /= static_cast<double>(members.size());
        variance_sum += variance;
        stats.max_spread = std::max(stats.max_spread, high - low);
    }
    // 2 例以上の群が無い時の平均は 0 とする
    const std::size_t counted = std::count_if(groups.begin(), groups.end(), [](const auto& item) {
        return item.second.size() >= 2;
    });
    if (counted > 0) {
        stats.mean_variance = variance_sum / static_cast<double>(counted);
    }
    return stats;
}

}  // namespace

PathFeatures encode_path_features(const PathHistory& history) {
    for (std::size_t move : history) {
        if (move > kPassIndex) {
            throw std::invalid_argument("経路の添字は pass（100）以下である必要があります");
        }
    }
    PathFeatures features{};
    const std::size_t ply = history.size();
    std::size_t passes = 0;
    for (std::size_t move : history) {
        if (move == kPassIndex) {
            ++passes;
        }
    }
    // 手数は 100 手で 1 とする（10x10 の盤面の全マス数に近い尺度）
    features[0] = static_cast<float>(ply) / 100.0f;
    features[1] = std::min(static_cast<float>(passes) / 10.0f, 1.0f);
    if (!history.empty()) {
        const std::size_t last = history.back();
        features[2] = last == kPassIndex ? 1.0f : 0.0f;
        features[3] = static_cast<float>(last) / static_cast<float>(kSquareCount);
    }
    return features;
}

std::uint64_t transposition_family_id(const Board& board, Player side) {
    // 規則は既定の規則を使う（同じ規則の局面だけを同じ family として比べる）
    const PositionIdentity identity = make_position_identity(board, side, RulesetIdentity{});
    return make_canonical_family(identity).family_id;
}

PathExample make_path_example(
    const Board& board,
    Player side,
    const std::vector<std::size_t>& best_indices,
    double value_target,
    const PathHistory& history) {
    PathExample example;
    example.state = make_training_example(board, side, best_indices, value_target);
    example.family_id = transposition_family_id(board, side);
    example.path = encode_path_features(history);
    return example;
}

std::map<std::uint64_t, std::vector<std::size_t>> group_by_transposition(
    const std::vector<PathExample>& examples) {
    std::map<std::uint64_t, std::vector<std::size_t>> groups;
    for (std::size_t index = 0; index < examples.size(); ++index) {
        groups[examples[index].family_id].push_back(index);
    }
    return groups;
}

TranspositionStats transposition_stats(
    const std::vector<PathExample>& examples,
    const std::vector<double>& values) {
    if (values.size() != examples.size()) {
        throw std::invalid_argument("values の長さは examples と同じである必要があります");
    }
    return stats_from_groups(examples, values);
}

double state_value(const Network& network, const PathExample& example) {
    // 入力は盤面と手番だけ（経路を含まない）。ここを変えると State の一致が壊れる
    return static_cast<double>(forward(network, example.state.input).value);
}

double path_aware_value(const Network& network, const PathResidualHead& head, const PathExample& example) {
    return state_value(network, example) + residual_of(head, example.path);
}

PathHeadReport train_path_residual(
    const Network& network,
    const std::vector<PathExample>& examples,
    PathResidualHead& head,
    const PathHeadOptions& options) {
    if (examples.empty()) {
        throw std::invalid_argument("学習の例は空にできません");
    }
    validate_options(options);
    for (const PathExample& example : examples) {
        require_finite_path(example.path);
    }

    const double count = static_cast<double>(examples.size());
    // State 側の value は凍結する（学習で変わらないことを構造で保証する）
    std::vector<double> state(examples.size());
    for (std::size_t index = 0; index < examples.size(); ++index) {
        state[index] = state_value(network, examples[index]);
    }
    const auto groups = group_by_transposition(examples);

    // 学習前の転置一致（残差 0 の value）
    PathHeadReport report;
    report.before = transposition_stats(examples, state);

    const double lambda = static_cast<double>(options.path_penalty);
    const double mu = static_cast<double>(options.consistency_weight);
    const double rate = static_cast<double>(options.learning_rate);

    std::vector<double> total(examples.size());
    std::vector<double> grad_residual(examples.size());
    for (std::size_t epoch = 0; epoch < options.epochs; ++epoch) {
        // 現在の重みで value と残差を求める
        for (std::size_t index = 0; index < examples.size(); ++index) {
            total[index] = state[index] + residual_of(head, examples[index].path);
        }
        // 群ごとの平均（転置一致の罰則で使う）
        std::vector<double> group_mean(examples.size(), 0.0);
        for (const auto& [family_id, members] : groups) {
            (void)family_id;
            double mean = 0.0;
            for (std::size_t index : members) {
                mean += total[index];
            }
            mean /= static_cast<double>(members.size());
            for (std::size_t index : members) {
                group_mean[index] = mean;
            }
        }

        // 損失は N で割った和（目標との二乗誤差・残差の罰則・群内の母分散の罰則）
        double loss = 0.0;
        for (std::size_t index = 0; index < examples.size(); ++index) {
            const double residual = total[index] - state[index];
            const double error = total[index] - static_cast<double>(examples[index].state.value_target);
            loss += error * error + lambda * residual * residual;
        }
        for (const auto& [family_id, members] : groups) {
            (void)family_id;
            const double size = static_cast<double>(members.size());
            for (std::size_t index : members) {
                const double centered = total[index] - group_mean[index];
                loss += mu * centered * centered / size;
            }
        }
        loss /= count;
        report.epoch_loss.push_back(loss);

        // 各例の残差に対する勾配（N で割る）。群の罰則は中心化した差の 2 倍
        for (std::size_t index = 0; index < examples.size(); ++index) {
            const double residual = total[index] - state[index];
            const double error = total[index] - static_cast<double>(examples[index].state.value_target);
            const double centered = total[index] - group_mean[index];
            const double size = static_cast<double>(
                groups.at(examples[index].family_id).size());
            grad_residual[index] =
                (2.0 * error + 2.0 * mu * centered / size + 2.0 * lambda * residual) / count;
        }

        // 全例の勾配の和で head を一度だけ更新する（決定的な全バッチ勾配降下）
        std::array<double, kPathFeatureSize> grad_weight{};
        double grad_bias = 0.0;
        for (std::size_t index = 0; index < examples.size(); ++index) {
            grad_bias += grad_residual[index];
            for (std::size_t k = 0; k < kPathFeatureSize; ++k) {
                grad_weight[k] += grad_residual[index] * static_cast<double>(examples[index].path[k]);
            }
        }
        for (std::size_t k = 0; k < kPathFeatureSize; ++k) {
            head.weight[k] = static_cast<float>(static_cast<double>(head.weight[k]) - rate * grad_weight[k]);
        }
        head.bias = static_cast<float>(static_cast<double>(head.bias) - rate * grad_bias);
    }

    // 学習後の転置一致（State + 残差）
    std::vector<double> final_values(examples.size());
    for (std::size_t index = 0; index < examples.size(); ++index) {
        final_values[index] = path_aware_value(network, head, examples[index]);
    }
    report.after = transposition_stats(examples, final_values);
    return report;
}

std::size_t apply_history_dropout(std::vector<PathExample>& examples, std::uint64_t seed, double probability) {
    require_finite(probability, "経路を落とす確率");
    if (probability < 0.0 || probability > 1.0) {
        throw std::invalid_argument("経路を落とす確率は 0 以上 1 以下である必要があります");
    }
    SplitMix64 rng{seed};
    std::size_t dropped = 0;
    for (PathExample& example : examples) {
        // 例ごとに乱数を 1 つ引く（例の数が同じなら、seed が同じで同じ例が選ばれる）
        if (rng.next_unit() < probability) {
            example.path = PathFeatures{};
            ++dropped;
        }
    }
    return dropped;
}

void shuffle_path_histories(std::vector<PathExample>& examples, std::uint64_t seed) {
    // 経路の特徴だけを Fisher-Yates で並べ替える（盤面・family・目標は動かさない）
    SplitMix64 rng{seed};
    for (std::size_t i = examples.size(); i > 1; --i) {
        const std::size_t j = rng.next_index(i);
        std::swap(examples[i - 1].path, examples[j].path);
    }
}

}  // namespace kadoka::othello::simple_learning
