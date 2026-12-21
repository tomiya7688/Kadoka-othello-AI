#include "kadoka_othello/fallback_recipe.hpp"

#include <exception>
#include <iostream>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "test_support.hpp"

using namespace kadoka::othello::fallback_recipe;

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

// 盤面サイズの代わりに使う、グループごとのサンプルを作る。route は g の番号で決める
std::vector<FallbackSample> make_samples(int groups, int per_group) {
    std::vector<FallbackSample> out;
    for (int g = 0; g < groups; ++g) {
        for (int i = 0; i < per_group; ++i) {
            FallbackSample s;
            s.sample_id = "s" + std::to_string(g) + "_" + std::to_string(i);
            s.frontier_group_id = "group" + std::to_string(g);
            s.group = i == 0 ? TrainingGroup::FrontierDistance0
                             : (i == 1 ? TrainingGroup::GlobalAnchor : TrainingGroup::PostExit);
            s.board_key = "board" + std::to_string(g) + "_" + std::to_string(i);
            s.value_label = 0.1 * i;
            s.sample_weight = 1.0;
            s.route_id = g % 4 == 0 ? "route_hold" : "route_" + std::to_string(g % 3);
            s.dataset_id = "dataset_a";
            out.push_back(s);
        }
    }
    return out;
}

// 既定の Recipe。anchor の下限は 0（分割の leakage を見る時に使う）
FallbackRecipe recipe() {
    FallbackRecipe r;
    r.recipe_id = "fallback_r1";
    r.version = "1";
    r.book_checksum = "sha256:book";
    r.validation_percent = 30;
    r.split_seed = 11;
    r.global_anchor_min_ratio = 0.0;
    return r;
}

// 同じ frontier グループが train と validation の両方に入らない（leakage が無い）
void test_groups_never_leak_across_splits() {
    const auto samples = make_samples(20, 3);
    FallbackRecipe r = recipe();
    r.holdout_routes.clear();
    const FallbackSplit split = split_fallback_samples(samples, r);
    std::map<std::string, int> side;  // 1: train, 2: validation
    for (const auto& s : split.train) side[s.frontier_group_id] |= 1;
    for (const auto& s : split.validation) side[s.frontier_group_id] |= 2;
    for (const auto& [group, bits] : side) {
        KADOKA_REQUIRE(bits != 3);
    }
    KADOKA_REQUIRE(split.train.size() + split.validation.size() == samples.size());
}

// 分割は入力の順序に依らない（同じ seed なら同じグループが同じ側に入る）
void test_split_is_order_independent() {
    auto samples = make_samples(12, 3);
    const FallbackSplit a = split_fallback_samples(samples, recipe());
    std::vector<FallbackSample> reversed(samples.rbegin(), samples.rend());
    const FallbackSplit b = split_fallback_samples(reversed, recipe());
    std::set<std::string> va, vb;
    for (const auto& s : a.validation) va.insert(s.sample_id);
    for (const auto& s : b.validation) vb.insert(s.sample_id);
    KADOKA_REQUIRE(va == vb);
}

// holdout route のサンプルは route_holdout に入り、train・validation には入らない
void test_route_holdout_is_separated() {
    const auto samples = make_samples(16, 3);
    FallbackRecipe r = recipe();
    r.holdout_routes = {"route_hold"};
    const FallbackSplit split = split_fallback_samples(samples, r);
    KADOKA_REQUIRE(!split.route_holdout.empty());
    std::set<std::string> held_groups;
    for (const auto& s : split.route_holdout) held_groups.insert(s.frontier_group_id);
    for (const auto& s : split.train) KADOKA_REQUIRE(held_groups.count(s.frontier_group_id) == 0);
    for (const auto& s : split.validation) KADOKA_REQUIRE(held_groups.count(s.frontier_group_id) == 0);
}

// global_anchor の割合が下限に届かないと例外にする（0 固定にしない）
void test_anchor_ratio_floor_is_enforced() {
    const auto samples = make_samples(10, 3);
    FallbackRecipe r = recipe();
    r.global_anchor_min_ratio = 0.99;
    expect_throw<std::invalid_argument>([&] { (void)split_fallback_samples(samples, r); });
    r.global_anchor_min_ratio = 0.05;
    const FallbackSplit split = split_fallback_samples(samples, r);
    KADOKA_REQUIRE(split.anchor_ratio >= 0.05);
}

// 重複した sample_id・非有限の value・0 以下の重みは拒否する
void test_invalid_samples_are_rejected() {
    auto samples = make_samples(2, 2);
    samples[1].sample_id = samples[0].sample_id;
    expect_throw<std::invalid_argument>([&] { validate_samples(samples); });
    samples = make_samples(2, 2);
    samples[0].sample_weight = 0.0;
    expect_throw<std::invalid_argument>([&] { validate_samples(samples); });
    samples = make_samples(2, 2);
    samples[0].value_label = std::numeric_limits<double>::infinity();
    expect_throw<std::invalid_argument>([&] { validate_samples(samples); });
}

// route や履歴を model の入力にすると拒否する。盤面だけなら通す
void test_route_is_not_a_model_input() {
    validate_model_input_spec({"board", "side_to_move"});
    expect_throw<std::invalid_argument>([&] { validate_model_input_spec({"board", "route_id"}); });
    expect_throw<std::invalid_argument>([&] { validate_model_input_spec({"move_history"}); });
}

// metadata は Recipe の内容で決まり、同じなら同じ hash、違えば違う hash になる
void test_metadata_hash_follows_recipe() {
    const FallbackRecipe r = recipe();
    const auto m1 = make_model_metadata(r, {"dataset_a"}, "code-1", 5);
    const auto m2 = make_model_metadata(r, {"dataset_a"}, "code-1", 5);
    KADOKA_REQUIRE(m1.training_config_hash == m2.training_config_hash);
    KADOKA_REQUIRE(m1.training_config_hash.rfind("sha256:", 0) == 0);
    FallbackRecipe other = r;
    other.split_seed = 12;
    const auto m3 = make_model_metadata(other, {"dataset_a"}, "code-1", 5);
    KADOKA_REQUIRE(m1.training_config_hash != m3.training_config_hash);
    KADOKA_REQUIRE(m1.book_checksum == "sha256:book");
}

// model は book の checksum と一致する時だけ対応する（不一致・空は拒否）
void test_model_is_tied_to_book_checksum() {
    const auto m = make_model_metadata(recipe(), {"dataset_a"}, "code-1", 5);
    KADOKA_REQUIRE(is_compatible_with_book(m, "sha256:book"));
    KADOKA_REQUIRE(!is_compatible_with_book(m, "sha256:other"));
    KADOKA_REQUIRE(!is_compatible_with_book(m, ""));
}

// frontier の改善と global の退行を同じ報告に出し、退行の上限を超えたら印を付ける
void test_run_report_shows_frontier_and_global_together() {
    const RunDeltaReport ok = report_run_delta(0.50, 0.70, 0.80, 0.79, 0.02);
    KADOKA_REQUIRE(ok.frontier_delta > 0.19 && ok.frontier_delta < 0.21);
    KADOKA_REQUIRE(!ok.global_regressed);
    const RunDeltaReport bad = report_run_delta(0.50, 0.70, 0.80, 0.70, 0.02);
    KADOKA_REQUIRE(bad.global_regressed);
    expect_throw<std::invalid_argument>([&] { (void)report_run_delta(0.0, 0.0, 0.0, 0.0, -1.0); });
}

}  // namespace

int main() {
    try {
        test_groups_never_leak_across_splits();
        test_split_is_order_independent();
        test_route_holdout_is_separated();
        test_anchor_ratio_floor_is_enforced();
        test_invalid_samples_are_rejected();
        test_route_is_not_a_model_input();
        test_metadata_hash_follows_recipe();
        test_model_is_tied_to_book_checksum();
        test_run_report_shows_frontier_and_global_together();
    } catch (const std::exception& ex) {
        std::cerr << "fallback_recipe_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "fallback_recipe_tests passed\n";
    return 0;
}
