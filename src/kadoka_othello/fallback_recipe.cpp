#include "kadoka_othello/fallback_recipe.hpp"

#include <cmath>
#include <set>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::fallback_recipe {

namespace {

// 文字列の sha256 を sha256:<hex> の形で返す
std::string sha256_tagged(const std::string& text) {
    Sha256Hasher hasher;
    hasher.update(reinterpret_cast<const unsigned char*>(text.data()), text.size());
    return "sha256:" + hasher.finish_hex();
}

// FNV-1a 64 bit。グループの割り当てに使う（版が変わるまで値は変わらない）
std::uint64_t fnv1a(const std::string& text) {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const unsigned char byte : text) {
        hash ^= byte;
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

// 実効の重み（サンプルの重み × グループの倍率）
double effective_weight(const FallbackSample& s, const FallbackRecipe& recipe) {
    const auto it = recipe.group_weights.find(s.group);
    const double group_factor = it == recipe.group_weights.end() ? 1.0 : it->second;
    return s.sample_weight * group_factor;
}

}  // namespace

/*
{
  "責務": { "training_group_name": "TrainingGroup を書式用の snake_case 文字列にする（#288）" },
  "引数": { "group": "学習グループ" },
  "戻り値": { "string": "グループの名前" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string training_group_name(TrainingGroup group) {
    switch (group) {
        case TrainingGroup::FrontierDistance0: return "frontier_distance_0";
        case TrainingGroup::PostExit: return "post_exit";
        case TrainingGroup::HighFrequencyFrontier: return "high_frequency_frontier";
        case TrainingGroup::HardCase: return "hard_case";
        case TrainingGroup::NewlyPromotedNeighborhood: return "newly_promoted_neighborhood";
        case TrainingGroup::GlobalAnchor: return "global_anchor";
    }
    throw std::invalid_argument("fallback recipe: 未知の学習グループです");
}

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
void validate_samples(const std::vector<FallbackSample>& samples) {
    std::set<std::string> ids;
    for (const auto& s : samples) {
        if (!ids.insert(s.sample_id).second) {
            throw std::invalid_argument("fallback recipe: sample_id が重複しています");
        }
        if (s.frontier_group_id.empty() || s.board_key.empty()) {
            throw std::invalid_argument("fallback recipe: frontier_group_id と board_key は空にできません");
        }
        if (!std::isfinite(s.value_label)) {
            throw std::invalid_argument("fallback recipe: value_label が有限ではありません");
        }
        if (!std::isfinite(s.sample_weight) || s.sample_weight <= 0.0) {
            throw std::invalid_argument("fallback recipe: sample_weight は有限で 0 より大きくしてください");
        }
    }
}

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
FallbackSplit split_fallback_samples(const std::vector<FallbackSample>& samples, const FallbackRecipe& recipe) {
    validate_samples(samples);
    if (recipe.validation_percent > 100) {
        throw std::invalid_argument("fallback recipe: validation_percent は 0〜100 にしてください");
    }
    if (!std::isfinite(recipe.global_anchor_min_ratio) || recipe.global_anchor_min_ratio < 0.0 ||
        recipe.global_anchor_min_ratio > 1.0) {
        throw std::invalid_argument("fallback recipe: global_anchor_min_ratio は 0〜1 にしてください");
    }

    // holdout route に入るグループは、そのグループの全サンプルを holdout に回す
    std::set<std::string> holdout_groups;
    for (const auto& s : samples) {
        if (recipe.holdout_routes.count(s.route_id) != 0) holdout_groups.insert(s.frontier_group_id);
    }

    FallbackSplit split;
    double anchor_weight = 0.0;
    double train_weight = 0.0;
    for (const auto& s : samples) {
        if (holdout_groups.count(s.frontier_group_id) != 0) {
            split.route_holdout.push_back(s);
            continue;
        }
        // グループ単位の決定的な割り当て。サンプルの順序と route には依らない
        const std::uint64_t bucket =
            fnv1a(std::to_string(recipe.split_seed) + "|" + s.frontier_group_id) % 100;
        if (bucket < recipe.validation_percent) {
            split.validation.push_back(s);
        } else {
            split.train.push_back(s);
            const double w = effective_weight(s, recipe);
            train_weight += w;
            if (s.group == TrainingGroup::GlobalAnchor) anchor_weight += w;
        }
    }
    split.anchor_ratio = train_weight > 0.0 ? anchor_weight / train_weight : 0.0;
    if (split.anchor_ratio < recipe.global_anchor_min_ratio) {
        throw std::invalid_argument("fallback recipe: global_anchor の割合が下限に届きません");
    }
    return split;
}

/*
{
  "責務": { "validate_model_input_spec": "model の入力に route が入っていないことを確かめる（#288）" },
  "処理": ["入力の名前に route・history・game_id が含まれれば拒否する（hidden behavior を作らない）"],
  "引数": { "input_names": "model の入力の名前の一覧" },
  "戻り値": { "なし": "" },
  "エラー": { "std::invalid_argument": "route などの履歴の情報が入力にある時" }
}
*/
void validate_model_input_spec(const std::vector<std::string>& input_names) {
    const char* forbidden[] = {"route", "history", "game_id", "move_history"};
    for (const auto& name : input_names) {
        for (const char* word : forbidden) {
            if (name.find(word) != std::string::npos) {
                throw std::invalid_argument("fallback recipe: route や履歴を model の入力にしてはいけません: " + name);
            }
        }
    }
}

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
FallbackModelMetadata make_model_metadata(const FallbackRecipe& recipe,
                                          std::vector<std::string> dataset_ids,
                                          std::string code_version,
                                          std::uint64_t seed) {
    std::ostringstream text;
    text << kFallbackRecipeFormat << "|id=" << recipe.recipe_id << "|version=" << recipe.version
         << "|book=" << recipe.book_checksum << "|val=" << recipe.validation_percent
         << "|split_seed=" << recipe.split_seed << "|anchor=" << recipe.global_anchor_min_ratio << "|routes=";
    for (const auto& r : recipe.holdout_routes) text << r << ",";
    text << "|weights=";
    for (const auto& [group, w] : recipe.group_weights) text << training_group_name(group) << ":" << w << ",";

    FallbackModelMetadata m;
    m.book_checksum = recipe.book_checksum;
    m.recipe_id = recipe.recipe_id;
    m.recipe_version = recipe.version;
    m.dataset_ids = std::move(dataset_ids);
    m.code_version = std::move(code_version);
    m.seed = seed;
    m.training_config_hash = sha256_tagged(text.str());
    return m;
}

/*
{
  "責務": { "is_compatible_with_book": "model が指定の book の checksum と対応しているかを返す（#288・#289）" },
  "引数": { "metadata": "model metadata", "book_checksum": "現在の book の checksum" },
  "戻り値": { "bool": "一致すれば true。一致しなければ bundle として使わない" },
  "副作用": "なし"
}
*/
bool is_compatible_with_book(const FallbackModelMetadata& metadata, const std::string& book_checksum) {
    return !book_checksum.empty() && metadata.book_checksum == book_checksum;
}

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
RunDeltaReport report_run_delta(double frontier_before, double frontier_after,
                                double global_before, double global_after,
                                double max_global_regression) {
    const double values[] = {frontier_before, frontier_after, global_before, global_after, max_global_regression};
    for (double v : values) {
        if (!std::isfinite(v)) throw std::invalid_argument("fallback recipe: 評価値が有限ではありません");
    }
    if (max_global_regression < 0.0) {
        throw std::invalid_argument("fallback recipe: 退行の上限は 0 以上にしてください");
    }
    RunDeltaReport r;
    r.frontier_delta = frontier_after - frontier_before;
    r.global_delta = global_after - global_before;
    r.global_regressed = r.global_delta < -max_global_regression;
    return r;
}

}  // namespace kadoka::othello::fallback_recipe
