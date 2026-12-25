#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "kadoka_othello/custom_book_session.hpp"
#include "kadoka_othello/fallback_recipe.hpp"

namespace kadoka::othello::frontier_sampler {

// frontier 優先サンプリングの Recipe の書式の識別子（Issue #67）
inline constexpr const char* kFrontierRecipeFormat = "kadoka.frontier_recipe.v1";

/*
{
  "責務": { "DerivedDatasetKind": "Book frontier から派生する専門 Dataset の種類（Issue #67）" },
  "処理": [
    "book_frontier_first_exit は最初に book を外れた局面",
    "book_frontier_near_1_2ply は離脱後 1〜2 手の局面",
    "book_frontier_high_frequency は頻出の離脱局面",
    "book_frontier_uncertain は confidence が低い、または engine 間の不一致が大きい局面",
    "book_on_route_audit は Book 内の局面の監査用。学習には使わない",
    "global_fallback_anchor は局所特化で通常局面の性能を壊さないための基準データ"
  ]
}
*/
enum class DerivedDatasetKind : std::uint8_t {
    BookFrontierFirstExit,
    BookFrontierNear12Ply,
    BookFrontierHighFrequency,
    BookFrontierUncertain,
    BookOnRouteAudit,
    GlobalFallbackAnchor,
};

/*
{
  "責務": { "derived_dataset_name": "派生 Dataset の種類を書式用の snake_case の名前にする（Issue #67）" },
  "引数": { "kind": "派生 Dataset の種類" },
  "戻り値": { "string": "Dataset の名前（例: book_frontier_first_exit）" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
[[nodiscard]] std::string derived_dataset_name(DerivedDatasetKind kind);

/*
{
  "責務": { "FrontierObservation": "1 つの frontier 局面の観測。優先度の生の要因（頻度・不確実性・不一致・離脱後の悪化・新規性）を値のまま持つ（Issue #67）" },
  "フィールド": {
    "frontier_group_id": "最初の離脱局面とその子孫を束ねる識別子。分割はこの単位で行う",
    "canonical_key": "対称変換で正準化した局面キー。対称形の重複の検出に使う",
    "route_id": "到達した経路の識別子。route 別の混合比に使う",
    "dataset_id": "元の dataset（または book 滞在の記録の集まり）の識別子",
    "group": "学習グループ（派生 Dataset の種類から決まる）",
    "first_exit": "最初に book を外れた局面か",
    "plies_after_exit": "離脱後の手数。離脱の局面なら 0、離脱していなければ -1",
    "on_book": "Book の中の局面か（監査用）",
    "encounter_count": "対局で遭遇した回数（頻度）。0 以上",
    "uncertainty": "不確実性（1 - confidence）。0〜1",
    "disagreement": "engine 間の不一致の割合。0〜1",
    "post_exit_loss": "Book 離脱後の評価の悪化量。0 以上",
    "opponent_strength": "相手の強さの指標。記録のみで優先度には使わない",
    "duplicate_count": "同じ局面の重複数（1 以上）。新規性は 1 / duplicate_count",
    "value_label": "value の教師値（有限）",
    "policy_label": "policy の教師（無ければ空）",
    "teacher_provenance": "教師の出所（engine・版など）"
  }
}
*/
struct FrontierObservation {
    std::string frontier_group_id;
    std::string canonical_key;
    std::string route_id;
    std::string dataset_id;
    fallback_recipe::TrainingGroup group{fallback_recipe::TrainingGroup::FrontierDistance0};
    bool first_exit{false};
    int plies_after_exit{-1};
    bool on_book{false};
    std::uint64_t encounter_count{0};
    double uncertainty{0.0};
    double disagreement{0.0};
    double post_exit_loss{0.0};
    double opponent_strength{0.0};
    std::uint64_t duplicate_count{1};
    double value_label{0.0};
    std::string policy_label;
    std::string teacher_provenance;
};

/*
{
  "責務": { "FrontierRecipe": "frontier 優先サンプリングの Recipe。重み・route 別の混合比・anchor の下限・予算を固定する（Issue #67）" },
  "フィールド": {
    "recipe_id": "Recipe の識別子",
    "version": "Recipe の版。判定規則を変えたら上げる",
    "book_checksum": "対応する book の checksum（model metadata に残す）",
    "sample_budget": "選ぶサンプルの総数（1 以上）",
    "anchor_percent": "総数に占める global_fallback_anchor の最小の割合（0〜100）",
    "weight_frequency": "頻度（log1p の値）の重み（0 以上）",
    "weight_uncertainty": "不確実性の重み（0 以上）",
    "weight_disagreement": "不一致の重み（0 以上）",
    "weight_post_exit_loss": "離脱後の悪化の重み（0 以上）",
    "weight_novelty": "新規性（1 / duplicate_count）の重み（0 以上）",
    "high_frequency_min_count": "頻出とみなす遭遇回数の下限（1 以上）",
    "uncertain_threshold": "不確実とみなす値の下限（0〜1）。不確実性か不一致がこれ以上なら対象",
    "route_quota_percent": "route 名 → frontier 枠に占める最小の割合（0〜100）。合計は 100 以下"
  }
}
*/
struct FrontierRecipe {
    std::string recipe_id;
    std::string version;
    std::string book_checksum;
    std::uint64_t sample_budget{0};
    double anchor_percent{10.0};
    double weight_frequency{1.0};
    double weight_uncertainty{1.0};
    double weight_disagreement{1.0};
    double weight_post_exit_loss{1.0};
    double weight_novelty{0.5};
    std::uint64_t high_frequency_min_count{3};
    double uncertain_threshold{0.5};
    std::map<std::string, double> route_quota_percent;
};

/*
{
  "責務": { "DerivedDataset": "1 種類の派生 Dataset。観測の一覧と種類を持つ（Issue #67）" },
  "フィールド": {
    "kind": "派生 Dataset の種類",
    "observations": "その種類に入った観測（重複を含みうる。選択の段階で重複を除く）"
  }
}
*/
struct DerivedDataset {
    DerivedDatasetKind kind{DerivedDatasetKind::BookFrontierFirstExit};
    std::vector<FrontierObservation> observations;
};

/*
{
  "責務": { "observations_from_book_sessions": "対局の book 滞在の記録から、最初の離脱局面の観測を作る（Issue #66・#67）" },
  "処理": [
    "first_offbook_position が空の記録は除く（Book の中のまま終わった対局）",
    "局面キーと route_id の組ごとに遭遇回数を数え、first_exit と group（FrontierDistance0）を付ける",
    "telemetry には離脱後の手数と評価が無いので、plies_after_exit は 0、uncertainty と disagreement は 0 のままにする。呼び出し側が後から埋める"
  ],
  "引数": { "sessions": "対局の book 滞在の記録の一覧", "dataset_id": "記録の集まりの識別子" },
  "戻り値": { "vector<FrontierObservation>": "局面キー・route の順に並んだ観測の一覧" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "dataset_id が空の時" }
}
*/
[[nodiscard]] std::vector<FrontierObservation> observations_from_book_sessions(
    const std::vector<custom_book::BookSessionState>& sessions, const std::string& dataset_id);

/*
{
  "責務": { "derive_dataset": "観測の一覧から、1 種類の派生 Dataset を作る（Issue #67）" },
  "処理": [
    "book_frontier_first_exit は first_exit の観測だけを入れ、group を FrontierDistance0 にする",
    "book_frontier_near_1_2ply は plies_after_exit が 1 か 2 の観測を入れ、group を PostExit にする",
    "book_frontier_high_frequency は encounter_count が high_frequency_min_count 以上の観測を入れ、group を HighFrequencyFrontier にする",
    "book_frontier_uncertain は uncertainty か disagreement が uncertain_threshold 以上の観測を入れ、group を HardCase にする",
    "book_on_route_audit は on_book の観測だけを入れ、group は変えない（学習には使わない）",
    "global_fallback_anchor は group が GlobalAnchor の観測だけを入れる"
  ],
  "引数": { "observations": "観測の一覧", "kind": "派生 Dataset の種類", "recipe": "Recipe（閾値に使う）" },
  "戻り値": { "DerivedDataset": "派生 Dataset" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "観測または Recipe が不正な時" }
}
*/
[[nodiscard]] DerivedDataset derive_dataset(const std::vector<FrontierObservation>& observations,
                                            DerivedDatasetKind kind, const FrontierRecipe& recipe);

/*
{
  "責務": { "frontier_priority": "観測の優先度を、Recipe の重みで 1 つの値にする（Issue #67）" },
  "処理": [
    "priority = weight_frequency * log1p(encounter_count) + weight_uncertainty * uncertainty + weight_disagreement * disagreement + weight_post_exit_loss * post_exit_loss + weight_novelty / duplicate_count",
    "生の要因は観測に残したまま、この関数の結果だけを選択に使う"
  ],
  "引数": { "observation": "観測", "recipe": "Recipe（重み）" },
  "戻り値": { "double": "優先度（大きいほど先に選ぶ）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "観測または重みが不正な時" }
}
*/
[[nodiscard]] double frontier_priority(const FrontierObservation& observation, const FrontierRecipe& recipe);

/*
{
  "責務": { "FrontierSelection": "frontier 優先サンプリングの結果。選んだサンプルと、枠が埋まらなかった数を明示する（Issue #67）" },
  "フィールド": {
    "samples": "選んだサンプル（sample_id の昇順。sample_id は正準局面キー）",
    "route_counts": "route 別に選んだ数",
    "anchor_count": "global_fallback_anchor として選んだ数",
    "frontier_shortfall": "frontier 枠のうち、候補が足りずに埋まらなかった数（0 が正常）"
  }
}
*/
struct FrontierSelection {
    std::vector<fallback_recipe::FallbackSample> samples;
    std::map<std::string, std::size_t> route_counts;
    std::size_t anchor_count{0};
    std::size_t frontier_shortfall{0};
};

/*
{
  "責務": { "select_frontier_samples": "frontier を優先して sample_budget 件を選ぶ。route の最小の割合と anchor の下限を守る（Issue #67）" },
  "処理": [
    "観測の優先度を求め、canonical_key で重複を除く（同じ正準局面は優先度の高い 1 件だけ残す）",
    "anchor 枠 = ceil(sample_budget * anchor_percent / 100) を、GlobalAnchor の候補から優先度順に取る。候補が足りなければ例外にする",
    "frontier 枠 = sample_budget - anchor 枠。route ごとに floor(frontier 枠 * quota / 100) 件までを優先度順に取る",
    "route の枠を取った後の残りの frontier 枠は、残りの候補を優先度順に埋める。候補が足りなければ frontier_shortfall に数える",
    "選んだものを sample_id の昇順に並べる。入力の順序には依らない"
  ],
  "引数": { "observations": "観測の一覧", "recipe": "Recipe" },
  "戻り値": { "FrontierSelection": "選択の結果" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "観測または Recipe が不正、route の合計が 100 を超える、anchor の候補が下限に届かない時" },
  "補足": ["sample_weight は 1 に固定する。frontier の選択は優先度で行い、学習時の重みは group_weights を使う側で決める"]
}
*/
[[nodiscard]] FrontierSelection select_frontier_samples(const std::vector<FrontierObservation>& observations,
                                                        const FrontierRecipe& recipe);

/*
{
  "責務": { "OverlapAudit": "train・validation・route holdout・benchmark の間で、frontier グループと局面キーが跨がった記録（Issue #67）" },
  "フィールド": {
    "shared_groups": "2 つ以上の側に入った frontier_group_id の一覧（昇順）",
    "shared_keys": "2 つ以上の側に入った board_key（正準局面キー）の一覧（昇順）"
  },
  "補足": ["clean() は両方が空の時に真。空でない時は学習に使ってはいけない"]
}
*/
struct OverlapAudit {
    std::vector<std::string> shared_groups;
    std::vector<std::string> shared_keys;

    // 跨がりが無い時に真
    [[nodiscard]] bool clean() const;
};

/*
{
  "責務": { "audit_split_overlap": "分割と benchmark の間で、グループと正準局面キーの跨がりを検査する（Issue #67）" },
  "処理": [
    "train・validation・route_holdout・benchmark のそれぞれに、サンプルの frontier_group_id と board_key の側を記録する",
    "2 つ以上の側に入っているグループと局面キーを shared_groups・shared_keys に入れる"
  ],
  "引数": { "split": "fallback の分割", "benchmark": "benchmark のサンプル（学習には使わない）" },
  "戻り値": { "OverlapAudit": "監査の結果" },
  "副作用": "なし"
}
*/
[[nodiscard]] OverlapAudit audit_split_overlap(const fallback_recipe::FallbackSplit& split,
                                               const std::vector<fallback_recipe::FallbackSample>& benchmark);

/*
{
  "責務": { "FrontierModelMetadata": "frontier 優先の model metadata。Recipe の内容と元 Dataset の版を残す（Issue #67）" },
  "フィールド": {
    "base": "fallback_recipe の model metadata（book の checksum・Recipe の識別子と版・学習の seed など）",
    "frontier_recipe_hash": "FrontierRecipe の全項目を固定順に並べた文字列の sha256（重みや quota の変更で変わる）",
    "source_dataset_versions": "元にした派生 Dataset・記録の版の一覧"
  }
}
*/
struct FrontierModelMetadata {
    fallback_recipe::FallbackModelMetadata base;
    std::string frontier_recipe_hash;
    std::vector<std::string> source_dataset_versions;
};

/*
{
  "責務": { "make_frontier_model_metadata": "FrontierRecipe と元 Dataset の版から model metadata を作る（Issue #67）" },
  "処理": [
    "Recipe の book_checksum・recipe_id・version を fallback_recipe の Recipe に写し、make_model_metadata で base を作る",
    "FrontierRecipe の全項目を固定順の文字列にし、sha256 で frontier_recipe_hash を作る"
  ],
  "引数": { "recipe": "FrontierRecipe", "source_dataset_versions": "元 Dataset の版", "code_version": "コードの版", "seed": "学習の seed" },
  "戻り値": { "FrontierModelMetadata": "metadata" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "Recipe が不正な時" }
}
*/
[[nodiscard]] FrontierModelMetadata make_frontier_model_metadata(const FrontierRecipe& recipe,
                                                                 std::vector<std::string> source_dataset_versions,
                                                                 std::string code_version,
                                                                 std::uint64_t seed);

}  // namespace kadoka::othello::frontier_sampler
