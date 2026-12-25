#include "kadoka_othello/frontier_sampler.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::frontier_sampler {

namespace {

namespace fr = fallback_recipe;

/*
{
  "責務": { "require_finite_nonneg": "値が有限で 0 以上であることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す項目名" },
  "エラー": { "std::invalid_argument": "有限でない、または負の時" }
}
*/
void require_finite_nonneg(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string("frontier sampler: ") + name + " は有限で 0 以上にしてください");
    }
}

/*
{
  "責務": { "require_unit": "値が有限で 0〜1 の範囲にあることを確かめる" },
  "引数": { "value": "確かめる値", "name": "エラーに出す項目名" },
  "エラー": { "std::invalid_argument": "0〜1 の外、または有限でない時" }
}
*/
void require_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string("frontier sampler: ") + name + " は 0〜1 にしてください");
    }
}

/*
{
  "責務": { "validate_observation": "1 件の観測の値が使える範囲にあることを確かめる（Issue #67）" },
  "処理": [
    "正準局面キー・グループ識別子・route が空でないことを確かめる",
    "uncertainty・disagreement は 0〜1、post_exit_loss・value_label は有限、duplicate_count は 1 以上を確かめる"
  ],
  "引数": { "observation": "観測" },
  "エラー": { "std::invalid_argument": "上の条件を満たさない時" }
}
*/
void validate_observation(const FrontierObservation& observation) {
    if (observation.canonical_key.empty() || observation.frontier_group_id.empty() ||
        observation.route_id.empty()) {
        throw std::invalid_argument("frontier sampler: canonical_key・frontier_group_id・route_id は空にできません");
    }
    require_unit(observation.uncertainty, "uncertainty");
    require_unit(observation.disagreement, "disagreement");
    require_finite_nonneg(observation.post_exit_loss, "post_exit_loss");
    if (!std::isfinite(observation.value_label)) {
        throw std::invalid_argument("frontier sampler: value_label は有限にしてください");
    }
    if (observation.duplicate_count == 0) {
        throw std::invalid_argument("frontier sampler: duplicate_count は 1 以上にしてください");
    }
}

/*
{
  "責務": { "validate_recipe": "Recipe の数値が使える範囲にあることを確かめる（Issue #67）" },
  "処理": [
    "sample_budget は 1 以上、anchor_percent は 0〜100 を確かめる",
    "各重みは有限で 0 以上、uncertain_threshold は 0〜1、high_frequency_min_count は 1 以上を確かめる",
    "route の quota は 0〜100 で、合計が 100 以下であることを確かめる"
  ],
  "引数": { "recipe": "Recipe" },
  "エラー": { "std::invalid_argument": "上の条件を満たさない時" }
}
*/
void validate_recipe(const FrontierRecipe& recipe) {
    if (recipe.sample_budget == 0) {
        throw std::invalid_argument("frontier sampler: sample_budget は 1 以上にしてください");
    }
    if (!std::isfinite(recipe.anchor_percent) || recipe.anchor_percent < 0.0 || recipe.anchor_percent > 100.0) {
        throw std::invalid_argument("frontier sampler: anchor_percent は 0〜100 にしてください");
    }
    require_finite_nonneg(recipe.weight_frequency, "weight_frequency");
    require_finite_nonneg(recipe.weight_uncertainty, "weight_uncertainty");
    require_finite_nonneg(recipe.weight_disagreement, "weight_disagreement");
    require_finite_nonneg(recipe.weight_post_exit_loss, "weight_post_exit_loss");
    require_finite_nonneg(recipe.weight_novelty, "weight_novelty");
    require_unit(recipe.uncertain_threshold, "uncertain_threshold");
    if (recipe.high_frequency_min_count == 0) {
        throw std::invalid_argument("frontier sampler: high_frequency_min_count は 1 以上にしてください");
    }
    double quota_sum = 0.0;
    for (const auto& [route, percent] : recipe.route_quota_percent) {
        if (route.empty() || !std::isfinite(percent) || percent < 0.0 || percent > 100.0) {
            throw std::invalid_argument("frontier sampler: route_quota_percent は 0〜100 の値にしてください");
        }
        quota_sum += percent;
    }
    if (quota_sum > 100.0) {
        throw std::invalid_argument("frontier sampler: route_quota_percent の合計は 100 以下にしてください");
    }
}

/*
{
  "責務": { "group_for_kind": "派生 Dataset の種類から学習グループを決める（Issue #67）" },
  "引数": { "kind": "派生 Dataset の種類" },
  "戻り値": { "TrainingGroup": "学習グループ。監査用の Dataset は学習グループを変えない印として GlobalAnchor 以外の既定値を返す" },
  "補足": ["監査用（book_on_route_audit）の観測は group を変えないので、この関数は使わない"]
}
*/
fr::TrainingGroup group_for_kind(DerivedDatasetKind kind) {
    switch (kind) {
        case DerivedDatasetKind::BookFrontierFirstExit:
            return fr::TrainingGroup::FrontierDistance0;
        case DerivedDatasetKind::BookFrontierNear12Ply:
            return fr::TrainingGroup::PostExit;
        case DerivedDatasetKind::BookFrontierHighFrequency:
            return fr::TrainingGroup::HighFrequencyFrontier;
        case DerivedDatasetKind::BookFrontierUncertain:
            return fr::TrainingGroup::HardCase;
        case DerivedDatasetKind::GlobalFallbackAnchor:
            return fr::TrainingGroup::GlobalAnchor;
        case DerivedDatasetKind::BookOnRouteAudit:
            break;
    }
    return fr::TrainingGroup::FrontierDistance0;
}

// 優先度と、同点の時の決定的な順序を持つ候補
struct Ranked {
    const FrontierObservation* observation{nullptr};
    double priority{0.0};
};

/*
{
  "責務": { "ranked_before": "候補の並び順。優先度の高い順、同点は正準局面キー・グループ・route・dataset の昇順（Issue #67）" },
  "引数": { "lhs": "候補", "rhs": "候補" },
  "戻り値": { "bool": "lhs を先に置くなら真" },
  "補足": ["入力の順序に依らず同じ並びになるように、全ての鍵を比べる"]
}
*/
bool ranked_before(const Ranked& lhs, const Ranked& rhs) {
    if (lhs.priority != rhs.priority) return lhs.priority > rhs.priority;
    const auto& a = *lhs.observation;
    const auto& b = *rhs.observation;
    return std::tie(a.canonical_key, a.frontier_group_id, a.route_id, a.dataset_id, a.encounter_count) <
           std::tie(b.canonical_key, b.frontier_group_id, b.route_id, b.dataset_id, b.encounter_count);
}

}  // namespace

/*
{
  "責務": { "derived_dataset_name": "派生 Dataset の種類を書式用の snake_case の名前にする（Issue #67）" },
  "引数": { "kind": "派生 Dataset の種類" },
  "戻り値": { "string": "Dataset の名前（例: book_frontier_first_exit）" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string derived_dataset_name(DerivedDatasetKind kind) {
    switch (kind) {
        case DerivedDatasetKind::BookFrontierFirstExit:
            return "book_frontier_first_exit";
        case DerivedDatasetKind::BookFrontierNear12Ply:
            return "book_frontier_near_1_2ply";
        case DerivedDatasetKind::BookFrontierHighFrequency:
            return "book_frontier_high_frequency";
        case DerivedDatasetKind::BookFrontierUncertain:
            return "book_frontier_uncertain";
        case DerivedDatasetKind::BookOnRouteAudit:
            return "book_on_route_audit";
        case DerivedDatasetKind::GlobalFallbackAnchor:
            return "global_fallback_anchor";
    }
    throw std::invalid_argument("frontier sampler: 未知の派生 Dataset の種類です");
}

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
std::vector<FrontierObservation> observations_from_book_sessions(
    const std::vector<custom_book::BookSessionState>& sessions, const std::string& dataset_id) {
    if (dataset_id.empty()) {
        throw std::invalid_argument("frontier sampler: dataset_id は空にできません");
    }
    // (局面キー, route) ごとに数える。map なので出力の順は入力の順に依らない
    std::map<std::pair<std::string, std::string>, FrontierObservation> counted;
    for (const auto& session : sessions) {
        if (session.first_offbook_position.empty()) continue;
        auto key = std::make_pair(session.first_offbook_position, session.route_id);
        auto it = counted.find(key);
        if (it == counted.end()) {
            FrontierObservation obs;
            obs.frontier_group_id = session.first_offbook_position;
            obs.canonical_key = session.first_offbook_position;
            obs.route_id = session.route_id;
            obs.dataset_id = dataset_id;
            obs.group = fr::TrainingGroup::FrontierDistance0;
            obs.first_exit = true;
            obs.plies_after_exit = 0;
            it = counted.emplace(key, obs).first;
        }
        it->second.encounter_count += 1;
    }
    std::vector<FrontierObservation> out;
    out.reserve(counted.size());
    for (auto& [key, obs] : counted) out.push_back(std::move(obs));
    return out;
}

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
DerivedDataset derive_dataset(const std::vector<FrontierObservation>& observations, DerivedDatasetKind kind,
                              const FrontierRecipe& recipe) {
    validate_recipe(recipe);
    for (const auto& obs : observations) validate_observation(obs);

    DerivedDataset out;
    out.kind = kind;
    for (const auto& obs : observations) {
        bool take = false;
        switch (kind) {
            case DerivedDatasetKind::BookFrontierFirstExit:
                take = obs.first_exit;
                break;
            case DerivedDatasetKind::BookFrontierNear12Ply:
                take = obs.plies_after_exit == 1 || obs.plies_after_exit == 2;
                break;
            case DerivedDatasetKind::BookFrontierHighFrequency:
                take = obs.encounter_count >= recipe.high_frequency_min_count;
                break;
            case DerivedDatasetKind::BookFrontierUncertain:
                take = obs.uncertainty >= recipe.uncertain_threshold ||
                       obs.disagreement >= recipe.uncertain_threshold;
                break;
            case DerivedDatasetKind::BookOnRouteAudit:
                take = obs.on_book;
                break;
            case DerivedDatasetKind::GlobalFallbackAnchor:
                take = obs.group == fr::TrainingGroup::GlobalAnchor;
                break;
        }
        if (!take) continue;
        FrontierObservation copy = obs;
        if (kind != DerivedDatasetKind::BookOnRouteAudit) copy.group = group_for_kind(kind);
        out.observations.push_back(std::move(copy));
    }
    return out;
}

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
double frontier_priority(const FrontierObservation& observation, const FrontierRecipe& recipe) {
    validate_observation(observation);
    validate_recipe(recipe);
    const double frequency = std::log1p(static_cast<double>(observation.encounter_count));
    const double novelty = 1.0 / static_cast<double>(observation.duplicate_count);
    return recipe.weight_frequency * frequency + recipe.weight_uncertainty * observation.uncertainty +
           recipe.weight_disagreement * observation.disagreement +
           recipe.weight_post_exit_loss * observation.post_exit_loss + recipe.weight_novelty * novelty;
}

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
FrontierSelection select_frontier_samples(const std::vector<FrontierObservation>& observations,
                                          const FrontierRecipe& recipe) {
    validate_recipe(recipe);

    // 優先度を求めて並べ、同じ正準局面は先頭の 1 件だけを残す
    std::vector<Ranked> ranked;
    ranked.reserve(observations.size());
    for (const auto& obs : observations) {
        ranked.push_back(Ranked{&obs, frontier_priority(obs, recipe)});
    }
    std::sort(ranked.begin(), ranked.end(), ranked_before);
    std::set<std::string> seen_keys;
    std::vector<Ranked> unique;
    for (const auto& r : ranked) {
        if (seen_keys.insert(r.observation->canonical_key).second) unique.push_back(r);
    }

    // anchor と frontier の枠に分ける
    const auto budget = recipe.sample_budget;
    const auto anchor_slots = static_cast<std::size_t>(
        std::ceil(static_cast<double>(budget) * recipe.anchor_percent / 100.0));
    const std::size_t frontier_slots = budget - anchor_slots;

    std::vector<std::size_t> anchor_index;
    std::vector<std::size_t> frontier_index;
    for (std::size_t i = 0; i < unique.size(); ++i) {
        if (unique[i].observation->group == fr::TrainingGroup::GlobalAnchor) {
            anchor_index.push_back(i);
        } else {
            frontier_index.push_back(i);
        }
    }
    if (anchor_index.size() < anchor_slots) {
        throw std::invalid_argument("frontier sampler: global_fallback_anchor の候補が anchor 枠の下限に届きません");
    }

    FrontierSelection selection;
    std::vector<bool> taken(unique.size(), false);
    for (std::size_t k = 0; k < anchor_slots; ++k) {
        taken[anchor_index[k]] = true;
    }
    selection.anchor_count = anchor_slots;

    // route の最小の割合を先に埋める（route 名の順に決定的に行う）
    std::size_t frontier_taken = 0;
    for (const auto& [route, percent] : recipe.route_quota_percent) {
        const auto quota = static_cast<std::size_t>(std::floor(static_cast<double>(frontier_slots) * percent / 100.0));
        std::size_t got = 0;
        for (std::size_t k = 0; k < frontier_index.size() && got < quota; ++k) {
            const std::size_t i = frontier_index[k];
            if (taken[i] || unique[i].observation->route_id != route) continue;
            taken[i] = true;
            ++got;
            ++frontier_taken;
        }
    }

    // 残りの frontier 枠を、route によらず優先度順に埋める
    for (std::size_t k = 0; k < frontier_index.size() && frontier_taken < frontier_slots; ++k) {
        const std::size_t i = frontier_index[k];
        if (taken[i]) continue;
        taken[i] = true;
        ++frontier_taken;
    }
    selection.frontier_shortfall = frontier_slots - frontier_taken;

    // 選んだものを sample にする
    for (std::size_t i = 0; i < unique.size(); ++i) {
        if (!taken[i]) continue;
        const FrontierObservation& obs = *unique[i].observation;
        fr::FallbackSample s;
        s.sample_id = obs.canonical_key;
        s.frontier_group_id = obs.frontier_group_id;
        s.group = obs.group;
        s.board_key = obs.canonical_key;
        s.value_label = obs.value_label;
        s.policy_label = obs.policy_label;
        s.teacher_provenance = obs.teacher_provenance;
        s.sample_weight = 1.0;
        s.route_id = obs.route_id;
        s.dataset_id = obs.dataset_id;
        selection.route_counts[obs.route_id] += 1;
        selection.samples.push_back(std::move(s));
    }
    std::sort(selection.samples.begin(), selection.samples.end(),
              [](const fr::FallbackSample& a, const fr::FallbackSample& b) { return a.sample_id < b.sample_id; });
    return selection;
}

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
bool OverlapAudit::clean() const {
    return shared_groups.empty() && shared_keys.empty();
}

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
OverlapAudit audit_split_overlap(const fr::FallbackSplit& split, const std::vector<fr::FallbackSample>& benchmark) {
    // 側の印: train=1, validation=2, route_holdout=4, benchmark=8。跨がりは 2 つ以上の印
    constexpr int kTrain = 1;
    constexpr int kValidation = 2;
    constexpr int kHoldout = 4;
    constexpr int kBenchmark = 8;
    std::map<std::string, int> group_sides;
    std::map<std::string, int> key_sides;
    auto mark = [&](const std::vector<fr::FallbackSample>& samples, int side) {
        for (const auto& s : samples) {
            group_sides[s.frontier_group_id] |= side;
            key_sides[s.board_key] |= side;
        }
    };
    mark(split.train, kTrain);
    mark(split.validation, kValidation);
    mark(split.route_holdout, kHoldout);
    mark(benchmark, kBenchmark);

    OverlapAudit audit;
    auto multi_sided = [](int bits) { return (bits & (bits - 1)) != 0; };
    for (const auto& [group, bits] : group_sides) {
        if (multi_sided(bits)) audit.shared_groups.push_back(group);
    }
    for (const auto& [key, bits] : key_sides) {
        if (multi_sided(bits)) audit.shared_keys.push_back(key);
    }
    return audit;
}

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
FrontierModelMetadata make_frontier_model_metadata(const FrontierRecipe& recipe,
                                                   std::vector<std::string> source_dataset_versions,
                                                   std::string code_version, std::uint64_t seed) {
    validate_recipe(recipe);
    if (recipe.recipe_id.empty() || recipe.version.empty() || recipe.book_checksum.empty()) {
        throw std::invalid_argument("frontier sampler: recipe_id・version・book_checksum は空にできません");
    }

    fr::FallbackRecipe base_recipe;
    base_recipe.recipe_id = recipe.recipe_id;
    base_recipe.version = recipe.version;
    base_recipe.book_checksum = recipe.book_checksum;
    base_recipe.validation_percent = 0;
    base_recipe.split_seed = 0;
    base_recipe.global_anchor_min_ratio = 0.0;

    FrontierModelMetadata metadata;
    metadata.base = fr::make_model_metadata(base_recipe, source_dataset_versions, std::move(code_version), seed);
    metadata.source_dataset_versions = std::move(source_dataset_versions);

    // Recipe の全項目を固定順に並べ、重みや quota が変わると hash も変わるようにする
    std::ostringstream text;
    text << std::setprecision(17) << kFrontierRecipeFormat << '\n'
         << recipe.recipe_id << '\n'
         << recipe.version << '\n'
         << recipe.book_checksum << '\n'
         << recipe.sample_budget << '\n'
         << recipe.anchor_percent << '\n'
         << recipe.weight_frequency << '\n'
         << recipe.weight_uncertainty << '\n'
         << recipe.weight_disagreement << '\n'
         << recipe.weight_post_exit_loss << '\n'
         << recipe.weight_novelty << '\n'
         << recipe.high_frequency_min_count << '\n'
         << recipe.uncertain_threshold << '\n';
    for (const auto& [route, percent] : recipe.route_quota_percent) {
        text << "quota:" << route << '=' << percent << '\n';
    }
    metadata.frontier_recipe_hash = "sha256:" + sha256_hex(text.str());
    return metadata;
}

}  // namespace kadoka::othello::frontier_sampler
