#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "simple_learning/klent.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/trainer.hpp"
#include "simple_learning/training.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;
using namespace kadoka::othello::simple_learning::klent;

#define REQUIRE(expression) ::kadoka::othello::test::require((expression), #expression, __FILE__, __LINE__)

namespace {

/*
{
  "責務": { "near": "2 つの実数が許容差の内で等しいかを返す（Issue #171）" },
  "引数": {
    "a": "比べる値",
    "b": "比べる値",
    "tolerance": "許容差"
  },
  "戻り値": { "bool": "差の絶対値が許容差以下なら true" },
  "副作用": "なし"
}
*/
bool near(double a, double b, double tolerance) {
    return std::abs(a - b) <= tolerance;
}

/*
{
  "責務": { "make_legal_mask": "指定した添字だけを合法とするマスクを作る（Issue #171）" },
  "引数": { "indices": "合法にする添字" },
  "戻り値": { "LegalMask": "合法性マスク" },
  "副作用": "なし"
}
*/
LegalMask make_legal_mask(const std::vector<std::size_t>& indices) {
    LegalMask legal{};
    for (std::size_t i : indices) legal[i] = true;
    return legal;
}

/*
{
  "責務": { "network_bits": "重みの並びをビット列として比べるための配列を返す（Issue #171）" },
  "引数": { "network": "重み" },
  "戻り値": { "vector<uint32>": "各重みのビット表現" },
  "副作用": "なし"
}
*/
std::vector<std::uint32_t> network_bits(const Network& network) {
    std::vector<std::uint32_t> bits;
    for (float v : flatten_network(network)) {
        std::uint32_t b = 0;
        std::memcpy(&b, &v, sizeof(b));
        bits.push_back(b);
    }
    return bits;
}

/*
{
  "責務": { "test_target_policy_follows_q_and_entropy": "α = 0 の目標方策が Q の softmax（β で温度を決める）になることを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_target_policy_follows_q_and_entropy() {
    std::array<float, kPolicySize> logits{};
    std::array<float, kPolicySize> q{};
    q[0] = 1.0f;
    const LegalMask legal = make_legal_mask({0, 1});

    KlentConfig config;
    config.reverse_kl_weight = 0.0;
    config.entropy_weight = 1.0;
    const auto policy = klent_target_policy(logits, q, legal, config);
    // Q の差 1 を温度 β = 1 で割ると、比は e になる
    REQUIRE(near(static_cast<double>(policy[0]) / static_cast<double>(policy[1]), std::exp(1.0), 1e-4));
    REQUIRE(near(static_cast<double>(policy[0] + policy[1]), 1.0, 1e-6));
    REQUIRE(policy[2] == 0.0f);

    // Q が全部同じで α = 0 なら、合法手の上の一様分布になる（エントロピー正則化だけ）
    std::array<float, kPolicySize> flat_q{};
    const LegalMask three = make_legal_mask({3, 4, 5});
    const auto uniform = klent_target_policy(logits, flat_q, three, config);
    REQUIRE(near(uniform[3], 1.0 / 3.0, 1e-6));
    REQUIRE(near(uniform[5], 1.0 / 3.0, 1e-6));
}

/*
{
  "責務": { "test_reverse_kl_keeps_reference_when_q_is_flat": "Q が一様なら、逆 KL の項により目標方策は参照方策（現在の policy）に一致することを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_reverse_kl_keeps_reference_when_q_is_flat() {
    std::array<float, kPolicySize> logits{};
    logits[0] = 0.5f;
    logits[1] = -1.0f;
    logits[2] = 2.0f;
    const std::array<float, kPolicySize> flat_q{};
    const LegalMask legal = make_legal_mask({0, 1, 2});

    // 参照方策は logits の softmax（合法手だけ）
    double total = 0.0;
    for (std::size_t i : {0, 1, 2}) total += std::exp(static_cast<double>(logits[i]));

    // β = 0 なら目標は参照方策そのもの
    KlentConfig kl_only;
    kl_only.reverse_kl_weight = 0.3;
    kl_only.entropy_weight = 0.0;
    const auto reference = klent_target_policy(logits, flat_q, legal, kl_only);
    for (std::size_t i : {0, 1, 2}) {
        REQUIRE(near(reference[i], std::exp(static_cast<double>(logits[i])) / total, 1e-6));
    }

    // β > 0 なら π ∝ π_ref^(α / (α + β)) になる（エントロピーで少し平らになる）
    KlentConfig with_entropy;
    with_entropy.reverse_kl_weight = 0.3;
    with_entropy.entropy_weight = 0.1;
    const auto flattened = klent_target_policy(logits, flat_q, legal, with_entropy);
    const double exponent = 0.3 / (0.3 + 0.1);
    double power_total = 0.0;
    for (std::size_t i : {0, 1, 2}) power_total += std::pow(std::exp(static_cast<double>(logits[i])) / total, exponent);
    for (std::size_t i : {0, 1, 2}) {
        const double expected = std::pow(std::exp(static_cast<double>(logits[i])) / total, exponent) / power_total;
        REQUIRE(near(flattened[i], expected, 1e-6));
    }
}

/*
{
  "責務": { "test_target_policy_rejects_bad_input": "合法手が無い・α + β が 0 の時に例外になることを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_target_policy_rejects_bad_input() {
    const std::array<float, kPolicySize> logits{};
    const std::array<float, kPolicySize> q{};
    KlentConfig zero;
    zero.reverse_kl_weight = 0.0;
    zero.entropy_weight = 0.0;
    bool threw = false;
    try {
        (void)klent_target_policy(logits, q, make_legal_mask({0}), zero);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);

    threw = false;
    try {
        (void)klent_target_policy(logits, q, LegalMask{}, KlentConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);
}

/*
{
  "責務": { "test_lambda_return_limits_and_mix": "λ = 1 がモンテカルロ、λ = 0 が 1 手先の値になることと、混合の式を確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_lambda_return_limits_and_mix() {
    const std::vector<double> rewards{0.0, 0.0, 1.0};
    const std::vector<double> bootstrap{0.0, 0.0, 0.5};

    const auto mc = lambda_return(rewards, bootstrap, 1.0, 1.0);
    REQUIRE(near(mc[0], 1.5, 1e-12));
    REQUIRE(near(mc[1], 1.5, 1e-12));
    REQUIRE(near(mc[2], 1.5, 1e-12));

    const auto td = lambda_return(rewards, bootstrap, 1.0, 0.0);
    REQUIRE(near(td[0], 0.0, 1e-12));
    REQUIRE(near(td[1], 0.0, 1e-12));
    REQUIRE(near(td[2], 1.5, 1e-12));

    // γ = 0.5、λ = 0.5 の手計算: G1 = 1 + 0.5·0.4 = 1.2、G0 = 0.5·(0.5·0.2 + 0.5·1.2) = 0.35
    const auto mixed = lambda_return({0.0, 1.0}, {0.2, 0.4}, 0.5, 0.5);
    REQUIRE(near(mixed[1], 1.2, 1e-12));
    REQUIRE(near(mixed[0], 0.35, 1e-12));

    bool threw = false;
    try {
        (void)lambda_return({1.0}, {0.0, 0.0}, 1.0, 0.5);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);
}

/*
{
  "責務": { "test_config_and_heads_are_validated": "設定の範囲と head の初期化（seed で決まる・範囲内）を確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_config_and_heads_are_validated() {
    KlentConfig bad;
    bad.lambda = 1.5;
    bool threw = false;
    try {
        validate_klent_config(bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);
    validate_klent_config(KlentConfig{});

    const KlentHeads a = initialize_klent_heads(5);
    const KlentHeads b = initialize_klent_heads(5);
    const KlentHeads c = initialize_klent_heads(6);
    REQUIRE(a.q_weight == b.q_weight);
    REQUIRE(a.q_weight != c.q_weight);
    validate_klent_heads(a);
    const double bound = std::sqrt(6.0 / 165.0);
    for (float w : a.q_weight) REQUIRE(std::abs(static_cast<double>(w)) <= bound + 1e-6);
}

/*
{
  "責務": { "test_self_play_samples_are_legal_and_reproducible": "合成の自己対局の例が合法手を打ち、目標方策の合計が 1 で、同じ seed なら同じ結果になることを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_self_play_samples_are_legal_and_reproducible() {
    const Network network = initialize_network(3);
    const KlentHeads heads = initialize_klent_heads(5);
    const KlentConfig config;

    const auto games = make_klent_self_play_games(network, heads, config, 11, 2);
    REQUIRE(games.size() == 2);
    std::size_t total = 0;
    for (const auto& game : games) {
        REQUIRE(!game.empty());
        for (const KlentSample& sample : game) {
            ++total;
            REQUIRE(sample.action < kPolicySize);
            REQUIRE(sample.base.legal[sample.action]);
            double sum = 0.0;
            for (std::size_t i = 0; i < kPolicySize; ++i) {
                if (!sample.base.legal[i]) REQUIRE(sample.base.policy_target[i] == 0.0f);
                sum += sample.base.policy_target[i];
            }
            REQUIRE(near(sum, 1.0, 1e-4));
            REQUIRE(sample.base.value_target == 1.0f || sample.base.value_target == 0.0f ||
                    sample.base.value_target == -1.0f);
            REQUIRE(sample.q_target >= -1.0f && sample.q_target <= 1.0f);
        }
    }
    REQUIRE(total > 10);

    // 同じ seed なら、打った手と Q の目標が一致する
    const auto again = make_klent_self_play_games(network, heads, config, 11, 2);
    REQUIRE(again.size() == games.size());
    for (std::size_t g = 0; g < games.size(); ++g) {
        REQUIRE(again[g].size() == games[g].size());
        for (std::size_t t = 0; t < games[g].size(); ++t) {
            REQUIRE(again[g][t].action == games[g][t].action);
            REQUIRE(again[g][t].q_target == games[g][t].q_target);
        }
    }
}

/*
{
  "責務": { "test_train_step_reduces_joint_loss_and_moves_only_taken_q": "1 例の joint loss が減ること、打った手の Q だけが動くことを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_train_step_reduces_joint_loss_and_moves_only_taken_q() {
    const auto games = make_klent_self_play_games(initialize_network(3), initialize_klent_heads(5), KlentConfig{}, 21, 1);
    REQUIRE(!games.empty() && !games[0].empty());
    const KlentSample sample = games[0][0];

    Network network = initialize_network(3);
    KlentHeads heads = initialize_klent_heads(5);
    KlentConfig config;
    config.learning_rate = 0.05f;

    const KlentHeads before = heads;
    const auto q_before = action_q_values(network, heads, sample.base.input);
    const double first = klent_train_step(network, heads, sample, config);

    // 打った手以外の Q の行は変わらない
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (i == sample.action) continue;
        for (std::size_t j = 0; j < kHidden2Size; ++j) {
            REQUIRE(heads.q_weight[i * kHidden2Size + j] == before.q_weight[i * kHidden2Size + j]);
        }
        REQUIRE(heads.q_bias[i] == before.q_bias[i]);
    }

    double last = first;
    for (int step = 0; step < 40; ++step) {
        last = klent_train_step(network, heads, sample, config);
    }
    REQUIRE(std::isfinite(last));
    REQUIRE(last < first);
    REQUIRE(network_is_finite(network));

    // Q の値は λ-return の目標に近づく
    const auto q_after = action_q_values(network, heads, sample.base.input);
    const double before_gap = std::abs(static_cast<double>(q_before[sample.action]) - sample.q_target);
    const double after_gap = std::abs(static_cast<double>(q_after[sample.action]) - sample.q_target);
    REQUIRE(after_gap < before_gap || after_gap < 1e-3);

    // 合法でない手を打った例は拒否する
    KlentSample illegal = sample;
    illegal.action = 0;
    illegal.base.legal[0] = false;
    bool threw = false;
    try {
        (void)klent_train_step(network, heads, illegal, config);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);
}

/*
{
  "責務": { "test_klent_train_is_reproducible_and_feeds_existing_trainer": "KLENT の学習が seed で再現し、局単位の分離と既存の train に渡せることを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_klent_train_is_reproducible_and_feeds_existing_trainer() {
    const KlentConfig config;
    const Network base_network = initialize_network(3);
    const KlentHeads base_heads = initialize_klent_heads(5);
    const auto games = make_klent_self_play_games(base_network, base_heads, config, 31, 3);

    std::vector<KlentSample> samples;
    for (const auto& game : games) samples.insert(samples.end(), game.begin(), game.end());

    KlentTrainOptions options;
    options.epochs = 2;
    options.shuffle_seed = 7;

    Network a = base_network;
    KlentHeads ha = base_heads;
    const TrainReport ra = klent_train(a, ha, samples, config, options);
    REQUIRE(ra.epoch_loss.size() == 2);
    REQUIRE(ra.updates == samples.size() * 2);

    Network b = base_network;
    KlentHeads hb = base_heads;
    (void)klent_train(b, hb, samples, config, options);
    REQUIRE(network_bits(a) == network_bits(b));
    REQUIRE(ha.q_weight == hb.q_weight);

    // 局単位の分離と既存の trainer の入力に渡せる
    const auto training_games = to_training_games(games);
    REQUIRE(training_games.size() == games.size());
    const HoldoutSplit split = split_by_game(training_games, 2);
    REQUIRE(split.train.size() + split.holdout.size() == samples.size());

    Network plain = base_network;
    TrainOptions plain_options;
    plain_options.epochs = 1;
    const TrainReport report = train(plain, split.train, plain_options);
    REQUIRE(report.updates == split.train.size());
    REQUIRE(network_is_finite(plain));
}

/*
{
  "責務": { "test_empty_inputs_are_rejected": "例が無い時と epoch が 0 の時に例外になることを確かめる（Issue #171）" },
  "副作用": "なし"
}
*/
void test_empty_inputs_are_rejected() {
    Network network = initialize_network(3);
    KlentHeads heads = initialize_klent_heads(5);
    bool threw = false;
    try {
        (void)klent_train(network, heads, {}, KlentConfig{}, KlentTrainOptions{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);

    const auto games = make_klent_self_play_games(network, heads, KlentConfig{}, 41, 1);
    std::vector<KlentSample> samples = games[0];
    KlentTrainOptions zero_epochs;
    zero_epochs.epochs = 0;
    threw = false;
    try {
        (void)klent_train(network, heads, samples, KlentConfig{}, zero_epochs);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    REQUIRE(threw);
}

}  // namespace

int main() {
    try {
        test_target_policy_follows_q_and_entropy();
        test_reverse_kl_keeps_reference_when_q_is_flat();
        test_target_policy_rejects_bad_input();
        test_lambda_return_limits_and_mix();
        test_config_and_heads_are_validated();
        test_self_play_samples_are_legal_and_reproducible();
        test_train_step_reduces_joint_loss_and_moves_only_taken_q();
        test_klent_train_is_reproducible_and_feeds_existing_trainer();
        test_empty_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << "simple learning klent tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning klent tests passed\n";
    return 0;
}
