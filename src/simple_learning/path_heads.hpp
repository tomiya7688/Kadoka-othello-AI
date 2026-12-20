#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/training.hpp"

namespace kadoka::othello::simple_learning {

// 経路（履歴）から作る補助特徴の次元（手数・パス数・直前の手がパスか・直前の手の添字）
inline constexpr std::size_t kPathFeatureSize = 4;

// 経路の特徴。値は有限で、手数とパス数は正規化した値
using PathFeatures = std::array<float, kPathFeatureSize>;

// 経路（着手の policy 添字の列、pass は kPassIndex）。順番は着手順
using PathHistory = std::vector<std::size_t>;

/*
{
  "責務": { "PathExample": "盤面の学習例（State 側、経路に依らない）と、同じ D4 family の印、経路の補助特徴を組にした例を保持する（#137）" },
  "フィールド": {
    "state": "盤面と手番から作った学習例。入力は経路を含まないため、経路が違っても同じ",
    "family_id": "正準形（D4）と手番から決まる family の ID。同じ ID の例が転置局面の群になる",
    "path": "経路の補助特徴。Path 側の head だけが読む"
  },
  "補足": "経路の特徴は state の入力に混ぜない。混ぜると State の value が経路に依存してしまう"
}
*/
struct PathExample {
    TrainingExample state;
    std::uint64_t family_id{};
    PathFeatures path{};
};

/*
{
  "責務": { "PathResidualHead": "経路の特徴から State の value への補正（線形の残差）を作る Path 側の head を保持する（#137）" },
  "フィールド": {
    "weight": "経路の特徴ごとの重み",
    "bias": "偏り（経路が無い時の補正）"
  },
  "補足": "State の value（固定 architecture の value 出力）は変更しない。補正は Path 側だけが持つ"
}
*/
struct PathResidualHead {
    PathFeatures weight{};
    float bias{0.0f};
};

/*
{
  "責務": { "PathHeadOptions": "Path 側 head の学習設定（学習率・epoch・経路の罰則・転置一致の重み）を保持する（#137）" },
  "フィールド": {
    "learning_rate": "学習率（0 より大きく有限）",
    "epochs": "epoch 数（1 以上）。全例を1回の勾配で更新する全バッチ勾配降下",
    "path_penalty": "経路の補正の大きさ（残差の二乗和）への罰則（0 以上で有限）",
    "consistency_weight": "同じ family の value のばらつき（転置一致）への罰則（0 以上で有限）。0 なら一致を見ない"
  }
}
*/
struct PathHeadOptions {
    float learning_rate{0.05f};
    std::size_t epochs{1};
    float path_penalty{0.0f};
    float consistency_weight{0.0f};
};

/*
{
  "責務": { "TranspositionStats": "同じ family（転置局面の群）の value の一致の検査結果を保持する（#137）" },
  "フィールド": {
    "example_count": "検査した例の数",
    "group_count": "family の数（同じ family の例は 1 群）",
    "multi_history_group_count": "2 例以上あり、経路の特徴が 2 種類以上ある群の数",
    "mean_variance": "2 例以上の群ごとの value の母分散の平均（一致していれば 0）",
    "max_spread": "2 例以上の群での value の最大値と最小値の差の最大"
  }
}
*/
struct TranspositionStats {
    std::size_t example_count{};
    std::size_t group_count{};
    std::size_t multi_history_group_count{};
    double mean_variance{};
    double max_spread{};
};

/*
{
  "責務": { "PathHeadReport": "Path 側 head の学習の結果（epoch ごとの損失と、学習前後の転置一致）を保持する（#137）" },
  "フィールド": {
    "epoch_loss": "epoch ごとの損失（目標との二乗誤差・経路罰則・転置一致罰則の正規化した和）。学習前の重みで計算した値",
    "before": "学習前の value（State + 0）の転置一致",
    "after": "学習後の value（State + 残差）の転置一致"
  }
}
*/
struct PathHeadReport {
    std::vector<double> epoch_loss;
    TranspositionStats before;
    TranspositionStats after;
};

/*
{
  "責務": { "encode_path_features": "経路から補助特徴を作る（#137）" },
  "処理": [
    "特徴 0: 手数を 100 で割った値",
    "特徴 1: パスの数を 10 で割り、1 で頭打ちにした値",
    "特徴 2: 直前の手がパスなら 1、そうでなければ 0（経路が空なら 0）",
    "特徴 3: 直前の手の添字を 100 で割った値（経路が空なら 0）"
  ],
  "引数": { "history": "経路の着手の policy 添字の列（pass は kPassIndex）" },
  "戻り値": { "PathFeatures": "経路の補助特徴" },
  "エラー": { "invalid_argument": "添字が kPassIndex 以下でない時" }
}
*/
[[nodiscard]] PathFeatures encode_path_features(const PathHistory& history);

/*
{
  "責務": { "transposition_family_id": "盤面と手番から、D4 の正準形と手番で決まる family_id を作る（#137）" },
  "処理": ["make_position_identity（既定の規則）と make_canonical_family で family_id を求める"],
  "引数": {
    "board": "盤面（正方形）",
    "side": "手番側"
  },
  "戻り値": { "uint64": "family_id。D4 で移した同じ局面と同じ手番は同じ値になる" },
  "エラー": { "invalid_argument": "盤面の一辺が 2 未満の時など、同一性を作れない時" }
}
*/
[[nodiscard]] std::uint64_t transposition_family_id(const Board& board, Player side);

/*
{
  "責務": { "make_path_example": "盤面の学習例と family_id と経路の特徴を組にした例を作る（#137）" },
  "処理": [
    "make_training_example で State 側の例を作る（入力は盤面と手番だけから決まる）",
    "transposition_family_id で family_id を求める",
    "encode_path_features で経路の特徴を求める"
  ],
  "引数": {
    "board": "盤面（一辺は 10）",
    "side": "手番側",
    "best_indices": "同値の最善手の添字（make_training_example と同じ）",
    "value_target": "期待 WDL（手番側視点、-1 以上 1 以下）",
    "history": "この局面に至った経路"
  },
  "戻り値": { "PathExample": "作った例" },
  "エラー": { "invalid_argument": "make_training_example・encode_path_features の条件に違反する時" }
}
*/
[[nodiscard]] PathExample make_path_example(
    const Board& board,
    Player side,
    const std::vector<std::size_t>& best_indices,
    double value_target,
    const PathHistory& history);

/*
{
  "責務": { "group_by_transposition": "例を family_id ごとの群に分け、各群の例の番号（入力の順）を返す（#137）" },
  "引数": { "examples": "経路付きの例" },
  "戻り値": { "map<uint64, vector<size_t>>": "family_id ごとの例の添字の列。添字は入力の順" }
}
*/
[[nodiscard]] std::map<std::uint64_t, std::vector<std::size_t>> group_by_transposition(
    const std::vector<PathExample>& examples);

/*
{
  "責務": { "transposition_stats": "同じ family の群ごとに、与えた value のばらつきを検査する（#137）" },
  "処理": [
    "group_by_transposition で群に分ける",
    "2 例以上の群について母分散と最大と最小の差を求め、群の平均と最大を取る"
  ],
  "引数": {
    "examples": "経路付きの例",
    "values": "例ごとの value（入力と同じ順・同じ長さ）"
  },
  "戻り値": { "TranspositionStats": "検査の結果" },
  "エラー": { "invalid_argument": "values の長さが examples と違う時" }
}
*/
[[nodiscard]] TranspositionStats transposition_stats(
    const std::vector<PathExample>& examples,
    const std::vector<double>& values);

/*
{
  "責務": { "state_value": "State 側の value（経路を使わない固定 network の出力）を返す（#137）" },
  "引数": {
    "network": "重み（形は検査済みであること）",
    "example": "経路付きの例（state だけを読む）"
  },
  "戻り値": { "double": "手番側視点の value（tanh 済み）" }
}
*/
[[nodiscard]] double state_value(const Network& network, const PathExample& example);

/*
{
  "責務": { "path_aware_value": "State の value に Path 側の残差を足した value を返す（#137）" },
  "処理": ["state_value + 残差（weight・path の内積と bias）"],
  "引数": {
    "network": "重み（形は検査済みであること）",
    "head": "Path 側の head",
    "example": "経路付きの例"
  },
  "戻り値": { "double": "経路を含めた手番側視点の value" }
}
*/
[[nodiscard]] double path_aware_value(const Network& network, const PathResidualHead& head, const PathExample& example);

/*
{
  "責務": { "train_path_residual": "Network を変えずに、Path 側の残差 head だけを学習する（#137）" },
  "処理": [
    "State の value を一度求めて固定する（network は更新しない）",
    "損失は (value − 目標)² と、経路の残差 r² の罰則、同じ family の value の母分散の罰則の正規化した和",
    "全例の勾配で head を epochs 回更新する（決定的）"
  ],
  "引数": {
    "network": "凍結する重み（更新しない）",
    "examples": "経路付きの例（空は不可）",
    "head": "学習する Path 側 head（更新される）",
    "options": "学習の設定"
  },
  "戻り値": { "PathHeadReport": "epoch ごとの損失と学習前後の転置一致" },
  "副作用": "head の重みを更新する",
  "エラー": { "invalid_argument": "例が空・学習率や罰則が不正・特徴が有限でない時" },
  "補足": "State の value は経路に依らないため、学習の前後で転置一致の状態側のばらつきは変わらない"
}
*/
[[nodiscard]] PathHeadReport train_path_residual(
    const Network& network,
    const std::vector<PathExample>& examples,
    PathResidualHead& head,
    const PathHeadOptions& options);

/*
{
  "責務": { "apply_history_dropout": "選んだ例の経路の特徴を 0 にして、経路を見ない学習の対照を作る（#137）" },
  "処理": [
    "SplitMix64 で例ごとに [0, 1) の乱数を引き、probability 未満の例の経路の特徴を 0 にする",
    "seed が同じなら同じ例が選ばれる"
  ],
  "引数": {
    "examples": "経路付きの例（書き換える）",
    "seed": "乱数の seed",
    "probability": "経路を落とす確率（0 以上 1 以下）"
  },
  "戻り値": { "size_t": "経路を落とした例の数" },
  "副作用": "examples の経路の特徴を書き換える",
  "エラー": { "invalid_argument": "probability が 0 以上 1 以下でない時" }
}
*/
std::size_t apply_history_dropout(std::vector<PathExample>& examples, std::uint64_t seed, double probability);

/*
{
  "責務": { "shuffle_path_histories": "経路の特徴を例の間で並べ替え、盤面と経路の対応を壊す対照を作る（#137）" },
  "処理": ["SplitMix64 の seed による Fisher-Yates で、例の経路の特徴だけを並べ替える（盤面・family・目標は動かさない）"],
  "引数": {
    "examples": "経路付きの例（書き換える）",
    "seed": "乱数の seed"
  },
  "副作用": "examples の経路の特徴を書き換える",
  "補足": "負の対照（shuffle control）。盤面に対応しない経路で学習して改善しないことを確かめるために使う"
}
*/
void shuffle_path_histories(std::vector<PathExample>& examples, std::uint64_t seed);

}  // namespace kadoka::othello::simple_learning
