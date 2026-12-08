#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"
#include "simple_learning/mlp10.hpp"

namespace kadoka::othello::simple_learning {

/*
{
  "責務": { "TrainingExample": "学習の 1 例（入力・合法性マスク・policy の目標分布・value の目標）を保持する（#313）" },
  "フィールド": {
    "input": "301 次元の入力",
    "legal": "policy の選べる添字のマスク",
    "policy_target": "policy の目標分布。合法な添字の上だけに質量があり、合計は 1",
    "value_target": "value の目標（期待 WDL、手番側視点、-1 以上 1 以下）"
  },
  "補足": "policy の目標は同値最善手へ一様に質量を配る（exact の最善手の同値は一様）"
}
*/
struct TrainingExample {
    EncodedInput input{};
    LegalMask legal{};
    std::array<float, kPolicySize> policy_target{};
    float value_target{0.0f};
};

/*
{
  "責務": { "TrainOptions": "学習の設定（学習率・epoch 数・shuffle の seed・value 損失の重み）を保持する（#313）" },
  "フィールド": {
    "learning_rate": "学習率（0 より大きく有限）",
    "epochs": "epoch 数（1 以上）",
    "shuffle_seed": "例の並べ替えの seed",
    "value_loss_weight": "value 損失の重み（0 以上で有限）"
  }
}
*/
struct TrainOptions {
    float learning_rate{0.01f};
    std::size_t epochs{1};
    std::uint64_t shuffle_seed{1};
    float value_loss_weight{1.0f};
};

/*
{
  "責務": { "TrainReport": "学習の結果（epoch ごとの平均損失と更新回数）を保持する（#313）" },
  "フィールド": {
    "epoch_loss": "epoch ごとの例の平均損失（policy 交差エントロピー + 重み付き value 二乗誤差）",
    "updates": "重みを更新した回数（例の数 × epoch 数）"
  }
}
*/
struct TrainReport {
    std::vector<double> epoch_loss;
    std::size_t updates{0};
};

/*
{
  "責務": { "make_training_example": "局面と最善手の添字から、検査済みの学習の 1 例を作る（#313）" },
  "処理": [
    "盤面は 10x10 であることを encode_position で確かめる",
    "best_indices は空でなく、重複が無く、全て合法な添字であることを検査する",
    "policy の目標は best_indices へ一様に質量を配る",
    "value の目標は -1 以上 1 以下の有限値であることを検査する"
  ],
  "引数": {
    "board": "局面",
    "side": "手番側",
    "best_indices": "同値の最善手の添字（pass は 100）",
    "value_target": "期待 WDL（手番側視点）"
  },
  "戻り値": { "TrainingExample": "作った例" },
  "エラー": { "invalid_argument": "盤面が 10x10 でない・添字が不正・value が範囲外の時" }
}
*/
[[nodiscard]] TrainingExample make_training_example(
    const Board& board,
    Player side,
    const std::vector<std::size_t>& best_indices,
    double value_target);

/*
{
  "責務": { "train": "例の集合で重みを SGD により学習する（CPU のみ、外部ライブラリ無し）（#313）" },
  "処理": [
    "各例について、policy は合法な添字だけの softmax の交差エントロピー、value は tanh 出力の二乗誤差を求める",
    "逆伝播で全重みを更新する（1 例ごとに更新する確率的勾配降下）",
    "各 epoch の前に SplitMix64 の seed で例を並べ替える（同じ seed なら同じ結果）"
  ],
  "引数": {
    "network": "学習する重み（更新される）",
    "examples": "学習の例（空は不可）",
    "options": "学習の設定"
  },
  "戻り値": { "TrainReport": "epoch ごとの平均損失と更新回数" },
  "副作用": "network の重みを更新する",
  "エラー": { "invalid_argument": "設定・重み・例が不正な時（形・有限性・目標の合計など）" }
}
*/
[[nodiscard]] TrainReport train(
    Network& network,
    const std::vector<TrainingExample>& examples,
    const TrainOptions& options);

/*
{
  "責務": { "validate_training_example": "学習の 1 例が前提（値の範囲・目標の合計・合法性・有限性）を満たすかを検査する（#314）" },
  "引数": { "example": "検査する例" },
  "エラー": { "invalid_argument": "いずれかを満たさない時" }
}
*/
void validate_training_example(const TrainingExample& example);

/*
{
  "責務": { "train_one_example": "1 例で SGD の 1 回の更新を行い、その例の損失を返す（#314）" },
  "処理": [
    "例の前提を validate_training_example で検査する",
    "sgd_step で 1 回の逆伝播と更新を行う"
  ],
  "引数": {
    "network": "更新する重み",
    "example": "学習の 1 例",
    "learning_rate": "学習率（0 より大きく有限）",
    "value_loss_weight": "value 損失の重み（0 以上で有限）"
  },
  "戻り値": { "double": "policy 交差エントロピーと重み付き value 二乗誤差の和" },
  "副作用": "network の重みを更新する",
  "エラー": { "invalid_argument": "例・学習率・重みが不正な時" },
  "補足": "学習 run（trainer）が 1 例ずつの更新に使う。順番の決定は呼び出し側が行う"
}
*/
[[nodiscard]] double train_one_example(
    Network& network,
    const TrainingExample& example,
    float learning_rate,
    float value_loss_weight);

/*
{
  "責務": { "make_synthetic_games": "ランダムな自己対局を局ごとに分けて、小さい合成の学習例を作る（#314）" },
  "処理": [
    "make_synthetic_examples と同じ乱数の進み方で対局する（同じ seed・局数なら局ごとの例も同じ）",
    "局ごとの例を順に並べる"
  ],
  "引数": {
    "seed": "対局の乱数の seed",
    "games": "対局数"
  },
  "戻り値": { "vector<vector<TrainingExample>>": "局ごとの例（局の順）" },
  "補足": "局単位の holdout 分離（trainer）に使う。大規模な学習には使わない"
}
*/
[[nodiscard]] std::vector<std::vector<TrainingExample>> make_synthetic_games(
    std::uint64_t seed,
    std::size_t games);

/*
{
  "責務": { "make_synthetic_examples": "ランダムな自己対局から、小さい合成の学習例を作る（#313）" },
  "処理": [
    "初期局面から、合法手をランダムに選ぶ自己対局を games 局行う（手が無い側は pass）",
    "各局面を例にし、policy は合法手（pass を含む）への一様分布、value は終局の石数から求めた WDL（手番側視点）とする"
  ],
  "引数": {
    "seed": "対局の乱数の seed",
    "games": "対局数"
  },
  "戻り値": { "vector<TrainingExample>": "局面ごとの例" },
  "補足": "大規模な学習には使わない。学習の配線と決定性を確かめるための合成データ（教師は未導入）"
}
*/
[[nodiscard]] std::vector<TrainingExample> make_synthetic_examples(
    std::uint64_t seed,
    std::size_t games);

}  // namespace kadoka::othello::simple_learning
