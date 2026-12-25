#include "kadoka_othello/frontier_sampler.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::frontier_sampler;
namespace fr = kadoka::othello::fallback_recipe;

namespace {

// 関数が指定の例外を投げることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

// 合成の観測を 1 件作る。局面キーは key、route は route で決める
FrontierObservation make_obs(const std::string& key, const std::string& route, std::uint64_t count) {
    FrontierObservation o;
    o.frontier_group_id = "group_" + key;
    o.canonical_key = key;
    o.route_id = route;
    o.dataset_id = "synthetic_a";
    o.group = fr::TrainingGroup::FrontierDistance0;
    o.first_exit = true;
    o.plies_after_exit = 0;
    o.encounter_count = count;
    o.value_label = 0.25;
    o.teacher_provenance = "synthetic";
    return o;
}

// 既定の Recipe。anchor は 0、重みは頻度だけを使う
FrontierRecipe base_recipe(std::uint64_t budget) {
    FrontierRecipe r;
    r.recipe_id = "frontier_r1";
    r.version = "1";
    r.book_checksum = "sha256:book";
    r.sample_budget = budget;
    r.anchor_percent = 0.0;
    r.weight_frequency = 1.0;
    r.weight_uncertainty = 0.0;
    r.weight_disagreement = 0.0;
    r.weight_post_exit_loss = 0.0;
    r.weight_novelty = 0.0;
    return r;
}

// 派生 Dataset の名前は固定の文字列になる
void test_dataset_names_are_fixed() {
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::BookFrontierFirstExit) == "book_frontier_first_exit");
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::BookFrontierNear12Ply) == "book_frontier_near_1_2ply");
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::BookFrontierHighFrequency) == "book_frontier_high_frequency");
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::BookFrontierUncertain) == "book_frontier_uncertain");
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::BookOnRouteAudit) == "book_on_route_audit");
    KADOKA_REQUIRE(derived_dataset_name(DerivedDatasetKind::GlobalFallbackAnchor) == "global_fallback_anchor");
}

// Book frontier だけを派生 Dataset にする。anchor と audit は frontier の観測に混ざらない
void test_derived_datasets_take_only_their_kind() {
    std::vector<FrontierObservation> all;
    FrontierObservation exit = make_obs("e", "cow", 2);
    FrontierObservation near = make_obs("n", "cow", 1);
    near.first_exit = false;
    near.plies_after_exit = 2;
    FrontierObservation far = make_obs("f", "cow", 1);
    far.first_exit = false;
    far.plies_after_exit = 5;
    FrontierObservation on_book = make_obs("b", "cow", 1);
    on_book.first_exit = false;
    on_book.on_book = true;
    FrontierObservation anchor = make_obs("a", "rabbit", 1);
    anchor.first_exit = false;
    anchor.group = fr::TrainingGroup::GlobalAnchor;
    all = {exit, near, far, on_book, anchor};

    FrontierRecipe r = base_recipe(10);
    const auto first = derive_dataset(all, DerivedDatasetKind::BookFrontierFirstExit, r);
    KADOKA_REQUIRE(first.observations.size() == 1);
    KADOKA_REQUIRE(first.observations[0].canonical_key == "e");
    KADOKA_REQUIRE(first.observations[0].group == fr::TrainingGroup::FrontierDistance0);

    const auto near_set = derive_dataset(all, DerivedDatasetKind::BookFrontierNear12Ply, r);
    KADOKA_REQUIRE(near_set.observations.size() == 1);
    KADOKA_REQUIRE(near_set.observations[0].canonical_key == "n");
    KADOKA_REQUIRE(near_set.observations[0].group == fr::TrainingGroup::PostExit);

    const auto anchors = derive_dataset(all, DerivedDatasetKind::GlobalFallbackAnchor, r);
    KADOKA_REQUIRE(anchors.observations.size() == 1);
    KADOKA_REQUIRE(anchors.observations[0].canonical_key == "a");

    // 監査用は学習の group を変えない
    const auto audit = derive_dataset(all, DerivedDatasetKind::BookOnRouteAudit, r);
    KADOKA_REQUIRE(audit.observations.size() == 1);
    KADOKA_REQUIRE(audit.observations[0].canonical_key == "b");
    KADOKA_REQUIRE(audit.observations[0].group == fr::TrainingGroup::FrontierDistance0);
}

// 頻出と不確実の派生は、閾値で入る観測が決まる
void test_high_frequency_and_uncertain_thresholds() {
    FrontierRecipe r = base_recipe(10);
    r.high_frequency_min_count = 3;
    r.uncertain_threshold = 0.5;
    FrontierObservation rare = make_obs("rare", "cow", 1);
    FrontierObservation common = make_obs("common", "cow", 3);
    FrontierObservation doubtful = make_obs("doubtful", "cow", 1);
    doubtful.uncertainty = 0.2;
    doubtful.disagreement = 0.6;
    const std::vector<FrontierObservation> all = {rare, common, doubtful};

    const auto high = derive_dataset(all, DerivedDatasetKind::BookFrontierHighFrequency, r);
    KADOKA_REQUIRE(high.observations.size() == 1);
    KADOKA_REQUIRE(high.observations[0].canonical_key == "common");

    const auto uncertain = derive_dataset(all, DerivedDatasetKind::BookFrontierUncertain, r);
    KADOKA_REQUIRE(uncertain.observations.size() == 1);
    KADOKA_REQUIRE(uncertain.observations[0].canonical_key == "doubtful");
    KADOKA_REQUIRE(uncertain.observations[0].group == fr::TrainingGroup::HardCase);
}

// Recipe の重みを変えると、同じ観測でも選ばれる順番が変わる
void test_weights_change_the_priority_order() {
    FrontierObservation frequent = make_obs("freq", "cow", 50);
    frequent.uncertainty = 0.0;
    FrontierObservation uncertain = make_obs("unc", "cow", 1);
    uncertain.uncertainty = 1.0;
    uncertain.disagreement = 1.0;
    const std::vector<FrontierObservation> all = {frequent, uncertain};

    FrontierRecipe by_frequency = base_recipe(1);
    by_frequency.weight_uncertainty = 0.0;
    by_frequency.weight_disagreement = 0.0;
    const auto s1 = select_frontier_samples(all, by_frequency);
    KADOKA_REQUIRE(s1.samples.size() == 1);
    KADOKA_REQUIRE(s1.samples[0].sample_id == "freq");

    FrontierRecipe by_uncertainty = base_recipe(1);
    by_uncertainty.weight_frequency = 0.0;
    by_uncertainty.weight_uncertainty = 5.0;
    by_uncertainty.weight_disagreement = 5.0;
    const auto s2 = select_frontier_samples(all, by_uncertainty);
    KADOKA_REQUIRE(s2.samples.size() == 1);
    KADOKA_REQUIRE(s2.samples[0].sample_id == "unc");
}

// route の最小の割合が、優先度の低い route にも枠を残す
void test_route_quota_keeps_minority_route() {
    std::vector<FrontierObservation> all;
    for (int i = 0; i < 6; ++i) {
        all.push_back(make_obs("cow" + std::to_string(i), "cow", 100 - static_cast<std::uint64_t>(i)));
    }
    all.push_back(make_obs("rabbit_low", "rabbit", 1));

    // quota が無ければ、頻度の高い牛だけで埋まる
    FrontierRecipe no_quota = base_recipe(4);
    const auto plain = select_frontier_samples(all, no_quota);
    KADOKA_REQUIRE(plain.route_counts.count("rabbit") == 0);

    FrontierRecipe quota = base_recipe(4);
    quota.route_quota_percent["rabbit"] = 25.0;
    const auto selection = select_frontier_samples(all, quota);
    KADOKA_REQUIRE(selection.samples.size() == 4);
    KADOKA_REQUIRE(selection.route_counts.at("rabbit") == 1);
    KADOKA_REQUIRE(selection.route_counts.at("cow") == 3);
    KADOKA_REQUIRE(selection.frontier_shortfall == 0);
}

// anchor の下限が守られ、候補が足りなければ例外になる
void test_anchor_floor_is_enforced() {
    std::vector<FrontierObservation> all;
    for (int i = 0; i < 6; ++i) all.push_back(make_obs("f" + std::to_string(i), "cow", 5));
    for (int i = 0; i < 3; ++i) {
        FrontierObservation a = make_obs("a" + std::to_string(i), "rabbit", 1);
        a.group = fr::TrainingGroup::GlobalAnchor;
        all.push_back(a);
    }

    FrontierRecipe r = base_recipe(8);
    r.anchor_percent = 25.0;  // 8 件の 25% は 2 件
    const auto selection = select_frontier_samples(all, r);
    KADOKA_REQUIRE(selection.anchor_count == 2);
    std::size_t anchors = 0;
    for (const auto& s : selection.samples) {
        if (s.group == fr::TrainingGroup::GlobalAnchor) ++anchors;
    }
    KADOKA_REQUIRE(anchors == 2);
    KADOKA_REQUIRE(selection.samples.size() == 8);

    // anchor の候補が無い時は、下限を満たせないので例外にする（黙って 0 にしない）
    std::vector<FrontierObservation> no_anchor(all.begin(), all.begin() + 6);
    expect_throw<std::invalid_argument>([&] { (void)select_frontier_samples(no_anchor, r); });
}

// 候補が足りない時は frontier_shortfall に数える
void test_shortfall_is_reported() {
    const std::vector<FrontierObservation> all = {make_obs("only", "cow", 2)};
    const auto selection = select_frontier_samples(all, base_recipe(3));
    KADOKA_REQUIRE(selection.samples.size() == 1);
    KADOKA_REQUIRE(selection.frontier_shortfall == 2);
}

// 同じ正準局面は route が違っても 1 件にする（対称形の重複を入れない）
void test_duplicate_canonical_keys_are_removed() {
    FrontierObservation a = make_obs("same", "cow", 10);
    FrontierObservation b = make_obs("same", "rabbit", 1);
    FrontierObservation c = make_obs("other", "cow", 1);
    const auto selection = select_frontier_samples({a, b, c}, base_recipe(5));
    KADOKA_REQUIRE(selection.samples.size() == 2);
    std::size_t same = 0;
    for (const auto& s : selection.samples) {
        if (s.board_key == "same") ++same;
    }
    KADOKA_REQUIRE(same == 1);
}

// 入力の順序を変えても、選ばれたサンプルは同じになる
void test_selection_is_order_independent() {
    std::vector<FrontierObservation> all;
    for (int i = 0; i < 9; ++i) {
        FrontierObservation o = make_obs("k" + std::to_string(i), i % 2 == 0 ? "cow" : "rabbit",
                                         static_cast<std::uint64_t>(1 + i % 3));
        o.uncertainty = 0.1 * (i % 4);
        all.push_back(o);
    }
    FrontierRecipe r = base_recipe(5);
    r.weight_uncertainty = 1.0;
    r.route_quota_percent["rabbit"] = 40.0;
    const auto forward = select_frontier_samples(all, r);
    std::reverse(all.begin(), all.end());
    const auto backward = select_frontier_samples(all, r);
    KADOKA_REQUIRE(forward.samples.size() == backward.samples.size());
    for (std::size_t i = 0; i < forward.samples.size(); ++i) {
        KADOKA_REQUIRE(forward.samples[i].sample_id == backward.samples[i].sample_id);
    }
}

// 不正な入力と Recipe は例外にする
void test_invalid_inputs_are_rejected() {
    FrontierRecipe bad_budget = base_recipe(0);
    expect_throw<std::invalid_argument>([&] { (void)select_frontier_samples({}, bad_budget); });

    FrontierRecipe over = base_recipe(2);
    over.route_quota_percent["a"] = 60.0;
    over.route_quota_percent["b"] = 60.0;
    expect_throw<std::invalid_argument>([&] { (void)select_frontier_samples({}, over); });

    FrontierObservation negative_loss = make_obs("x", "cow", 1);
    negative_loss.post_exit_loss = -1.0;
    expect_throw<std::invalid_argument>([&] { (void)frontier_priority(negative_loss, base_recipe(1)); });

    FrontierObservation no_route = make_obs("y", "", 1);
    expect_throw<std::invalid_argument>([&] { (void)frontier_priority(no_route, base_recipe(1)); });
}

// Book の対局記録から、局面と route の組ごとの最初の離脱の観測を作る
void test_observations_from_book_sessions_count_per_route() {
    auto session = [](const std::string& route, const std::string& position) {
        custom_book::BookSessionState s;
        s.route_id = route;
        s.first_offbook_position = position;
        s.in_book = position.empty();
        return s;
    };
    const std::vector<custom_book::BookSessionState> sessions = {
        session("cow", "pos_a"), session("cow", "pos_a"), session("rabbit", "pos_a"),
        session("cow", ""),  // Book の中のまま終わった対局は数えない
    };
    const auto obs = observations_from_book_sessions(sessions, "book_run_1");
    KADOKA_REQUIRE(obs.size() == 2);
    std::map<std::string, std::uint64_t> counts;
    for (const auto& o : obs) {
        KADOKA_REQUIRE(o.first_exit);
        KADOKA_REQUIRE(o.dataset_id == "book_run_1");
        counts[o.route_id] = o.encounter_count;
    }
    KADOKA_REQUIRE(counts.at("cow") == 2);
    KADOKA_REQUIRE(counts.at("rabbit") == 1);
    expect_throw<std::invalid_argument>([&] { (void)observations_from_book_sessions(sessions, ""); });
}

// 分割と benchmark の跨がりを検出し、無ければ clean になる
void test_overlap_audit_finds_shared_groups_and_keys() {
    fr::FallbackSample train;
    train.sample_id = "t";
    train.frontier_group_id = "g1";
    train.board_key = "k1";
    train.route_id = "cow";
    fr::FallbackSample val = train;
    val.sample_id = "v";
    val.frontier_group_id = "g2";
    val.board_key = "k2";
    fr::FallbackSample bench = train;
    bench.sample_id = "b";
    bench.frontier_group_id = "g3";
    bench.board_key = "k3";

    fr::FallbackSplit split;
    split.train = {train};
    split.validation = {val};
    const auto clean = audit_split_overlap(split, {bench});
    KADOKA_REQUIRE(clean.clean());

    // benchmark が train と同じ局面キーを持つ時は跨がりとして報告する
    fr::FallbackSample leaked = bench;
    leaked.board_key = "k1";
    const auto dirty = audit_split_overlap(split, {leaked});
    KADOKA_REQUIRE(!dirty.clean());
    KADOKA_REQUIRE(dirty.shared_keys.size() == 1 && dirty.shared_keys[0] == "k1");
    KADOKA_REQUIRE(dirty.shared_groups.empty());
}

// metadata は元 Dataset の版と Recipe の hash を残し、重みが変わると hash も変わる
void test_metadata_keeps_dataset_versions_and_recipe_hash() {
    FrontierRecipe r = base_recipe(10);
    const auto m1 = make_frontier_model_metadata(r, {"book_frontier_first_exit@v3"}, "code_a", 7);
    KADOKA_REQUIRE(m1.base.book_checksum == "sha256:book");
    KADOKA_REQUIRE(m1.base.recipe_id == "frontier_r1");
    KADOKA_REQUIRE(m1.base.recipe_version == "1");
    KADOKA_REQUIRE(m1.source_dataset_versions.size() == 1);
    KADOKA_REQUIRE(m1.source_dataset_versions[0] == "book_frontier_first_exit@v3");
    KADOKA_REQUIRE(m1.frontier_recipe_hash.rfind("sha256:", 0) == 0);

    FrontierRecipe changed = r;
    changed.weight_uncertainty = 2.0;
    const auto m2 = make_frontier_model_metadata(changed, {"book_frontier_first_exit@v3"}, "code_a", 7);
    KADOKA_REQUIRE(m2.frontier_recipe_hash != m1.frontier_recipe_hash);

    FrontierRecipe no_book = r;
    no_book.book_checksum.clear();
    expect_throw<std::invalid_argument>([&] {
        (void)make_frontier_model_metadata(no_book, {"x"}, "code_a", 7);
    });
}

}  // namespace

int main() {
    try {
        test_dataset_names_are_fixed();
        test_derived_datasets_take_only_their_kind();
        test_high_frequency_and_uncertain_thresholds();
        test_weights_change_the_priority_order();
        test_route_quota_keeps_minority_route();
        test_anchor_floor_is_enforced();
        test_shortfall_is_reported();
        test_duplicate_canonical_keys_are_removed();
        test_selection_is_order_independent();
        test_invalid_inputs_are_rejected();
        test_observations_from_book_sessions_count_per_route();
        test_overlap_audit_finds_shared_groups_and_keys();
        test_metadata_keeps_dataset_versions_and_recipe_hash();
    } catch (const std::exception& ex) {
        std::cerr << "frontier_sampler_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "frontier_sampler_tests passed\n";
    return 0;
}
