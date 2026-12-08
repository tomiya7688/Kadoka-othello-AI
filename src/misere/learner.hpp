#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "misere/features.hpp"
#include "misere/selfplay.hpp"

namespace kadoka::othello::misere {

// 保留（holdout）に回す対局の割合の分母。game_index % 5 == 4 の対局を保留にする
inline constexpr std::size_t kHoldoutModulus = 5;

/*
{
  "責務": { "RidgeStatistics": "段階ごとのリッジ回帰の十分統計量（XᵀX, Xᵀy）を保持する（#321）" },
  "フィールド": {
    "xtx": "段階ごとの XᵀX（行優先で kFeatureCount × kFeatureCount）",
    "xty_wdl": "段階ごとの Xᵀ·wdl",
    "xty_disc": "段階ごとの Xᵀ·disc_diff_target",
    "count": "段階ごとの学習サンプル数"
  },
  "補足": "統計量を保存すれば、途中まで学習した checkpoint から同じ結果で再開できる"
}
*/
struct RidgeStatistics {
    std::array<std::array<double, kFeatureCount * kFeatureCount>, kPhaseCount> xtx{};
    std::array<std::array<double, kFeatureCount>, kPhaseCount> xty_wdl{};
    std::array<std::array<double, kFeatureCount>, kPhaseCount> xty_disc{};
    std::array<std::size_t, kPhaseCount> count{};
};

/*
{
  "責務": { "TrainingCheckpoint": "学習の途中経過（統計量・設定・消費した対局数）を保持する（#321）" },
  "フィールド": {
    "model_version": "モデル版の名前",
    "lambda": "リッジ正則化の係数（0 より大きい）",
    "disc_mix": "学習済み値に使う石数目的の混合率（0 以上 1 以下。0 は WDL のみ、1 は石数のみ）",
    "games_consumed": "学習に使った対局数（保留の対局を含む総数）",
    "stats": "十分統計量"
  }
}
*/
struct TrainingCheckpoint {
    std::string model_version{"misere.ridge.v1"};
    double lambda{1.0};
    double disc_mix{0.5};
    std::size_t games_consumed{0};
    RidgeStatistics stats{};
};

/*
{
  "責務": { "LearnedEvaluator": "学習済みの負けオセロ評価器。段階別の重みで局面値（高いほど有利）を返す（#321）" },
  "フィールド": {
    "model_version": "モデル版の名前",
    "wdl_weights": "WDL 目的の段階別重み",
    "disc_weights": "石数目的の段階別重み",
    "disc_mix": "混合率（0 以上 1 以下）"
  }
}
*/
struct LearnedEvaluator {
    std::string model_version{"misere.ridge.v1"};
    PhaseWeights wdl_weights{};
    PhaseWeights disc_weights{};
    double disc_mix{0.5};

    /*
    {
      "責務": { "evaluate": "盤面を指定側視点で評価する（高いほど side に有利）" },
      "処理": ["WDL 重みと石数重みの内積を disc_mix で混ぜて返す"],
      "引数": { "board": "評価する盤面", "side": "評価する側" },
      "戻り値": { "double": "局面値" }
    }
    */
    [[nodiscard]] double evaluate(const Board& board, Player side) const;
};

/*
{
  "責務": { "HoldoutMetrics": "保留対局での予測精度を保持する（#321）" },
  "フィールド": {
    "samples": "評価したサンプル数",
    "wdl_sign_accuracy": "引き分け以外のサンプルで、値の符号が勝敗と一致した割合（0 以上 1 以下）",
    "wdl_mse": "WDL 目的の平均二乗誤差",
    "disc_mse": "石数目的の平均二乗誤差"
  }
}
*/
struct HoldoutMetrics {
    std::size_t samples{0};
    double wdl_sign_accuracy{0.0};
    double wdl_mse{0.0};
    double disc_mse{0.0};
};

/*
{
  "責務": { "is_holdout_game": "対局が保留（学習に使わない評価用）かを判定する（#321）" },
  "処理": ["game_index を kHoldoutModulus で割った余りが kHoldoutModulus - 1 なら保留とする"],
  "引数": { "provenance": "対局の出所" },
  "戻り値": { "bool": "保留なら真" }
}
*/
[[nodiscard]] bool is_holdout_game(const Provenance& provenance) noexcept;

/*
{
  "責務": { "accumulate_training_games": "学習対象の対局（保留を除く）を統計量に加え、checkpoint を進める（#321）" },
  "処理": [
    "保留対局は統計量に入れず、消費数だけ数える",
    "学習対象の各局面について、特徴量を抽出して段階別の統計量に加える"
  ],
  "引数": {
    "checkpoint": "進める checkpoint",
    "games": "追加する対局の記録（生成順）"
  },
  "戻り値": { "TrainingCheckpoint": "更新後の checkpoint" }
}
*/
[[nodiscard]] TrainingCheckpoint accumulate_training_games(
    TrainingCheckpoint checkpoint,
    const std::vector<MisereGameRecord>& games);

/*
{
  "責務": { "solve_ridge": "統計量からリッジ回帰の解を求め、学習済み評価器を作る（#321）" },
  "処理": [
    "段階ごとに (XᵀX + lambda I) w = Xᵀy を部分ピボットのガウス消去で解く",
    "WDL 目的と石数目的の二つの重み表を作る"
  ],
  "引数": { "checkpoint": "学習の途中経過" },
  "戻り値": { "LearnedEvaluator": "学習済み評価器" },
  "エラー": { "runtime_error": "連立方程式が解けない時（正則化が無い等）" }
}
*/
[[nodiscard]] LearnedEvaluator solve_ridge(const TrainingCheckpoint& checkpoint);

/*
{
  "責務": { "evaluate_holdout": "保留対局のサンプルで予測精度を測る（#321）" },
  "引数": {
    "evaluator": "評価する学習済み評価器",
    "samples": "保留対局から作った学習用サンプル"
  },
  "戻り値": { "HoldoutMetrics": "精度指標" }
}
*/
[[nodiscard]] HoldoutMetrics evaluate_holdout(
    const LearnedEvaluator& evaluator,
    const std::vector<TrainingSample>& samples);

/*
{
  "責務": { "evaluate_baseline_holdout": "固定基準（baseline_weights）の保留精度を、符号一致率で測る（#321）" },
  "処理": ["基準評価の値の符号と勝敗の符号が一致した割合を求める。MSE は比較対象外として 0 にする"],
  "引数": { "samples": "保留対局から作った学習用サンプル" },
  "戻り値": { "HoldoutMetrics": "基準評価の精度指標" }
}
*/
[[nodiscard]] HoldoutMetrics evaluate_baseline_holdout(const std::vector<TrainingSample>& samples);

/*
{
  "責務": { "checkpoint_to_json": "checkpoint を厳密な JSON 文字列にする（#321）" },
  "引数": { "checkpoint": "保存する checkpoint" },
  "戻り値": { "string": "kadoka.misere.checkpoint.v1 形式の JSON" }
}
*/
[[nodiscard]] std::string checkpoint_to_json(const TrainingCheckpoint& checkpoint);

/*
{
  "責務": { "checkpoint_from_json": "JSON 文字列から checkpoint を復元する（#321）" },
  "引数": { "text": "checkpoint_to_json の出力" },
  "戻り値": { "TrainingCheckpoint": "復元した checkpoint" },
  "エラー": { "invalid_argument": "形式・版・配列の長さが不正な時" }
}
*/
[[nodiscard]] TrainingCheckpoint checkpoint_from_json(std::string_view text);

/*
{
  "責務": { "evaluator_to_json": "学習済み評価器を kadoka.misere.model.v1 の JSON にする（#322）" },
  "引数": { "evaluator": "保存する評価器" },
  "戻り値": { "string": "モデルの JSON 文字列" },
  "エラー": { "invalid_argument": "NaN または無限大の重みを含む時" }
}
*/
[[nodiscard]] std::string evaluator_to_json(const LearnedEvaluator& evaluator);

/*
{
  "責務": { "evaluator_from_json": "JSON から学習済み評価器を復元する（#322）" },
  "処理": ["形式名・段階数・特徴量数を検査してから重みを読む"],
  "引数": { "text": "evaluator_to_json の出力" },
  "戻り値": { "LearnedEvaluator": "復元した評価器" },
  "エラー": { "invalid_argument": "形式・寸法・値が不正な時" }
}
*/
[[nodiscard]] LearnedEvaluator evaluator_from_json(std::string_view text);

/*
{
  "責務": { "comparison_report_json": "基準評価と学習済み評価の比較を、事前・事後の成果物として JSON にする（#321）" },
  "引数": {
    "baseline": "固定基準の保留精度（符号一致率のみ比較する）",
    "learned": "学習済み評価の保留精度"
  },
  "戻り値": { "string": "比較結果の JSON" }
}
*/
[[nodiscard]] std::string comparison_report_json(
    const HoldoutMetrics& baseline,
    const HoldoutMetrics& learned);

}  // namespace kadoka::othello::misere
