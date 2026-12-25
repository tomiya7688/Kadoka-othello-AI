#include "simple_learning/klent.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/rng.hpp"

namespace kadoka::othello::simple_learning::klent {
namespace {

// Q head の行列の列数（第二隠れ層の幅）と、学習に使う内部の定数
constexpr std::size_t kQInputSize = kHidden2Size;
constexpr double kHuberDelta = 1.0;

/*
{
  "責務": { "wdl_from_discs_for": "手番側視点の WDL（勝ち +1・引き分け 0・負け -1）を終局の石数から求める（Issue #171）" },
  "引数": {
    "board": "終局の盤面",
    "side": "視点となる手番"
  },
  "戻り値": { "float": "-1・0・+1 のいずれか" },
  "副作用": "なし",
  "補足": "training.cpp の同名の処理と同じ規則（石数で勝敗を決める）"
}
*/
float wdl_from_discs_for(const Board& board, Player side) {
    const std::size_t black = board.count(Cell::Black);
    const std::size_t white = board.count(Cell::White);
    if (black == white) {
        return 0.0f;
    }
    const bool black_wins = black > white;
    const bool side_wins = (side == Player::Black) == black_wins;
    return side_wins ? 1.0f : -1.0f;
}

/*
{
  "責務": { "q_from_hidden": "第二隠れ層の出力と action-Q head から、全 101 手の Q 値を求める（Issue #171）" },
  "処理": ["各手 i について、Q head の行 i と第二隠れ層の内積に偏りを足す"],
  "引数": {
    "heads": "action-Q head",
    "h2": "第二隠れ層の ReLU 後の出力（64 次元）"
  },
  "戻り値": { "array<float, 101>": "手の添字ごとの Q 値" },
  "副作用": "なし"
}
*/
std::array<float, kPolicySize> q_from_hidden(
    const KlentHeads& heads,
    const std::array<float, kHidden2Size>& h2) {
    std::array<float, kPolicySize> q{};
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        float sum = heads.q_bias[i];
        const float* row = &heads.q_weight[i * kQInputSize];
        for (std::size_t j = 0; j < kQInputSize; ++j) {
            sum += row[j] * h2[j];
        }
        q[i] = sum;
    }
    return q;
}

/*
{
  "責務": { "require_legal_action": "学習の例の打った手が合法であることを検査する（Issue #171）" },
  "引数": { "sample": "検査する例" },
  "エラー": { "invalid_argument": "手の添字が範囲外・合法でない時" }
}
*/
void require_legal_action(const KlentSample& sample) {
    if (sample.action >= kPolicySize || !sample.base.legal[sample.action]) {
        throw std::invalid_argument("打った手は合法な添字でなければならない");
    }
}

/*
{
  "責務": { "validate_klent_sample": "KLENT の 1 例が前提（目標の合計・合法性・値の範囲・有限性）を満たすかを検査する（Issue #171）" },
  "引数": { "sample": "検査する例" },
  "エラー": { "invalid_argument": "いずれかを満たさない時" }
}
*/
void validate_klent_sample(const KlentSample& sample) {
    require_legal_action(sample);
    const TrainingExample& base = sample.base;
    if (!std::isfinite(base.value_target) || base.value_target < -1.0f || base.value_target > 1.0f) {
        throw std::invalid_argument("value の目標は -1 以上 1 以下でなければならない");
    }
    if (!std::isfinite(sample.q_target) || sample.q_target < -1.0f || sample.q_target > 1.0f) {
        throw std::invalid_argument("Q の目標は -1 以上 1 以下でなければならない");
    }
    double total = 0.0;
    bool any_legal = false;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        const float p = base.policy_target[i];
        if (!std::isfinite(p) || p < 0.0f) {
            throw std::invalid_argument("方策の目標は 0 以上の有限値でなければならない");
        }
        if (p > 0.0f && !base.legal[i]) {
            throw std::invalid_argument("方策の目標は合法手の上だけに質量を持つ必要がある");
        }
        if (base.legal[i]) any_legal = true;
        total += p;
    }
    if (!any_legal) {
        throw std::invalid_argument("合法な添字が無い例は学習できない");
    }
    if (std::abs(total - 1.0) > 1e-3) {
        throw std::invalid_argument("方策の目標の合計は 1 でなければならない");
    }
}

}  // namespace

/*
{
  "責務": { "validate_klent_config": "KLENT の設定が前提（係数の範囲・学習率・λ・γ）を満たすかを検査する（Issue #171）" },
  "処理": [
    "α と β は 0 以上の有限値、λ は 0 以上 1 以下、γ は 0 より大きく 1 以下",
    "学習率は 0 より大きく有限、value と Q の損失の重みは 0 以上の有限値"
  ],
  "引数": { "config": "検査する設定" },
  "エラー": { "invalid_argument": "いずれかを満たさない時" }
}
*/
void validate_klent_config(const KlentConfig& config) {
    if (!std::isfinite(config.reverse_kl_weight) || config.reverse_kl_weight < 0.0) {
        throw std::invalid_argument("逆 KL の係数は 0 以上の有限値でなければならない");
    }
    if (!std::isfinite(config.entropy_weight) || config.entropy_weight < 0.0) {
        throw std::invalid_argument("エントロピーの係数は 0 以上の有限値でなければならない");
    }
    if (!std::isfinite(config.lambda) || config.lambda < 0.0 || config.lambda > 1.0) {
        throw std::invalid_argument("λ は 0 以上 1 以下でなければならない");
    }
    if (!std::isfinite(config.gamma) || config.gamma <= 0.0 || config.gamma > 1.0) {
        throw std::invalid_argument("割引率は 0 より大きく 1 以下でなければならない");
    }
    if (!std::isfinite(config.learning_rate) || config.learning_rate <= 0.0f) {
        throw std::invalid_argument("学習率は 0 より大きく有限でなければならない");
    }
    if (!std::isfinite(config.value_loss_weight) || config.value_loss_weight < 0.0f) {
        throw std::invalid_argument("value 損失の重みは 0 以上の有限値でなければならない");
    }
    if (!std::isfinite(config.q_loss_weight) || config.q_loss_weight < 0.0f) {
        throw std::invalid_argument("Q 損失の重みは 0 以上の有限値でなければならない");
    }
}

/*
{
  "責務": { "initialize_klent_heads": "seed から action-Q head の重みを一様分布で初期化する（Issue #171）" },
  "処理": [
    "Xavier の一様分布の範囲 sqrt(6 / (64 + 101)) で重みを作る",
    "SplitMix64 で一様な値を作るので、同じ seed なら処理系に依らず同じ値になる",
    "偏りは 0"
  ],
  "引数": { "seed": "乱数の seed" },
  "戻り値": { "KlentHeads": "初期化した head" },
  "副作用": "なし"
}
*/
KlentHeads initialize_klent_heads(std::uint64_t seed) {
    KlentHeads heads;
    heads.q_weight.resize(kPolicySize * kQInputSize);
    heads.q_bias.assign(kPolicySize, 0.0f);
    const double bound = std::sqrt(6.0 / static_cast<double>(kQInputSize + kPolicySize));
    SplitMix64 rng{seed};
    for (float& w : heads.q_weight) {
        w = static_cast<float>((2.0 * rng.next_unit() - 1.0) * bound);
    }
    return heads;
}

/*
{
  "責務": { "validate_klent_heads": "action-Q head の形（重み 101 x 64・偏り 101）と有限性を検査する（Issue #171）" },
  "引数": { "heads": "検査する head" },
  "エラー": { "invalid_argument": "形が違う時・有限でない値がある時" }
}
*/
void validate_klent_heads(const KlentHeads& heads) {
    if (heads.q_weight.size() != kPolicySize * kQInputSize || heads.q_bias.size() != kPolicySize) {
        throw std::invalid_argument("action-Q head の形が固定 architecture と一致しない");
    }
    for (float v : heads.q_weight) {
        if (!std::isfinite(v)) throw std::invalid_argument("action-Q head の重みが有限でない");
    }
    for (float v : heads.q_bias) {
        if (!std::isfinite(v)) throw std::invalid_argument("action-Q head の偏りが有限でない");
    }
}

/*
{
  "責務": { "action_q_values": "局面の trunk の出力から、全 101 手の action-Q 値を求める（Issue #171）" },
  "処理": [
    "Network の第二隠れ層（ReLU 後の 64 次元）を forward_cached で求める",
    "その 64 次元に KlentHeads の行列を掛けて、偏りを足す"
  ],
  "引数": {
    "network": "trunk を持つ重み（変更しない）",
    "heads": "action-Q head",
    "input": "301 次元の入力"
  },
  "戻り値": { "array<float, 101>": "手の添字ごとの Q 値（合法性は呼び出し側が見る）" },
  "副作用": "なし"
}
*/
std::array<float, kPolicySize> action_q_values(
    const Network& network,
    const KlentHeads& heads,
    const EncodedInput& input) {
    const ForwardCache cache = forward_cached(network, input);
    return q_from_hidden(heads, cache.hidden2);
}

/*
{
  "責務": { "klent_target_policy": "逆 KL 正則化とエントロピー正則化を入れた目標方策を閉形式で求める（Issue #171）" },
  "処理": [
    "目標方策は max_π E_π[Q] − α KL(π || π_ref) + β H(π) の解で、π(a) ∝ exp((Q(a) + α log π_ref(a)) / (α + β))",
    "π_ref は現在の policy logits を合法手だけで softmax したもの（log は log-sum-exp で安定に求める）",
    "合法でない手の質量は 0。合法手が無い時は例外",
    "α = 0 なら Q の softmax、β = 0 なら参照方策に Q を乗じたもの（KL の項のみ）になる"
  ],
  "引数": {
    "logits": "policy の raw logits（101 個）",
    "q": "action-Q 値（101 個）",
    "legal": "合法性マスク",
    "config": "α と β を含む設定"
  },
  "戻り値": { "array<float, 101>": "合計 1 の目標方策（合法手の上だけに質量）" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "合法手が無い時・α + β が 0 の時" }
}
*/
std::array<float, kPolicySize> klent_target_policy(
    const std::array<float, kPolicySize>& logits,
    const std::array<float, kPolicySize>& q,
    const LegalMask& legal,
    const KlentConfig& config) {
    const double alpha = config.reverse_kl_weight;
    const double beta = config.entropy_weight;
    if (!(alpha + beta > 0.0)) {
        throw std::invalid_argument("α と β の和は 0 より大きくなければならない");
    }

    // 合法手の中の最大 logit を引いて、log-sum-exp を安定に求める
    double max_logit = 0.0;
    bool found = false;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) continue;
        if (!found || logits[i] > max_logit) {
            max_logit = logits[i];
            found = true;
        }
    }
    if (!found) {
        throw std::invalid_argument("合法な添字が無い局面では目標方策を作れない");
    }
    double partition = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (legal[i]) partition += std::exp(static_cast<double>(logits[i]) - max_logit);
    }
    const double log_partition = std::log(partition);

    // 対数の重み (Q + α log π_ref) / (α + β) を作り、最大値を引いてから正規化する
    std::array<double, kPolicySize> log_weight{};
    double max_weight = 0.0;
    bool first = true;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) continue;
        const double log_ref = (static_cast<double>(logits[i]) - max_logit) - log_partition;
        log_weight[i] = (static_cast<double>(q[i]) + alpha * log_ref) / (alpha + beta);
        if (first || log_weight[i] > max_weight) {
            max_weight = log_weight[i];
            first = false;
        }
    }
    std::array<float, kPolicySize> policy{};
    double total = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) continue;
        const double w = std::exp(log_weight[i] - max_weight);
        policy[i] = static_cast<float>(w);
        total += w;
    }
    for (float& p : policy) {
        p = static_cast<float>(static_cast<double>(p) / total);
    }
    return policy;
}

/*
{
  "責務": { "lambda_return": "報酬と各時刻の bootstrap 値から、λ-return を後ろ向きに求める（Issue #171）" },
  "処理": [
    "最後の時刻 T−1 は G = r + γ b（b は終局の値）",
    "それより前は G_t = r_t + γ ((1 − λ) b_t + λ G_{t+1})。b_t は時刻 t+1 の局面の値（打った側の視点）"
  ],
  "引数": {
    "rewards": "各時刻の報酬 r_t",
    "bootstrap": "各時刻の bootstrap 値 b_t（rewards と同じ長さ）",
    "gamma": "割引率 γ",
    "lambda": "λ（0 以上 1 以下）"
  },
  "戻り値": { "vector<double>": "各時刻の λ-return" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "長さが違う・空・λ や γ が範囲外の時" }
}
*/
std::vector<double> lambda_return(
    const std::vector<double>& rewards,
    const std::vector<double>& bootstrap,
    double gamma,
    double lambda) {
    if (rewards.empty() || rewards.size() != bootstrap.size()) {
        throw std::invalid_argument("報酬と bootstrap は同じ長さで、空であってはならない");
    }
    if (!std::isfinite(lambda) || lambda < 0.0 || lambda > 1.0) {
        throw std::invalid_argument("λ は 0 以上 1 以下でなければならない");
    }
    if (!std::isfinite(gamma) || gamma < 0.0 || gamma > 1.0) {
        throw std::invalid_argument("割引率は 0 以上 1 以下でなければならない");
    }
    const std::size_t n = rewards.size();
    std::vector<double> g(n, 0.0);
    // 最後の時刻は、次の値として bootstrap をそのまま使う（終局の値）
    g[n - 1] = rewards[n - 1] + gamma * bootstrap[n - 1];
    for (std::size_t t = n - 1; t-- > 0;) {
        g[t] = rewards[t] + gamma * ((1.0 - lambda) * bootstrap[t] + lambda * g[t + 1]);
    }
    return g;
}

/*
{
  "責務": { "make_klent_self_play_games": "正則化した目標方策から手を選んで自己対局し、局ごとの KLENT の例を作る（Issue #171）" },
  "処理": [
    "初期局面から、各手番で目標方策を求め、その分布から手を 1 つ選んで打つ（手が無い側は pass）",
    "報酬は終局まで 0。bootstrap は、打った側の視点で次の局面の value head の符号を反転した値。最後の手は終局の WDL",
    "value の目標は終局の WDL（既存の合成対局と同じ）。Q の目標は打った手の λ-return（[-1, 1] に丸める）"
  ],
  "引数": {
    "network": "現在の重み（変更しない）",
    "heads": "action-Q head（変更しない）",
    "config": "KLENT の設定",
    "seed": "対局の乱数の seed",
    "games": "対局数"
  },
  "戻り値": { "vector<vector<KlentSample>>": "局ごとの例（局の順）" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "設定・重み・head が不正な時" },
  "補足": "合成の確認用。大規模な自己対局の計算は行わない。手の選び方は seed の乱数（SplitMix64）で決める"
}
*/
std::vector<std::vector<KlentSample>> make_klent_self_play_games(
    const Network& network,
    const KlentHeads& heads,
    const KlentConfig& config,
    std::uint64_t seed,
    std::size_t games) {
    validate_network_shapes(network);
    validate_klent_heads(heads);
    validate_klent_config(config);

    // 1 手分の記録。value は手番側視点の value head の値
    struct Step {
        Board board;
        Player side{Player::Black};
        EncodedInput input{};
        LegalMask legal{};
        std::array<float, kPolicySize> policy{};
        std::size_t action{kPassIndex};
        float value{0.0f};
    };

    SplitMix64 rng{seed};
    std::vector<std::vector<KlentSample>> all_games;
    all_games.reserve(games);

    for (std::size_t game = 0; game < games; ++game) {
        Board board(kBoardSize10);
        board.reset();
        Player side = Player::Black;
        std::vector<Step> steps;

        // 両側が打てなくなったら終局
        while (rules::has_legal_move(board, Player::Black) || rules::has_legal_move(board, Player::White)) {
            const EncodedPosition encoded = encode_position(board, side);
            const ForwardCache cache = forward_cached(network, encoded.input);
            const std::array<float, kPolicySize> q = q_from_hidden(heads, cache.hidden2);
            const std::array<float, kPolicySize> target =
                klent_target_policy(cache.output.logits, q, encoded.legal, config);

            // 目標方策の分布から手を 1 つ選ぶ（合法手の順に累積して引く）
            const double u = rng.next_unit();
            double cumulative = 0.0;
            std::size_t action = kPassIndex;
            for (std::size_t i = 0; i < kPolicySize; ++i) {
                if (!encoded.legal[i]) continue;
                action = i;  // 丸め誤差で選ばれなかった時の既定は最後の合法手
                cumulative += static_cast<double>(target[i]);
                if (u < cumulative) {
                    break;
                }
            }

            steps.push_back({board, side, encoded.input, encoded.legal, target, action, cache.output.value});

            if (action != kPassIndex) {
                const Position move{action / kBoardSize10, action % kBoardSize10};
                if (!rules::apply_move(board, move, side)) {
                    throw std::logic_error("選んだ手は合法のはず");
                }
            }
            side = opponent(side);
        }

        // 終局の WDL と、各時刻の bootstrap（打った側の視点）から λ-return を作る
        const std::size_t n = steps.size();
        std::vector<double> rewards(n, 0.0);
        std::vector<double> bootstrap(n, 0.0);
        std::vector<float> terminal_wdl(n, 0.0f);
        for (std::size_t t = 0; t < n; ++t) {
            terminal_wdl[t] = wdl_from_discs_for(board, steps[t].side);
            // 次の局面の value は次の手番側の視点なので符号を反転する（手番は毎回交代する）
            bootstrap[t] = (t + 1 < n) ? -static_cast<double>(steps[t + 1].value) : terminal_wdl[t];
        }
        const std::vector<double> returns = lambda_return(rewards, bootstrap, config.gamma, config.lambda);

        std::vector<KlentSample> samples;
        samples.reserve(n);
        for (std::size_t t = 0; t < n; ++t) {
            KlentSample sample;
            sample.base.input = steps[t].input;
            sample.base.legal = steps[t].legal;
            sample.base.policy_target = steps[t].policy;
            sample.base.value_target = terminal_wdl[t];
            sample.action = steps[t].action;
            sample.q_target = static_cast<float>(std::clamp(returns[t], -1.0, 1.0));
            samples.push_back(sample);
        }
        all_games.push_back(std::move(samples));
    }
    return all_games;
}

/*
{
  "責務": { "klent_train_step": "1 例で policy・value・action-Q の joint loss の SGD を 1 回行い、損失を返す（Issue #171）" },
  "処理": [
    "policy は合法手の softmax と目標方策の交差エントロピー、value は tanh 出力の二乗誤差",
    "Q は打った手の Q 値と λ-return の Huber 損失（δ = 1）。他の手の Q 値は更新しない",
    "trunk の勾配は 3 つの head の和。更新の順は sgd_step と同じ（勾配を先に求め、重みを後で更新する）"
  ],
  "引数": {
    "network": "更新する重み",
    "heads": "更新する action-Q head",
    "sample": "学習の 1 例",
    "config": "学習率と損失の重み"
  },
  "戻り値": { "double": "3 つの損失の和" },
  "副作用": "network と heads の重みを更新する",
  "エラー": { "invalid_argument": "設定・例・head が不正な時（合法でない手を打った時を含む）" }
}
*/
double klent_train_step(
    Network& network,
    KlentHeads& heads,
    const KlentSample& sample,
    const KlentConfig& config) {
    validate_network_shapes(network);
    validate_klent_heads(heads);
    validate_klent_config(config);
    validate_klent_sample(sample);

    const ForwardCache cache = forward_cached(network, sample.base.input);
    const auto& h1 = cache.hidden1;
    const auto& h2 = cache.hidden2;
    const LegalMask& legal = sample.base.legal;
    const std::size_t a = sample.action;

    // policy: 合法な添字だけの softmax と交差エントロピー（数値安定のため最大値を引く）
    float max_logit = 0.0f;
    bool found = false;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) continue;
        if (!found || cache.output.logits[i] > max_logit) {
            max_logit = cache.output.logits[i];
            found = true;
        }
    }
    double partition = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (legal[i]) partition += std::exp(static_cast<double>(cache.output.logits[i] - max_logit));
    }
    const double log_partition = std::log(partition);

    double loss = 0.0;
    std::array<float, kPolicySize> grad_logits{};
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (!legal[i]) continue;
        const double log_p = static_cast<double>(cache.output.logits[i] - max_logit) - log_partition;
        const double target = sample.base.policy_target[i];
        if (target > 0.0) {
            loss -= target * log_p;
        }
        // softmax 交差エントロピーの勾配は（確率 − 目標）
        grad_logits[i] = static_cast<float>(std::exp(log_p) - target);
    }

    // value: tanh 出力と目標の二乗誤差
    const float value_weight = config.value_loss_weight;
    const float v = cache.output.value;
    const float v_diff = v - sample.base.value_target;
    loss += static_cast<double>(value_weight) * static_cast<double>(v_diff) * static_cast<double>(v_diff);
    const float grad_value_pre = value_weight * 2.0f * v_diff * (1.0f - v * v);

    // action-Q: 打った手の Q だけを Huber（δ = 1）で目標に近づける。勾配は δ で頭打ち
    const float* q_row = &heads.q_weight[a * kQInputSize];
    float q_a = heads.q_bias[a];
    for (std::size_t j = 0; j < kQInputSize; ++j) {
        q_a += q_row[j] * h2[j];
    }
    const double q_diff = static_cast<double>(q_a) - static_cast<double>(sample.q_target);
    const double abs_diff = std::abs(q_diff);
    const double huber = abs_diff <= kHuberDelta ? 0.5 * q_diff * q_diff : kHuberDelta * (abs_diff - 0.5 * kHuberDelta);
    loss += static_cast<double>(config.q_loss_weight) * huber;
    const float grad_q = config.q_loss_weight * static_cast<float>(std::clamp(q_diff, -kHuberDelta, kHuberDelta));

    // 逆伝播: 第二隠れ層への勾配は 3 つの head の和。重みを更新する前に求める
    std::array<float, kHidden2Size> grad_h2{};
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        float sum = grad_value_pre * network.value_weight[j] + grad_q * q_row[j];
        for (std::size_t i = 0; i < kPolicySize; ++i) {
            if (grad_logits[i] != 0.0f) {
                sum += grad_logits[i] * network.policy_weight[i * kHidden2Size + j];
            }
        }
        grad_h2[j] = sum;
    }

    // 第一隠れ層への勾配（ReLU の微分は第二隠れ層の出力が正の所だけ）。重みの更新の前に求める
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

    const float lr = config.learning_rate;
    // action-Q head の更新（打った手の行だけ）
    float* q_row_mut = &heads.q_weight[a * kQInputSize];
    for (std::size_t j = 0; j < kQInputSize; ++j) {
        q_row_mut[j] -= lr * grad_q * h2[j];
    }
    heads.q_bias[a] -= lr * grad_q;

    // 出力層の更新（policy と value）
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (grad_logits[i] == 0.0f) continue;
        float* row = &network.policy_weight[i * kHidden2Size];
        for (std::size_t j = 0; j < kHidden2Size; ++j) {
            row[j] -= lr * grad_logits[i] * h2[j];
        }
        network.policy_bias[i] -= lr * grad_logits[i];
    }
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        network.value_weight[j] -= lr * grad_value_pre * h2[j];
    }
    network.value_bias[0] -= lr * grad_value_pre;

    // 第二隠れ層の更新
    for (std::size_t j = 0; j < kHidden2Size; ++j) {
        if (h2[j] <= 0.0f) continue;
        const float grad = grad_h2[j];
        float* row = &network.dense2_weight[j * kHidden1Size];
        for (std::size_t k = 0; k < kHidden1Size; ++k) {
            row[k] -= lr * grad * h1[k];
        }
        network.dense2_bias[j] -= lr * grad;
    }

    // 第一隠れ層の更新
    for (std::size_t k = 0; k < kHidden1Size; ++k) {
        if (h1[k] <= 0.0f) continue;
        const float grad = grad_h1[k];
        float* row = &network.dense1_weight[k * kInputSize];
        for (std::size_t m = 0; m < kInputSize; ++m) {
            row[m] -= lr * grad * sample.base.input[m];
        }
        network.dense1_bias[k] -= lr * grad;
    }

    return loss;
}

/*
{
  "責務": { "klent_train": "KLENT の例の集合で、policy・value・action-Q を epoch ごとに学習する（Issue #171）" },
  "処理": [
    "各 epoch の前に SplitMix64 の seed で例を並べ替える（同じ seed なら同じ結果）",
    "例ごとに klent_train_step を 1 回呼ぶ"
  ],
  "引数": {
    "network": "更新する重み",
    "heads": "更新する action-Q head",
    "samples": "学習の例（空は不可）",
    "config": "KLENT の設定",
    "options": "epoch 数と shuffle の seed"
  },
  "戻り値": { "TrainReport": "epoch ごとの平均損失と更新回数（既存の trainer と同じ形）" },
  "副作用": "network と heads の重みを更新する",
  "エラー": { "invalid_argument": "設定・例・epoch 数が不正な時" }
}
*/
TrainReport klent_train(
    Network& network,
    KlentHeads& heads,
    const std::vector<KlentSample>& samples,
    const KlentConfig& config,
    const KlentTrainOptions& options) {
    validate_network_shapes(network);
    validate_klent_heads(heads);
    validate_klent_config(config);
    if (options.epochs == 0) {
        throw std::invalid_argument("epoch 数は 1 以上でなければならない");
    }
    if (samples.empty()) {
        throw std::invalid_argument("学習の例が無い");
    }

    TrainReport report;
    SplitMix64 rng{options.shuffle_seed};
    std::vector<std::size_t> order(samples.size());
    std::iota(order.begin(), order.end(), std::size_t{0});

    for (std::size_t epoch = 0; epoch < options.epochs; ++epoch) {
        // Fisher-Yates で並べ替える（同じ seed なら同じ順番）
        for (std::size_t i = order.size(); i > 1; --i) {
            std::swap(order[i - 1], order[rng.next_index(i)]);
        }
        double total = 0.0;
        for (std::size_t index : order) {
            total += klent_train_step(network, heads, samples[index], config);
            ++report.updates;
        }
        report.epoch_loss.push_back(total / static_cast<double>(samples.size()));
    }
    return report;
}

/*
{
  "責務": { "to_training_games": "KLENT の局ごとの例を、既存の学習の例（TrainingExample）の局ごとの列へ変換する（Issue #171）" },
  "処理": [
    "各例の base（入力・合法性・方策の目標・value の目標）をそのまま取り出す",
    "局の順と局の中の順は保つ。Q の目標と打った手は捨てる（既存の Candidate 学習器の入力にするため）"
  ],
  "引数": { "games": "KLENT の局ごとの例" },
  "戻り値": { "vector<vector<TrainingExample>>": "既存の split_by_game と train に渡せる形" },
  "副作用": "なし"
}
*/
std::vector<std::vector<TrainingExample>> to_training_games(
    const std::vector<std::vector<KlentSample>>& games) {
    std::vector<std::vector<TrainingExample>> out;
    out.reserve(games.size());
    for (const std::vector<KlentSample>& game : games) {
        std::vector<TrainingExample> examples;
        examples.reserve(game.size());
        for (const KlentSample& sample : game) {
            examples.push_back(sample.base);
        }
        out.push_back(std::move(examples));
    }
    return out;
}

}  // namespace kadoka::othello::simple_learning::klent
