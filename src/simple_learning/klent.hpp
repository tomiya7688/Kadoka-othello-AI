#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "simple_learning/mlp10.hpp"
#include "simple_learning/training.hpp"

namespace kadoka::othello::simple_learning::klent {

/*
{
  "責務": { "KlentConfig": "KLENT 型 regularized self-play の設定（正則化の係数・λ-return・損失の重み・学習率）を保持する（Issue #171）" },
  "フィールド": {
    "reverse_kl_weight": "参照方策への逆 KL 正則化の係数 α（0 以上で有限）。大きいほど参照方策（現在の policy head）から離れにくい",
    "entropy_weight": "エントロピー正則化の係数 β（0 以上で有限）。大きいほど目標方策が一様に近づく",
    "lambda": "λ-return の λ（0 以上 1 以下）。0 は 1 手先の TD、1 はモンテカルロ",
    "gamma": "割引率 γ（0 より大きく 1 以下）。局の終局で報酬が決まるので既定は 1",
    "learning_rate": "学習率（0 より大きく有限）",
    "value_loss_weight": "value 損失の重み（0 以上で有限）",
    "q_loss_weight": "action-Q 損失の重み（0 以上で有限）"
  },
  "補足": "論文の値に固定しない。Othello 向けに sweep できるよう、すべて呼び出し側が指定する"
}
*/
struct KlentConfig {
    double reverse_kl_weight{0.1};
    double entropy_weight{0.01};
    double lambda{0.8};
    double gamma{1.0};
    float learning_rate{0.01f};
    float value_loss_weight{0.25f};
    float q_loss_weight{0.5f};
};

/*
{
  "責務": { "KlentHeads": "action-Q head の重みと偏りを保持する。trunk（Network の第二隠れ層）を共有し、Network の artifact には入れない（Issue #171）" },
  "フィールド": {
    "q_weight": "101 x 64 の重み（行が手の添字、row-major）",
    "q_bias": "101 個の偏り"
  },
  "補足": "Network の architecture と artifact の形式は変えない。KLENT の学習器だけがこの head を持つ"
}
*/
struct KlentHeads {
    std::vector<float> q_weight;
    std::vector<float> q_bias;
};

/*
{
  "責務": { "KlentSample": "自己対局から作る 1 局面分の学習の例（入力・合法性・正則化した方策の目標・実際に打った手・λ-return の Q 目標）を保持する（Issue #171）" },
  "フィールド": {
    "base": "学習器の既存の例（入力・合法性・方策の目標・value の目標）。Candidate の trainer へそのまま渡せる",
    "action": "実際に打った手の添字（pass は 100）",
    "q_target": "打った手の λ-return（手番側視点）。-1 以上 1 以下"
  }
}
*/
struct KlentSample {
    TrainingExample base;
    std::size_t action{kPassIndex};
    float q_target{0.0f};
};

/*
{
  "責務": { "KlentTrainOptions": "KLENT の学習の呼び出しごとの指定（epoch 数・shuffle の seed）を保持する（Issue #171）" },
  "フィールド": {
    "epochs": "epoch 数（1 以上）",
    "shuffle_seed": "各 epoch の例の並べ替えの seed"
  }
}
*/
struct KlentTrainOptions {
    std::size_t epochs{1};
    std::uint64_t shuffle_seed{1};
};

/*
{
  "責務": { "validate_klent_config": "KLENT の設定が前提（係数の範囲・学習率・λ・γ）を満たすかを検査する（Issue #171）" },
  "引数": { "config": "検査する設定" },
  "エラー": { "invalid_argument": "いずれかを満たさない時" }
}
*/
void validate_klent_config(const KlentConfig& config);

/*
{
  "責務": { "initialize_klent_heads": "seed から action-Q head の重みを一様分布で初期化する（Issue #171）" },
  "処理": [
    "Xavier の一様分布の範囲（入力 64・出力 101）で重みを作る",
    "SplitMix64 で作るので、同じ seed なら同じ値になる（処理系の分布に依らない）"
  ],
  "引数": { "seed": "乱数の seed" },
  "戻り値": { "KlentHeads": "初期化した head（偏りは 0）" },
  "副作用": "なし"
}
*/
[[nodiscard]] KlentHeads initialize_klent_heads(std::uint64_t seed);

/*
{
  "責務": { "validate_klent_heads": "action-Q head の形（重み 101 x 64・偏り 101）と有限性を検査する（Issue #171）" },
  "引数": { "heads": "検査する head" },
  "エラー": { "invalid_argument": "形が違う時・有限でない値がある時" }
}
*/
void validate_klent_heads(const KlentHeads& heads);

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
[[nodiscard]] std::array<float, kPolicySize> action_q_values(
    const Network& network,
    const KlentHeads& heads,
    const EncodedInput& input);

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
[[nodiscard]] std::array<float, kPolicySize> klent_target_policy(
    const std::array<float, kPolicySize>& logits,
    const std::array<float, kPolicySize>& q,
    const LegalMask& legal,
    const KlentConfig& config);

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
[[nodiscard]] std::vector<double> lambda_return(
    const std::vector<double>& rewards,
    const std::vector<double>& bootstrap,
    double gamma,
    double lambda);

/*
{
  "責務": { "make_klent_self_play_games": "正則化した目標方策から手を選んで自己対局し、局ごとの KLENT の例を作る（Issue #171）" },
  "処理": [
    "初期局面から、各手番で目標方策を求め、その分布から手を 1 つ選んで打つ（手が無い側は pass）",
    "報酬は終局まで 0。bootstrap は、打った側の視点で次の局面の value head の符号を反転した値。最後の手は終局の WDL",
    "value の目標は終局の WDL（既存の合成対局と同じ）。Q の目標は打った手の λ-return"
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
  "補足": "合成の確認用。大規模な自己対局の計算は行わない。局面の順番は既存の make_synthetic_games と同じ規則"
}
*/
[[nodiscard]] std::vector<std::vector<KlentSample>> make_klent_self_play_games(
    const Network& network,
    const KlentHeads& heads,
    const KlentConfig& config,
    std::uint64_t seed,
    std::size_t games);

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
[[nodiscard]] double klent_train_step(
    Network& network,
    KlentHeads& heads,
    const KlentSample& sample,
    const KlentConfig& config);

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
[[nodiscard]] TrainReport klent_train(
    Network& network,
    KlentHeads& heads,
    const std::vector<KlentSample>& samples,
    const KlentConfig& config,
    const KlentTrainOptions& options);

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
[[nodiscard]] std::vector<std::vector<TrainingExample>> to_training_games(
    const std::vector<std::vector<KlentSample>>& games);

}  // namespace kadoka::othello::simple_learning::klent
