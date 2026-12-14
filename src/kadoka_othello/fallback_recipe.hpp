#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kadoka::othello::fallback_recipe {

// fallback 学習の Recipe の書式の識別子（#288）
inline constexpr const char* kFallbackRecipeFormat = "kadoka.fallback_recipe.v1";

/*
{
  "責務": { "TrainingGroup": "fallback 学習の学習グループ。frontier からの距離と難しさで分ける（#288）" },
  "処理": [
    "frontier_distance_0 は最初に book を外れた局面",
    "post_exit は外れた後の N 手以内の局面",
    "high_frequency_frontier は頻出の frontier 局面",
    "hard_case は不確実性・engine 間の不一致が大きい局面",
    "newly_promoted_neighborhood は新しく昇格した Book の周辺",
    "global_anchor は全体の退行を防ぐための一般局面"
  ]
}
*/
enum class TrainingGroup : std::uint8_t {
    FrontierDistance0,
    PostExit,
    HighFrequencyFrontier,
    HardCase,
    NewlyPromotedNeighborhood,
    GlobalAnchor,
};

/*
{
  "責務": { "training_group_name": "TrainingGroup を書式用の snake_case 文字列にする（#288）" },
  "引数": { "group": "学習グループ" },
  "戻り値": { "string": "グループの名前" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string training_group_name(TrainingGroup group);

/*
{
  "責務": { "FallbackSample": "fallback 学習の 1 サンプル。route は分割と評価の slice に使い、入力には入れない（#288）" },
  "フィールド": {
    "sample_id": "dataset 内で一意な識別子（重複は拒否する）",
    "frontier_group_id": "最初の exit 局面とその子孫 N 手を束ねた識別子。分割はこの単位で行う",
    "group": "学習グループ",
    "board_key": "盤面の局面キー（入力の元になる。route は含まない）",
    "value_label": "value の教師値（有限）",
    "policy_label": "policy の教師（合法手の位置。無ければ空）",
    "teacher_provenance": "教師の出所（engine・版など）",
    "sample_weight": "学習の重み（有限で 0 より大きい）",
    "route_id": "到達した route の識別子（分割・評価の slice にだけ使う）",
    "dataset_id": "元の dataset の識別子"
  }
}
*/
struct FallbackSample {
    std::string sample_id;
    std::string frontier_group_id;
    TrainingGroup group{TrainingGroup::FrontierDistance0};
    std::string board_key;
    double value_label{0.0};
    std::string policy_label;
    std::string teacher_provenance;
    double sample_weight{1.0};
    std::string route_id;
    std::string dataset_id;
};

/*
{
  "責務": { "FallbackRecipe": "fallback 学習の Dataset Recipe。分割・混合・seed をまとめて固定する（#288）" },
  "フィールド": {
    "recipe_id": "Recipe の識別子",
    "version": "Recipe の版。判定規則を変えたら上げる",
    "book_checksum": "対応する book の checksum（model metadata に残す）",
    "validation_percent": "validation に回す frontier グループの割合（0〜100 の整数）",
    "split_seed": "グループ分割の seed",
    "holdout_routes": "validation の route holdout に使う route の集合",
    "global_anchor_min_ratio": "学習データに占める global_anchor の最小の割合（0 固定にしない）。0〜1",
    "group_weights": "学習グループごとの重み倍率（無ければ 1）"
  }
}
*/
struct FallbackRecipe {
    std::string recipe_id;
    std::string version;
    std::string book_checksum;
    std::size_t validation_percent{20};
    std::uint64_t split_seed{0};
    std::set<std::string> holdout_routes;
    double global_anchor_min_ratio{0.1};
    std::map<TrainingGroup, double> group_weights;
};

/*
{
  "責務": { "FallbackSplit": "グループ単位で分けた学習・validation・route holdout のサンプル（#288）" },
  "フィールド": {
    "train": "学習に使うサンプル",
    "validation": "validation に使うサンプル（frontier グループ単位）",
    "route_holdout": "holdout route のサンプル。train と重ならない",
    "anchor_ratio": "train に占める global_anchor の割合（重み付き。0〜1）"
  }
}
*/
struct FallbackSplit {
    std::vector<FallbackSample> train;
    std::vector<FallbackSample> validation;
    std::vector<FallbackSample> route_holdout;
    double anchor_ratio{0.0};
};

/*
{
  "責務": { "validate_samples": "サンプルの一意性と値を検査する（#288）" },
  "処理": [
    "sample_id の重複を拒否する",
    "frontier_group_id と board_key が空でないことを確かめる",
    "value_label は有限、sample_weight は有限で 0 より大きいことを確かめる"
  ],
  "引数": { "samples": "サンプルの一覧" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "上の条件を満たさない時" }
}
*/
void validate_samples(const std::vector<FallbackSample>& samples);

/*
{
  "責務": { "split_fallback_samples": "frontier グループ単位で train と validation に分け、holdout route を別に取り出す（#288）" },
  "処理": [
    "サンプルを検査する",
    "holdout route のサンプルを route_holdout に入れる。そのグループは train・validation に入れない",
    "frontier_group_id の hash（split_seed 付き）で validation の割合に入るグループを決める。同じグループは必ず同じ側に入る",
    "train に占める global_anchor の割合を数え、min 比率に届かなければ例外にする"
  ],
  "引数": { "samples": "サンプル", "recipe": "Recipe" },
  "戻り値": { "FallbackSplit": "分割の結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "サンプルが不正、または anchor の割合が min に届かない時" },
  "補足": ["leakage を防ぐため、first-exit 局面と子孫は同じグループとして一緒に扱う"]
}
*/
[[nodiscard]] FallbackSplit split_fallback_samples(const std::vector<FallbackSample>& samples,
                                                   const FallbackRecipe& recipe);

/*
{
  "責務": { "validate_model_input_spec": "model の入力に route が入っていないことを確かめる（#288）" },
  "処理": ["入力の名前に route・history・game_id が含まれれば拒否する（hidden behavior を作らない）"],
  "引数": { "input_names": "model の入力の名前の一覧" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "route などの履歴の情報が入力にある時" }
}
*/
void validate_model_input_spec(const std::vector<std::string>& input_names);

/*
{
  "責務": { "FallbackModelMetadata": "fallback model の metadata。book と Recipe に対応づける（#288）" },
  "フィールド": {
    "book_checksum": "対応する book の checksum（bundle の互換性検査に使う）",
    "recipe_id": "Recipe の識別子",
    "recipe_version": "Recipe の版",
    "dataset_ids": "学習に使った dataset の識別子の一覧",
    "code_version": "学習コードの版",
    "seed": "学習の seed",
    "training_config_hash": "学習設定（Recipe を含む）の sha256"
  }
}
*/
struct FallbackModelMetadata {
    std::string book_checksum;
    std::string recipe_id;
    std::string recipe_version;
    std::vector<std::string> dataset_ids;
    std::string code_version;
    std::uint64_t seed{0};
    std::string training_config_hash;
};

/*
{
  "責務": { "make_model_metadata": "Recipe と学習の条件から model metadata を作る（#288）" },
  "処理": [
    "Recipe の内容を固定の順序の文字列にし、sha256 で training_config_hash を作る",
    "book_checksum・recipe_id・recipe_version を Recipe から写す"
  ],
  "引数": { "recipe": "Recipe", "dataset_ids": "dataset の識別子", "code_version": "コードの版", "seed": "学習の seed" },
  "戻り値": { "FallbackModelMetadata": "metadata" },
  "副作用": "なし"
}
*/
[[nodiscard]] FallbackModelMetadata make_model_metadata(const FallbackRecipe& recipe,
                                                        std::vector<std::string> dataset_ids,
                                                        std::string code_version,
                                                        std::uint64_t seed);

/*
{
  "責務": { "is_compatible_with_book": "model が指定の book の checksum と対応しているかを返す（#288・#289）" },
  "引数": { "metadata": "model metadata", "book_checksum": "現在の book の checksum" },
  "戻り値": { "bool": "一致すれば true。一致しなければ bundle として使わない" },
  "副作用": "なし"
}
*/
[[nodiscard]] bool is_compatible_with_book(const FallbackModelMetadata& metadata,
                                           const std::string& book_checksum);

/*
{
  "責務": { "RunDeltaReport": "同じ run の frontier 改善と global 退行を並べて報告する（#288）" },
  "フィールド": {
    "frontier_delta": "frontier 局面の評価の改善量（正なら改善）",
    "global_delta": "global anchor の評価の変化量（負なら退行）",
    "global_regressed": "global の退行が上限を超えたか"
  }
}
*/
struct RunDeltaReport {
    double frontier_delta{0.0};
    double global_delta{0.0};
    bool global_regressed{false};
};

/*
{
  "責務": { "report_run_delta": "frontier の改善と global の退行を同じ報告にまとめる（#288）" },
  "処理": [
    "frontier の改善量と global の変化量を計算する",
    "global の変化量が -max_global_regression より小さければ global_regressed にする"
  ],
  "引数": { "frontier_before": "学習前の frontier の評価", "frontier_after": "学習後", "global_before": "学習前の global", "global_after": "学習後", "max_global_regression": "許す退行の上限（正の値）" },
  "戻り値": { "RunDeltaReport": "報告" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上限が負、または値が有限でない時" }
}
*/
[[nodiscard]] RunDeltaReport report_run_delta(double frontier_before, double frontier_after,
                                              double global_before, double global_after,
                                              double max_global_regression);

}  // namespace kadoka::othello::fallback_recipe
