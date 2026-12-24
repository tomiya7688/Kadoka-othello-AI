#include "kadoka_othello/hard_example_loop.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "fnv1a": "文字列を決定的な 64 bit の hash にする（処理系に依らない）" },
  "引数": { "text": "hash にする文字列" },
  "戻り値": { "uint64_t": "FNV-1a の hash 値" },
  "副作用": "なし"
}
*/
std::uint64_t fnv1a(std::string_view text) {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char c : text) {
        hash ^= static_cast<std::uint64_t>(static_cast<unsigned char>(c));
        hash *= 1099511628211ULL;
    }
    return hash;
}

/*
{
  "責務": { "seeded_key_hash": "seed と文字列から抽選の順序に使う hash を作る" },
  "処理": ["FNV-1a の値に seed を混ぜ、ビットを撹拌する"],
  "引数": { "seed": "抽選の seed", "key": "並べ替えに使う文字列（sample_id）" },
  "戻り値": { "uint64_t": "同じ入力なら同じ値を返す hash" },
  "副作用": "なし"
}
*/
std::uint64_t seeded_key_hash(std::uint64_t seed, std::string_view key) {
    std::uint64_t x = fnv1a(key) ^ (seed * 0x9E3779B97F4A7C15ULL);
    x ^= x >> 33;
    x *= 0xff51afd7ed558ccdULL;
    x ^= x >> 33;
    return x;
}

/*
{
  "責務": { "check_unit": "0〜1 の有限値であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラーに出す項目名" },
  "戻り値": { "double": "検査した値（そのまま返す）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "有限でない、または 0 未満・1 超" }
}
*/
double check_unit(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上 1 以下の有限値でなければなりません");
    }
    return value;
}

/*
{
  "責務": { "check_non_negative": "0以上の有限値であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラーに出す項目名" },
  "戻り値": { "double": "検査した値（そのまま返す）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "有限でない、または 0 未満" }
}
*/
double check_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " は 0 以上の有限値でなければなりません");
    }
    return value;
}

/*
{
  "責務": { "check_positive": "正の有限値であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラーに出す項目名" },
  "戻り値": { "double": "検査した値（そのまま返す）" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "有限でない、または 0 以下" }
}
*/
double check_positive(double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(std::string(name) + " は正の有限値でなければなりません");
    }
    return value;
}

/*
{
  "責務": { "check_weights": "重みと閾値・scale の範囲を検査する" },
  "引数": { "weights": "検査する設定" },
  "戻り値": { "void": "なし" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "重みが負・有限でない、scale が正でない、閾値が 0超1以下でない" }
}
*/
void check_weights(const HardExampleWeights& weights) {
    check_non_negative(weights.uncertainty_weight, "uncertainty_weight");
    check_non_negative(weights.teacher_disagreement_weight, "teacher_disagreement_weight");
    check_non_negative(weights.regret_weight, "regret_weight");
    check_non_negative(weights.model_search_mismatch_weight, "model_search_mismatch_weight");
    check_non_negative(weights.value_error_weight, "value_error_weight");
    check_non_negative(weights.rare_route_weight, "rare_route_weight");
    check_non_negative(weights.recent_failure_weight, "recent_failure_weight");
    check_positive(weights.regret_scale, "regret_scale");
    check_positive(weights.value_error_scale, "value_error_scale");
    const double threshold = check_unit(weights.reason_threshold, "reason_threshold");
    if (threshold <= 0.0) {
        throw std::invalid_argument("reason_threshold は 0 超 1 以下でなければなりません");
    }
}

/*
{
  "責務": { "check_signals": "1局面のシグナルの値の範囲を検査する" },
  "引数": { "signals": "検査するシグナル" },
  "戻り値": { "void": "なし" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "確率的な値が 0〜1 の外、または regret・value_error が負・有限でない" }
}
*/
void check_signals(const HardExampleSignals& signals) {
    check_unit(signals.uncertainty, "uncertainty");
    check_unit(signals.teacher_disagreement, "teacher_disagreement");
    check_non_negative(signals.regret, "regret");
    check_non_negative(signals.value_error, "value_error");
}

/*
{
  "責務": { "check_recipe": "混合比率が 0 以上で合計 1 かを検査する" },
  "引数": { "recipe": "検査する比率" },
  "戻り値": { "void": "なし" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "比率が負・有限でない、または合計が 1 でない（誤差 1e-9 を超える）" }
}
*/
void check_recipe(const HardExampleRecipe& recipe) {
    const double ratios[] = {recipe.base_ratio, recipe.hard_ratio, recipe.rare_ratio, recipe.recent_ratio};
    double sum = 0.0;
    for (const double r : ratios) {
        check_non_negative(r, "recipe の比率");
        sum += r;
    }
    if (std::abs(sum - 1.0) > 1e-9) {
        throw std::invalid_argument("recipe の 4 つの比率の合計は 1 でなければなりません");
    }
}

/*
{
  "責務": { "check_options": "1周の設定（閾値・予算・gate）が使える範囲かを検査する" },
  "引数": { "options": "検査する設定" },
  "戻り値": { "void": "なし" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "閾値が有限でない、deep_threshold が medium_threshold 未満、予算・gate が負・有限でない、重複上限が 0" }
}
*/
void check_options(const HardExampleOptions& options) {
    check_weights(options.weights);
    check_recipe(options.recipe);
    check_non_negative(options.medium_threshold, "medium_threshold");
    check_non_negative(options.deep_threshold, "deep_threshold");
    if (options.deep_threshold < options.medium_threshold) {
        throw std::invalid_argument("deep_threshold は medium_threshold 以上でなければなりません");
    }
    check_non_negative(options.relabel_unit_budget, "relabel_unit_budget");
    check_non_negative(options.gate_min_improvement, "gate_min_improvement");
    if (options.max_duplicates_per_position == 0) {
        throw std::invalid_argument("max_duplicates_per_position は 1 以上でなければなりません");
    }
}

/*
{
  "責務": { "clamp_to_unit": "値を 0〜1 に丸める（検査済みの値に使う）" },
  "引数": { "value": "丸める値" },
  "戻り値": { "double": "0〜1 の値" },
  "副作用": "なし"
}
*/
double clamp_to_unit(double value) {
    return std::min(1.0, std::max(0.0, value));
}

/*
{
  "責務": { "append_number": "数値を JSON 用の文字列にして出力へ足す。非有限値は null にする" },
  "引数": { "out": "足し込み先", "value": "書く数値" },
  "戻り値": { "void": "なし" },
  "副作用": "out へ書き込む"
}
*/
void append_number(std::ostringstream& out, double value) {
    if (!std::isfinite(value)) {
        out << "null";
        return;
    }
    out << std::setprecision(17) << value;
}

/*
{
  "責務": { "candidate_priority": "pool 内の並べ替え。得点の降順、同点は sample_id の昇順" },
  "引数": { "a": "比較する候補の得点", "b": "比較する候補の得点", "id_a": "a の sample_id", "id_b": "b の sample_id" },
  "戻り値": { "bool": "a を先に並べるなら真" },
  "副作用": "なし"
}
*/
bool higher_priority(double a, double b, const std::string& id_a, const std::string& id_b) {
    if (a != b) {
        return a > b;
    }
    return id_a < id_b;
}

/*
{
  "責務": { "Candidate": "選択の途中で使う候補を保持する。入力の位置・得点・理由・段階・pool の印を持つ" },
  "フィールド": {
    "index": "入力配列での位置",
    "score": "hard example の得点",
    "reasons": "成立した理由",
    "tier": "得点から決めた再評価の段階",
    "order_key": "base pool の並べ替えに使う seed 付きの hash",
    "bucket": "入る pool の名前（hard・recent・rare・base のいずれか）"
  }
}
*/
struct Candidate {
    std::size_t index{0};
    double score{0.0};
    std::vector<HardExampleReason> reasons;
    RelabelBudgetTier tier{RelabelBudgetTier::kNone};
    std::uint64_t order_key{0};
    std::string bucket;
};

}  // namespace

std::string_view hard_example_reason_name(HardExampleReason reason) noexcept {
    switch (reason) {
        case HardExampleReason::kUncertainty:
            return "uncertainty";
        case HardExampleReason::kTeacherDisagreement:
            return "teacher_disagreement";
        case HardExampleReason::kHighRegret:
            return "high_regret";
        case HardExampleReason::kModelSearchMismatch:
            return "model_search_mismatch";
        case HardExampleReason::kValueError:
            return "value_error";
        case HardExampleReason::kRareRoute:
            return "rare_route";
        case HardExampleReason::kRecentFailure:
            return "recent_failure";
    }
    return "unknown";
}

std::string_view relabel_budget_tier_name(RelabelBudgetTier tier) noexcept {
    switch (tier) {
        case RelabelBudgetTier::kNone:
            return "none";
        case RelabelBudgetTier::kMedium:
            return "medium";
        case RelabelBudgetTier::kDeep:
            return "deep";
        case RelabelBudgetTier::kExact:
            return "exact";
    }
    return "unknown";
}

HardExampleScore score_hard_example(
    const HardExampleSignals& signals,
    const HardExampleWeights& weights) {
    check_weights(weights);
    check_signals(signals);

    /*
    {
      "責務": { "Factor": "1つのシグナルの 0〜1 の値・重み・理由の対応を保持する" },
      "フィールド": {
        "reason": "このシグナルが成立した時の理由",
        "value": "0〜1 に丸めた値",
        "weight": "掛ける重み"
      }
    }
    */
    struct Factor {
        HardExampleReason reason;
        double value;
        double weight;
    };
    const std::array<Factor, 7> factors{{
        {HardExampleReason::kUncertainty, clamp_to_unit(signals.uncertainty), weights.uncertainty_weight},
        {HardExampleReason::kTeacherDisagreement, clamp_to_unit(signals.teacher_disagreement),
         weights.teacher_disagreement_weight},
        {HardExampleReason::kHighRegret, clamp_to_unit(signals.regret / weights.regret_scale), weights.regret_weight},
        {HardExampleReason::kModelSearchMismatch, signals.model_search_mismatch ? 1.0 : 0.0,
         weights.model_search_mismatch_weight},
        {HardExampleReason::kValueError, clamp_to_unit(signals.value_error / weights.value_error_scale),
         weights.value_error_weight},
        {HardExampleReason::kRareRoute, signals.rare_route ? 1.0 : 0.0, weights.rare_route_weight},
        {HardExampleReason::kRecentFailure, signals.recent_failure ? 1.0 : 0.0, weights.recent_failure_weight},
    }};

    HardExampleScore result;
    for (const Factor& factor : factors) {
        result.score += factor.value * factor.weight;
        if (factor.value > 0.0 && factor.value >= weights.reason_threshold) {
            result.reasons.push_back(factor.reason);
        }
    }
    return result;
}

RelabelBudgetTier choose_relabel_tier(
    double score,
    bool exact_eligible,
    const HardExampleOptions& options) {
    check_non_negative(score, "score");
    check_non_negative(options.medium_threshold, "medium_threshold");
    check_non_negative(options.deep_threshold, "deep_threshold");
    if (options.deep_threshold < options.medium_threshold) {
        throw std::invalid_argument("deep_threshold は medium_threshold 以上でなければなりません");
    }
    if (score < options.medium_threshold) {
        return RelabelBudgetTier::kNone;
    }
    if (score >= options.deep_threshold) {
        return exact_eligible ? RelabelBudgetTier::kExact : RelabelBudgetTier::kDeep;
    }
    return RelabelBudgetTier::kMedium;
}

double relabel_units_for_tier(
    RelabelBudgetTier tier,
    const HardExampleSignals& signals,
    std::uint64_t exact_nodes_estimate) {
    if (tier == RelabelBudgetTier::kNone) {
        return 0.0;
    }

    RelabelPlanRequest request;
    request.position_id = signals.game_id + "@" + std::to_string(signals.ply);
    request.board_size = signals.board_size;
    request.legal_move_count = signals.legal_move_count;
    request.exact_candidate = tier == RelabelBudgetTier::kExact;
    request.enable_exact = true;
    request.engine_count = tier == RelabelBudgetTier::kDeep ? 2 : 1;
    request.negative_count = 0;
    request.requested_level = tier == RelabelBudgetTier::kExact   ? TeacherQuality::T0Exact
                              : tier == RelabelBudgetTier::kDeep ? TeacherQuality::T2StrongEnsemble
                                                                 : TeacherQuality::T3SingleEngine;
    request.exact_nodes_estimate = exact_nodes_estimate;

    const RelabelPlan plan = plan_relabel_position(request);
    if (plan.status == RelabelPlanStatus::OverBudget) {
        return std::numeric_limits<double>::infinity();
    }
    // 1000 nodes を 1 単位とする。engine の呼び出しと exact の nodes の合計
    return static_cast<double>(plan.estimated_nodes + plan.estimated_exact_nodes) / 1000.0;
}

std::size_t assign_holdout(std::vector<HardExampleEntry>& entries, std::size_t modulus) {
    if (modulus < 2) {
        throw std::invalid_argument("holdout の法は 2 以上でなければなりません");
    }
    std::size_t count = 0;
    for (HardExampleEntry& entry : entries) {
        // game 単位で決めるため、同じ対局の局面は必ず同じ側に入る
        entry.holdout = fnv1a(entry.signals.game_id) % modulus == 0;
        if (entry.holdout) {
            ++count;
        }
    }
    return count;
}

std::vector<HardExampleSelectedItem> select_hard_examples(
    const std::vector<HardExampleEntry>& entries,
    const HardExampleOptions& options) {
    check_options(options);

    // pool ごとに候補を集める。holdout は選ばない
    std::vector<Candidate> hard;
    std::vector<Candidate> recent;
    std::vector<Candidate> rare;
    std::vector<Candidate> base;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const HardExampleEntry& entry = entries[i];
        if (entry.holdout) {
            continue;
        }
        const HardExampleScore scored = score_hard_example(entry.signals, options.weights);
        Candidate candidate;
        candidate.index = i;
        candidate.score = scored.score;
        candidate.reasons = scored.reasons;
        candidate.tier = choose_relabel_tier(scored.score, entry.signals.exact_eligible, options);
        candidate.order_key = seeded_key_hash(options.seed, entry.sample_id);

        // 1つの候補は hard > recent > rare > base の順で1つの pool に入れる
        if (candidate.tier != RelabelBudgetTier::kNone) {
            candidate.bucket = "hard";
            hard.push_back(candidate);
        } else if (entry.signals.recent_failure) {
            candidate.bucket = "recent";
            recent.push_back(candidate);
        } else if (entry.signals.rare_route) {
            candidate.bucket = "rare";
            rare.push_back(candidate);
        } else {
            candidate.bucket = "base";
            base.push_back(candidate);
        }
    }

    // 並べ替え。hard・recent・rare は得点の降順、base は seed の hash の順（一般の局面を偏りなく取る）
    const auto by_score = [&entries](const Candidate& a, const Candidate& b) {
        return higher_priority(a.score, b.score, entries[a.index].sample_id, entries[b.index].sample_id);
    };
    std::sort(hard.begin(), hard.end(), by_score);
    std::sort(recent.begin(), recent.end(), by_score);
    std::sort(rare.begin(), rare.end(), by_score);
    std::sort(base.begin(), base.end(), [&entries](const Candidate& a, const Candidate& b) {
        if (a.order_key != b.order_key) {
            return a.order_key < b.order_key;
        }
        return entries[a.index].sample_id < entries[b.index].sample_id;
    });

    const std::size_t max = options.max_selected;
    const auto quota = [max](double ratio) {
        return static_cast<std::size_t>(std::floor(ratio * static_cast<double>(max)));
    };
    // 端数と残りは base へ回す
    const std::size_t quota_hard = quota(options.recipe.hard_ratio);
    const std::size_t quota_recent = quota(options.recipe.recent_ratio);
    const std::size_t quota_rare = quota(options.recipe.rare_ratio);
    const std::size_t quota_base = max - std::min(max, quota_hard + quota_recent + quota_rare);

    std::map<std::string, std::size_t> taken_per_sample;
    std::vector<HardExampleSelectedItem> selected;

    // 同じ sample_id は上限まで。上限に達した候補は飛ばす
    const auto take = [&](const Candidate& candidate) {
        std::size_t& count = taken_per_sample[entries[candidate.index].sample_id];
        if (count >= options.max_duplicates_per_position || selected.size() >= max) {
            return false;
        }
        ++count;
        HardExampleSelectedItem item;
        item.entry_index = candidate.index;
        item.score = candidate.score;
        item.reasons = candidate.reasons;
        item.bucket = candidate.bucket;
        item.tier = candidate.tier;
        item.relabel_units = relabel_units_for_tier(candidate.tier, entries[candidate.index].signals,
                                                    options.exact_nodes_estimate);
        selected.push_back(item);
        return true;
    };

    // 第1段階: 各 pool の枠を埋める
    const std::array<std::pair<const std::vector<Candidate>*, std::size_t>, 4> pools{{
        {&hard, quota_hard},
        {&recent, quota_recent},
        {&rare, quota_rare},
        {&base, quota_base},
    }};
    for (const auto& [pool, quota_count] : pools) {
        std::size_t taken = 0;
        for (const Candidate& candidate : *pool) {
            if (taken >= quota_count) {
                break;
            }
            if (take(candidate)) {
                ++taken;
            }
        }
    }

    // 第2段階: 空いた枠を hard・recent・rare・base の順で残りの候補から埋める
    for (const auto& [pool, quota_count] : pools) {
        static_cast<void>(quota_count);
        for (const Candidate& candidate : *pool) {
            if (selected.size() >= max) {
                break;
            }
            const bool already = std::any_of(selected.begin(), selected.end(), [&candidate](const HardExampleSelectedItem& item) {
                return item.entry_index == candidate.index;
            });
            if (!already) {
                take(candidate);
            }
        }
    }
    return selected;
}

SliceMeanModel fit_slice_mean_model(
    const std::vector<HardExampleEntry>& entries,
    std::uint64_t generation) {
    SliceMeanModel model;
    model.generation = generation;
    std::map<std::string, std::pair<double, std::size_t>> sums;
    double total = 0.0;
    std::size_t count = 0;
    for (const HardExampleEntry& entry : entries) {
        if (entry.holdout) {
            continue;
        }
        auto& [sum, n] = sums[entry.signals.slice_id];
        sum += entry.label_value;
        ++n;
        total += entry.label_value;
        ++count;
    }
    for (const auto& [slice, pair] : sums) {
        model.mean_by_slice[slice] = pair.first / static_cast<double>(pair.second);
    }
    model.global_mean = count == 0 ? 0.0 : total / static_cast<double>(count);
    return model;
}

double holdout_mean_absolute_error(
    const SliceMeanModel& model,
    const std::vector<HardExampleEntry>& entries) {
    double sum = 0.0;
    std::size_t count = 0;
    for (const HardExampleEntry& entry : entries) {
        if (!entry.holdout) {
            continue;
        }
        const auto found = model.mean_by_slice.find(entry.signals.slice_id);
        const double predicted = found == model.mean_by_slice.end() ? model.global_mean : found->second;
        sum += std::abs(predicted - entry.label_value);
        ++count;
    }
    return count == 0 ? 0.0 : sum / static_cast<double>(count);
}

HardExampleCycleReport run_hard_example_cycle(
    std::vector<HardExampleEntry>& entries,
    SliceMeanModel& champion,
    IHardExampleReevaluator& reevaluator,
    const HardExampleOptions& options) {
    check_options(options);

    HardExampleCycleReport report;
    report.generation = champion.generation + 1;
    report.pool_size = entries.size();

    // 理由別の件数（holdout を除く）。どの理由で掘られているかを残す
    for (const HardExampleEntry& entry : entries) {
        if (entry.holdout) {
            ++report.holdout_size;
            continue;
        }
        const HardExampleScore scored = score_hard_example(entry.signals, options.weights);
        if (!scored.reasons.empty()) {
            ++report.mined_count;
        }
        for (const HardExampleReason reason : scored.reasons) {
            ++report.reason_counts[std::string(hard_example_reason_name(reason))];
        }
    }
    report.holdout_error_before = holdout_mean_absolute_error(champion, entries);

    // 選ぶ→再評価→データ更新。予算に収まる段階だけ再評価する
    std::vector<HardExampleSelectedItem> selected = select_hard_examples(entries, options);
    double used = 0.0;
    for (HardExampleSelectedItem& item : selected) {
        const bool budget_ok = item.tier != RelabelBudgetTier::kNone && std::isfinite(item.relabel_units) &&
                               used + item.relabel_units <= options.relabel_unit_budget;
        if (budget_ok) {
            HardExampleEntry& entry = entries[item.entry_index];
            // holdout は選択で除かれている。念のため再評価の前にも確かめる
            if (entry.holdout) {
                throw std::logic_error("holdout の局面を再評価しようとしました");
            }
            const double value = reevaluator.reevaluate(entry, item.tier);
            if (!std::isfinite(value)) {
                throw std::runtime_error("再評価の値が有限ではありません");
            }
            entry.label_value = value;
            entry.label_generation = report.generation;
            entry.last_tier = item.tier;
            used += item.relabel_units;
            item.relabeled = true;
            ++report.relabeled_count;
        }
    }
    report.selected = std::move(selected);
    report.relabel_units_used = used;

    // 候補の学習（holdout を除く）と gate。champion は誤差が十分に下がった時だけ置き換える
    const SliceMeanModel candidate = fit_slice_mean_model(entries, report.generation);
    report.holdout_error_after = holdout_mean_absolute_error(candidate, entries);
    report.promoted = report.holdout_size > 0 &&
                      (report.holdout_error_before - report.holdout_error_after) > options.gate_min_improvement;
    if (report.promoted) {
        champion = candidate;
    }
    report.champion_generation = champion.generation;
    return report;
}

std::string hard_example_cycle_to_json(const HardExampleCycleReport& report) {
    std::ostringstream out;
    out << "{\"format\":\"" << kHardExampleCycleFormat << "\"";
    out << ",\"generation\":" << report.generation;
    out << ",\"pool_size\":" << report.pool_size;
    out << ",\"holdout_size\":" << report.holdout_size;
    out << ",\"mined_count\":" << report.mined_count;
    out << ",\"reason_counts\":{";
    bool first = true;
    for (const auto& [name, count] : report.reason_counts) {
        out << (first ? "" : ",") << "\"" << name << "\":" << count;
        first = false;
    }
    out << "},\"selected\":[";
    for (std::size_t i = 0; i < report.selected.size(); ++i) {
        const HardExampleSelectedItem& item = report.selected[i];
        out << (i == 0 ? "" : ",");
        out << "{\"entry_index\":" << item.entry_index << ",\"score\":";
        append_number(out, item.score);
        out << ",\"reasons\":[";
        for (std::size_t r = 0; r < item.reasons.size(); ++r) {
            out << (r == 0 ? "" : ",") << "\"" << hard_example_reason_name(item.reasons[r]) << "\"";
        }
        out << "],\"bucket\":\"" << item.bucket << "\",\"tier\":\"" << relabel_budget_tier_name(item.tier)
            << "\",\"relabel_units\":";
        append_number(out, item.relabel_units);
        out << ",\"relabeled\":" << (item.relabeled ? "true" : "false") << "}";
    }
    out << "],\"relabeled_count\":" << report.relabeled_count;
    out << ",\"relabel_units_used\":";
    append_number(out, report.relabel_units_used);
    out << ",\"holdout_error_before\":";
    append_number(out, report.holdout_error_before);
    out << ",\"holdout_error_after\":";
    append_number(out, report.holdout_error_after);
    out << ",\"promoted\":" << (report.promoted ? "true" : "false");
    out << ",\"champion_generation\":" << report.champion_generation << "}";
    return out.str();
}

}  // namespace kadoka::othello
