#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "simple_learning/artifact.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/training.hpp"

namespace kadoka::othello::simple_learning {

// 学習 run を作る trainer の版（artifact の metadata に記録する）
inline constexpr std::string_view kTrainerVersionV1 = "kadoka.simple_learning.trainer.v1";
// run.json と checkpoint.json の書式の識別名
inline constexpr std::string_view kRunFormatV1 = "kadoka.simple_learning.run.v1";
inline constexpr std::string_view kCheckpointFormatV1 = "kadoka.simple_learning.checkpoint.v1";
// run ディレクトリの中の名前
inline constexpr std::string_view kRunFileName = "run.json";
inline constexpr std::string_view kCheckpointDirName = "checkpoints";
inline constexpr std::string_view kCheckpointFileName = "checkpoint.json";
inline constexpr std::string_view kCheckpointWeightsFileName = "weights.f32";
// 最適化手法の名前（v1 は逐次の SGD だけ。AdamW は未対応）
inline constexpr std::string_view kOptimizerSgdV1 = "sgd";
// 盤面の identity（10x10 だけを対象にする）
inline constexpr std::string_view kBoardIdentityV1 = "othello.board_size=10";
// 決定性の水準。1 つの CPU スレッドで逐次に計算するので、同じ入力なら同じビットになる
inline constexpr std::string_view kDeterminismLevelV1 = "cpu_sequential_bitwise";

/*
{
  "責務": { "TrainingRunConfig": "学習 run の設定を保持する。run fingerprint に入る項目と、入らない項目（epoch 数）を分けて持つ（#314）" },
  "フィールド": {
    "model_id": "モデルの識別名（空は不可）",
    "dataset_recipe": "学習データの Recipe を表す正準な文字列（空は不可）。その fingerprint を run に記録する",
    "root_seed": "乱数の根の seed。用途ごとの stream はここから導出する",
    "learning_rate": "学習率（0 より大きく有限）",
    "value_loss_weight": "value 損失の重み（0 以上で有限）",
    "l2_weight_decay": "L2 正則化の係数（0 以上で有限。重みの行列だけに、更新ごとに lr × 係数 の割合で減衰を掛ける）",
    "epochs": "目標の epoch 数（1 以上）。run fingerprint には入れない（途中の run を延長して再開できるようにするため）",
    "holdout_period": "局単位の holdout の周期（2 以上）。局の番号が 周期 − 1 を 周期 で割った余りの局を holdout にする"
  },
  "補足": "学習データは局ごとに渡す。同じ局の局面が train と holdout に混ざらないようにする"
}
*/
struct TrainingRunConfig {
    std::string model_id;
    std::string dataset_recipe;
    std::uint64_t root_seed{1};
    float learning_rate{0.01f};
    float value_loss_weight{0.25f};
    float l2_weight_decay{0.0f};
    std::size_t epochs{1};
    std::size_t holdout_period{5};
};

/*
{
  "責務": { "TrainingRunOptions": "学習の呼び出しごとの指定を保持する（#314）" },
  "フィールド": {
    "max_epochs_this_call": "この呼び出しで進める epoch 数の上限（0 は無制限）。上限に達したら checkpoint を書いて戻る（途中で止めて再開する時に使う）"
  }
}
*/
struct TrainingRunOptions {
    std::size_t max_epochs_this_call{0};
};

/*
{
  "責務": { "HoldoutMetrics": "holdout 局に対する方策と評価値の集計を保持する（#314）" },
  "フィールド": {
    "count": "評価した例の数",
    "policy_top1_agreement": "合法手の中の argmax が、目標の最善手（質量を持つ手）である割合（0 以上 1 以下）",
    "policy_cross_entropy": "合法手だけの softmax に対する、目標分布の交差エントロピーの平均",
    "value_huber": "value の Huber 損失（delta = 1）の平均",
    "value_mae": "value の絶対誤差の平均"
  }
}
*/
struct HoldoutMetrics {
    std::size_t count{0};
    double policy_top1_agreement{0.0};
    double policy_cross_entropy{0.0};
    double value_huber{0.0};
    double value_mae{0.0};
};

/*
{
  "責務": { "RunStreamSeeds": "学習 run の用途ごとの乱数の seed を保持する。同じ root seed でも用途ごとに別の値になる（#314・#455）" },
  "フィールド": {
    "parameter_init": "重みの初期化の seed",
    "dataset_shuffle": "各 epoch の例の並べ替えの seed",
    "minibatch_sampling": "ミニバッチの抽出の seed（v1 の逐次 SGD では使わない。将来用に予約し、checkpoint に状態を残す）"
  }
}
*/
struct RunStreamSeeds {
    std::uint64_t parameter_init{0};
    std::uint64_t dataset_shuffle{0};
    std::uint64_t minibatch_sampling{0};
};

/*
{
  "責務": { "TrainingRunResult": "学習 run の結果（重み・fingerprint・損失・holdout の評価）を保持する（#314）" },
  "フィールド": {
    "run_id": "run fingerprint の先頭 16 桁",
    "run_fingerprint": "run の fingerprint（sha256:<64桁>）",
    "contract_fingerprint": "入力契約・MoveEncoding・architecture の fingerprint（sha256:<64桁>）",
    "dataset_fingerprint": "train と holdout の例の内容の fingerprint（sha256:<64桁>）",
    "seeds": "用途ごとの seed",
    "network": "学習後の重み（completed が false なら途中の重み）",
    "epoch_data_loss": "epoch ごとの平均のデータ損失（policy 交差エントロピー + 重み付き value 二乗誤差）",
    "epochs_completed": "完了した epoch 数",
    "updates": "この run 全体で重みを更新した回数",
    "train_examples": "学習の例の数",
    "holdout_examples": "holdout の例の数",
    "holdout": "holdout の評価（completed の時だけ有効）",
    "completed": "目標の epoch 数に達したかどうか",
    "generation": "最後に書いた checkpoint の generation 番号（0 は未作成）"
  }
}
*/
struct TrainingRunResult {
    std::string run_id;
    std::string run_fingerprint;
    std::string contract_fingerprint;
    std::string dataset_fingerprint;
    RunStreamSeeds seeds;
    Network network;
    std::vector<double> epoch_data_loss;
    std::size_t epochs_completed{0};
    std::size_t updates{0};
    std::size_t train_examples{0};
    std::size_t holdout_examples{0};
    HoldoutMetrics holdout;
    bool completed{false};
    std::uint64_t generation{0};
};

/*
{
  "責務": { "derive_run_stream_seeds": "root seed から、学習 run の用途ごとの seed を導出する（#314・#455）" },
  "処理": [
    "parameter_init・dataset_shuffle・minibatch_sampling の用途を SeedContext に入れて derive_seed で導出する",
    "導出は用途ごとに独立で、同じ用途なら同じ root seed で同じ値になる"
  ],
  "引数": { "root_seed": "乱数の根の seed" },
  "戻り値": { "RunStreamSeeds": "用途ごとの seed" },
  "副作用": "なし"
}
*/
[[nodiscard]] RunStreamSeeds derive_run_stream_seeds(std::uint64_t root_seed);

/*
{
  "責務": { "compute_contract_fingerprint": "入力契約・MoveEncoding・architecture の正準な記述から fingerprint を作る（#314）" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし",
  "補足": "記述は artifact の input_contract.json と network.json の値に合わせる"
}
*/
[[nodiscard]] std::string compute_contract_fingerprint();

/*
{
  "責務": { "compute_dataset_fingerprint": "train と holdout の例の内容（入力・合法性・目標）から fingerprint を作る（#314）" },
  "処理": [
    "train の例、区切り、holdout の例の順に、各値の f32 のビットと合法性を固定の書式で並べる",
    "その並びの sha256 を返す"
  ],
  "引数": {
    "train": "学習の例",
    "holdout": "holdout の例"
  },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string compute_dataset_fingerprint(
    const std::vector<TrainingExample>& train,
    const std::vector<TrainingExample>& holdout);

/*
{
  "責務": { "compute_run_fingerprint": "学習 run の設定と各 fingerprint から、run の fingerprint を作る（#314）" },
  "処理": [
    "trainer・seed 導出・code・contract・recipe・dataset・盤面・モデル・seed・最適化・損失・決定性の水準を、固定の順の key=value の行にする",
    "float は f32 のビットの 16 進数で書く（表示の丸めに依らないため）",
    "epochs は入れない（延長して再開できるようにするため）"
  ],
  "引数": {
    "config": "学習 run の設定",
    "dataset_fingerprint": "compute_dataset_fingerprint の結果"
  },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし",
  "エラー": { "invalid_argument": "model_id または dataset_recipe が空の時" }
}
*/
[[nodiscard]] std::string compute_run_fingerprint(
    const TrainingRunConfig& config,
    const std::string& dataset_fingerprint);

/*
{
  "責務": { "HoldoutSplit": "局単位に分けた学習の例と holdout の例を保持する（#314）" },
  "フィールド": {
    "train": "学習の例（holdout 以外の局の例を局の順に並べたもの）",
    "holdout": "holdout の局の例（局の順）"
  }
}
*/
struct HoldoutSplit {
    std::vector<TrainingExample> train;
    std::vector<TrainingExample> holdout;
};

/*
{
  "責務": { "split_by_game": "局ごとの例を、局単位で train と holdout に分ける（#314）" },
  "処理": [
    "局の番号 g について、g を holdout_period で割った余りが holdout_period − 1 の局を holdout にする",
    "それ以外の局は train にする。同じ局の例は必ず片方だけに入る"
  ],
  "引数": {
    "games": "局ごとの例（局の順）",
    "holdout_period": "holdout の周期（2 以上）"
  },
  "戻り値": { "HoldoutSplit": "局単位に分けた例" },
  "エラー": { "invalid_argument": "holdout_period が 2 未満の時" }
}
*/
[[nodiscard]] HoldoutSplit split_by_game(
    const std::vector<std::vector<TrainingExample>>& games,
    std::size_t holdout_period);

/*
{
  "責務": { "evaluate_holdout": "holdout の例に対する方策の一致率・交差エントロピー・value の誤差を集計する（#314）" },
  "処理": [
    "policy は合法手だけの argmax を選び、その手が目標で質量を持つ（最善手の一つ）なら一致とする",
    "交差エントロピーは合法手だけの softmax に対する目標分布の値の平均",
    "value は Huber（delta = 1）と絶対誤差の平均を求める"
  ],
  "引数": {
    "network": "評価する重み",
    "holdout": "holdout の例（空は不可）"
  },
  "戻り値": { "HoldoutMetrics": "集計の結果" },
  "エラー": { "invalid_argument": "holdout が空の時（集計の母数が無い）" },
  "副作用": "なし（重みは書き換えない）"
}
*/
[[nodiscard]] HoldoutMetrics evaluate_holdout(
    const Network& network,
    const std::vector<TrainingExample>& holdout);

/*
{
  "責務": { "run_training": "局単位の学習データで学習 run を実行、または途中の checkpoint から再開する（#314）" },
  "処理": [
    "設定と学習データを検査し、局単位で train と holdout に分ける",
    "run の fingerprint を作る。run ディレクトリに run.json があれば fingerprint と contract の一致を要求する（違えば拒否）",
    "最新の generation があれば、その checkpoint を検査して読み、重み・shuffle の stream の状態・損失の履歴を戻す。無ければ parameter_init の seed で初期化する",
    "各 epoch は dataset_shuffle の stream で例を並べ替え、1 例ずつ SGD で更新し、終わるたびに新しい generation を immutable に書く",
    "目標の epoch 数に達したら holdout を評価し、run.json の状態を completed にする"
  ],
  "引数": {
    "run_directory": "run の出力先（無ければ作る）",
    "games": "局ごとの学習例（局の順）",
    "config": "学習 run の設定",
    "options": "この呼び出しの指定"
  },
  "戻り値": { "TrainingRunResult": "学習の結果と fingerprint" },
  "副作用": "run ディレクトリに run.json と checkpoints/gen-NNNNNN を書く。既存の generation は上書きしない",
  "エラー": {
    "invalid_argument": "設定・学習例・局の分け方が不正な時（holdout や train が空を含む）",
    "runtime_error": "run.json や checkpoint の fingerprint・contract が一致しない、generation が壊れている、重みが NaN や Inf になった、書けない時"
  },
  "補足": [
    "一括で学習した結果と、途中で止めて再開した結果は、重みと損失がビット一致する（同じ設定・同じ学習例の時）",
    "generation は一時 directory に全部書いてから rename で正式な名前にする。残った一時 directory は読まない"
  ]
}
*/
[[nodiscard]] TrainingRunResult run_training(
    const std::string& run_directory,
    const std::vector<std::vector<TrainingExample>>& games,
    const TrainingRunConfig& config,
    const TrainingRunOptions& options);

/*
{
  "責務": { "make_artifact_metadata": "完了した学習 run の結果から、artifact の metadata（version と fingerprint を含む）を作る（#314）" },
  "引数": {
    "config": "学習 run の設定（model_id に使う）",
    "result": "完了した学習 run の結果"
  },
  "戻り値": { "ArtifactMetadata": "artifact の metadata" },
  "エラー": { "invalid_argument": "result が完了していない時（途中の重みを artifact にしない）" },
  "副作用": "なし"
}
*/
[[nodiscard]] ArtifactMetadata make_artifact_metadata(
    const TrainingRunConfig& config,
    const TrainingRunResult& result);

}  // namespace kadoka::othello::simple_learning
