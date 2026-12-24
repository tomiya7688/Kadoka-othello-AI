#include "kadoka_othello/hard_example_loop.hpp"
#include "test_support.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::othello;

namespace {

// 文字列が含まれるかを判定する
bool contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

// 合成データの1局面を作る。game と ply・slice・不確実性・古い教師の値を指定する
HardExampleEntry entry(const std::string& game, std::size_t ply, const std::string& slice, double uncertainty,
                       double stale_label) {
    HardExampleEntry e;
    e.sample_id = game + "@" + std::to_string(ply);
    e.signals.source_id = "synthetic";
    e.signals.game_id = game;
    e.signals.ply = ply;
    e.signals.slice_id = slice;
    e.signals.uncertainty = uncertainty;
    e.label_value = stale_label;
    return e;
}

// 合成データの真の値。slice で決まる（mid は +0.5、end は -0.5）
double truth_of(const HardExampleEntry& e) {
    return e.signals.slice_id == "8x8/mid" ? 0.5 : -0.5;
}

// 真の値で再評価する決定的な実装。holdout への呼び出しと段階を数える
class TruthReevaluator final : public IHardExampleReevaluator {
public:
    double reevaluate(const HardExampleEntry& e, RelabelBudgetTier tier) override {
        ++calls;
        if (e.holdout) {
            ++holdout_calls;
        }
        last_tier = tier;
        return truth_of(e);
    }

    std::size_t calls{0};
    std::size_t holdout_calls{0};
    RelabelBudgetTier last_tier{RelabelBudgetTier::kNone};
};

// 常に反対符号の値を返す再評価。gate が失敗する状況を作るために使う
class WrongReevaluator final : public IHardExampleReevaluator {
public:
    double reevaluate(const HardExampleEntry& e, RelabelBudgetTier) override {
        return -truth_of(e) * 4.0;
    }
};

// 不確実性の高い局面（4件に1件）が古い誤った教師を持つ合成データを作る。真の値は slice で決まる
std::vector<HardExampleEntry> synthetic_pool() {
    std::vector<HardExampleEntry> entries;
    for (std::size_t i = 0; i < 240; ++i) {
        const std::string game = "g" + std::to_string(i / 3);
        const std::string slice = i % 2 == 0 ? "8x8/mid" : "8x8/end";
        const bool hard = i % 4 == 0;
        HardExampleEntry e = entry(game, i % 3 + 1, slice, hard ? 0.8 : 0.0, 0.0);
        e.label_value = hard ? 0.0 : truth_of(e);
        entries.push_back(e);
    }
    return entries;
}

// 既定の1周の設定（予算は十分、holdout は 5 分の 1）
HardExampleOptions default_options() {
    HardExampleOptions options;
    options.max_selected = 40;
    options.relabel_unit_budget = 1000.0;
    options.seed = 7;
    return options;
}

void test_score_collects_multiple_reasons() {
    HardExampleSignals s;
    s.uncertainty = 0.9;
    s.teacher_disagreement = 0.7;
    s.regret = 2.0;
    s.model_search_mismatch = true;
    s.value_error = 0.1;
    s.rare_route = true;
    const HardExampleScore scored = score_hard_example(s, HardExampleWeights{});
    // 閾値 0.5 以上の理由は、不確実性・不一致・高 regret・探索との不一致・rare route
    KADOKA_REQUIRE(scored.reasons.size() == 5);
    KADOKA_REQUIRE(scored.reasons[0] == HardExampleReason::kUncertainty);
    KADOKA_REQUIRE(scored.reasons[1] == HardExampleReason::kTeacherDisagreement);
    KADOKA_REQUIRE(scored.reasons[2] == HardExampleReason::kHighRegret);
    KADOKA_REQUIRE(scored.reasons[3] == HardExampleReason::kModelSearchMismatch);
    KADOKA_REQUIRE(scored.reasons[4] == HardExampleReason::kRareRoute);
    // 0.9 + 0.7 + 1.0（regret は 1 に丸める）+ 0.5 + 0.1 + 0.25 = 3.45
    KADOKA_REQUIRE(std::abs(scored.score - 3.45) < 1e-12);
}

void test_score_rejects_invalid_values() {
    HardExampleSignals s;
    s.uncertainty = 1.5;
    bool threw = false;
    try {
        static_cast<void>(score_hard_example(s, HardExampleWeights{}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    HardExampleWeights bad;
    bad.reason_threshold = 0.0;
    threw = false;
    try {
        static_cast<void>(score_hard_example(HardExampleSignals{}, bad));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

void test_tier_follows_thresholds_and_exact_eligibility() {
    HardExampleOptions options;
    options.medium_threshold = 0.5;
    options.deep_threshold = 1.2;
    KADOKA_REQUIRE(choose_relabel_tier(0.2, true, options) == RelabelBudgetTier::kNone);
    KADOKA_REQUIRE(choose_relabel_tier(0.8, true, options) == RelabelBudgetTier::kMedium);
    KADOKA_REQUIRE(choose_relabel_tier(1.5, false, options) == RelabelBudgetTier::kDeep);
    KADOKA_REQUIRE(choose_relabel_tier(1.5, true, options) == RelabelBudgetTier::kExact);
}

void test_relabel_units_grow_with_tier() {
    HardExampleSignals s;
    s.game_id = "g0";
    s.ply = 3;
    s.legal_move_count = 8;
    KADOKA_REQUIRE(relabel_units_for_tier(RelabelBudgetTier::kNone, s, 4000) == 0.0);
    const double medium = relabel_units_for_tier(RelabelBudgetTier::kMedium, s, 4000);
    const double deep = relabel_units_for_tier(RelabelBudgetTier::kDeep, s, 4000);
    KADOKA_REQUIRE(std::isfinite(medium) && medium > 0.0);
    // 強い ensemble（engine 2）は単一 engine より高い予算を要する
    KADOKA_REQUIRE(deep > medium);
}

void test_holdout_is_by_game_and_deterministic() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    const std::size_t count = assign_holdout(entries, 5);
    KADOKA_REQUIRE(count > 0 && count < entries.size());
    // 同じ game は必ず同じ側に入る
    for (std::size_t i = 0; i < entries.size(); ++i) {
        for (std::size_t j = 0; j < entries.size(); ++j) {
            if (entries[i].signals.game_id == entries[j].signals.game_id) {
                KADOKA_REQUIRE(entries[i].holdout == entries[j].holdout);
            }
        }
    }
    bool threw = false;
    try {
        static_cast<void>(assign_holdout(entries, 1));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

void test_select_excludes_holdout_and_caps_duplicates() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    // 同じ sample_id を5件入れる（重複の上限の確認用）
    for (std::size_t k = 0; k < 5; ++k) {
        HardExampleEntry dup = entry("dup", 1, "8x8/mid", 0.95, 0.0);
        entries.push_back(dup);
    }
    assign_holdout(entries, 5);
    const std::vector<HardExampleSelectedItem> selected = select_hard_examples(entries, default_options());
    std::size_t dup_count = 0;
    for (const HardExampleSelectedItem& item : selected) {
        KADOKA_REQUIRE(!entries[item.entry_index].holdout);
        if (entries[item.entry_index].sample_id == "dup@1") {
            ++dup_count;
        }
    }
    KADOKA_REQUIRE(dup_count <= 1);
}

void test_recipe_mixes_pools_by_ratio() {
    std::vector<HardExampleEntry> entries;
    for (std::size_t i = 0; i < 100; ++i) {
        entries.push_back(entry("h" + std::to_string(i), 1, "8x8/mid", 0.9, 0.0));  // hard pool
        entries.push_back(entry("b" + std::to_string(i), 1, "8x8/end", 0.0, 0.0));  // base pool
    }
    for (std::size_t i = 0; i < 20; ++i) {
        HardExampleEntry r = entry("r" + std::to_string(i), 1, "8x8/end", 0.0, 0.0);
        r.signals.rare_route = true;
        entries.push_back(r);
        HardExampleEntry c = entry("c" + std::to_string(i), 1, "8x8/end", 0.0, 0.0);
        c.signals.recent_failure = true;
        entries.push_back(c);
    }
    HardExampleOptions options = default_options();
    options.max_selected = 20;
    const std::vector<HardExampleSelectedItem> selected = select_hard_examples(entries, options);
    KADOKA_REQUIRE(selected.size() == 20);
    std::size_t hard = 0;
    std::size_t recent = 0;
    std::size_t rare = 0;
    std::size_t base = 0;
    for (const HardExampleSelectedItem& item : selected) {
        if (item.bucket == "hard") {
            ++hard;
        } else if (item.bucket == "recent") {
            ++recent;
        } else if (item.bucket == "rare") {
            ++rare;
        } else {
            ++base;
        }
    }
    // 既定の比率（hard 0.3・recent 0.1・rare 0.1・base の残り）で 20 件 → 6・2・2・10
    KADOKA_REQUIRE(hard == 6);
    KADOKA_REQUIRE(recent == 2);
    KADOKA_REQUIRE(rare == 2);
    KADOKA_REQUIRE(base == 10);

    // 同じ seed なら同じ選択
    const std::vector<HardExampleSelectedItem> again = select_hard_examples(entries, options);
    KADOKA_REQUIRE(again.size() == selected.size());
    for (std::size_t i = 0; i < selected.size(); ++i) {
        KADOKA_REQUIRE(again[i].entry_index == selected[i].entry_index);
    }
}

void test_invalid_recipe_is_rejected() {
    HardExampleOptions options = default_options();
    options.recipe.base_ratio = 0.9;  // 合計が 1 にならない
    bool threw = false;
    try {
        static_cast<void>(select_hard_examples(synthetic_pool(), options));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

void test_cycle_end_to_end_promotes_when_holdout_improves() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    assign_holdout(entries, 5);
    // 出発点の champion は古い（誤った）教師で学習したもの
    SliceMeanModel champion = fit_slice_mean_model(entries, 0);
    const std::vector<double> holdout_before = [&entries] {
        std::vector<double> labels;
        for (const HardExampleEntry& e : entries) {
            if (e.holdout) {
                labels.push_back(e.label_value);
            }
        }
        return labels;
    }();

    TruthReevaluator reevaluator;
    const HardExampleCycleReport report = run_hard_example_cycle(entries, champion, reevaluator, default_options());

    KADOKA_REQUIRE(report.generation == 1);
    KADOKA_REQUIRE(report.relabeled_count > 0);
    KADOKA_REQUIRE(reevaluator.calls == report.relabeled_count);
    // holdout は再評価されず、教師の値も変わらない
    KADOKA_REQUIRE(reevaluator.holdout_calls == 0);
    std::size_t k = 0;
    for (const HardExampleEntry& e : entries) {
        if (e.holdout) {
            KADOKA_REQUIRE(e.label_value == holdout_before[k]);
            ++k;
        }
    }
    // 候補の holdout 誤差が champion より下がったので昇格する
    KADOKA_REQUIRE(report.holdout_error_after < report.holdout_error_before);
    KADOKA_REQUIRE(report.promoted);
    KADOKA_REQUIRE(report.champion_generation == 1);
    KADOKA_REQUIRE(champion.generation == 1);
    KADOKA_REQUIRE(report.reason_counts.count("uncertainty") == 1);

    const std::string json = hard_example_cycle_to_json(report);
    KADOKA_REQUIRE(contains(json, kHardExampleCycleFormat));
    KADOKA_REQUIRE(contains(json, "\"promoted\":true"));
    KADOKA_REQUIRE(contains(json, "\"champion_generation\":1"));
}

void test_gate_failure_keeps_champion_unchanged() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    assign_holdout(entries, 5);
    // 出発点の champion は真の値で学習した良いもの
    for (HardExampleEntry& e : entries) {
        e.label_value = truth_of(e);
    }
    SliceMeanModel champion = fit_slice_mean_model(entries, 0);
    const SliceMeanModel before = champion;

    // 悪い再評価で教師を壊すと、候補は champion より悪くなる
    WrongReevaluator wrong;
    const HardExampleCycleReport report = run_hard_example_cycle(entries, champion, wrong, default_options());

    KADOKA_REQUIRE(report.holdout_error_after > report.holdout_error_before);
    KADOKA_REQUIRE(!report.promoted);
    KADOKA_REQUIRE(champion.generation == before.generation);
    KADOKA_REQUIRE(report.champion_generation == 0);
    KADOKA_REQUIRE(champion.mean_by_slice == before.mean_by_slice);
}

void test_zero_budget_relabels_nothing() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    assign_holdout(entries, 5);
    SliceMeanModel champion = fit_slice_mean_model(entries, 0);
    TruthReevaluator reevaluator;
    HardExampleOptions options = default_options();
    options.relabel_unit_budget = 0.0;
    const HardExampleCycleReport report = run_hard_example_cycle(entries, champion, reevaluator, options);
    KADOKA_REQUIRE(report.relabeled_count == 0);
    KADOKA_REQUIRE(reevaluator.calls == 0);
    KADOKA_REQUIRE(report.relabel_units_used == 0.0);
}

void test_multi_generation_tracking() {
    std::vector<HardExampleEntry> entries = synthetic_pool();
    assign_holdout(entries, 5);
    SliceMeanModel champion = fit_slice_mean_model(entries, 0);
    TruthReevaluator reevaluator;
    const HardExampleCycleReport first = run_hard_example_cycle(entries, champion, reevaluator, default_options());
    const HardExampleCycleReport second = run_hard_example_cycle(entries, champion, reevaluator, default_options());
    KADOKA_REQUIRE(first.generation == 1);
    KADOKA_REQUIRE(second.generation == 2);
    // 2周目は同じ教師へ戻すだけなので、昇格の条件（改善）を満たさず champion は 1 のまま
    KADOKA_REQUIRE(!second.promoted);
    KADOKA_REQUIRE(second.champion_generation == 1);
}

}  // namespace

int main() {
    test_score_collects_multiple_reasons();
    test_score_rejects_invalid_values();
    test_tier_follows_thresholds_and_exact_eligibility();
    test_relabel_units_grow_with_tier();
    test_holdout_is_by_game_and_deterministic();
    test_select_excludes_holdout_and_caps_duplicates();
    test_recipe_mixes_pools_by_ratio();
    test_invalid_recipe_is_rejected();
    test_cycle_end_to_end_promotes_when_holdout_improves();
    test_gate_failure_keeps_champion_unchanged();
    test_zero_budget_relabels_nothing();
    test_multi_generation_tracking();
    return 0;
}
