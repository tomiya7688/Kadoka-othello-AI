#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_core.hpp"
#include "kadoka_othello/feature_ablation.hpp"
#include "kadoka_othello/types.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::ablation;
using namespace kadoka::othello::evalcore;

namespace {

/*
{
  "責務": { "require": "条件が偽なら例外にする（テストの検査）" },
  "引数": { "condition": "満たすべき条件", "message": "失敗時の説明" },
  "副作用": "条件が偽なら例外を投げる"
}
*/
void require(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_invalid": "与えた処理が std::invalid_argument を投げることを確かめる" },
  "引数": { "action": "確かめる処理" },
  "副作用": "例外が投げられなければ検査の失敗として例外を投げる"
}
*/
void expect_invalid(const std::function<void()>& action, const std::string& message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message + "（例外が投げられなかった）");
}

/*
{
  "責務": { "constant_value": "常に同じ値を返す合成 feature の値（寄与の既知値を確かめるため）" },
  "引数": { "context": "評価の文脈（使わない）" },
  "戻り値": { "FeatureValue": "raw=0.5、normalized=0.5" },
  "副作用": "なし"
}
*/
FeatureValue constant_value(const EvaluationContext&) {
    return FeatureValue{0.5, 0.5};
}

/*
{
  "責務": { "make_constant_config": "6x6 の 1 profile と、weight を指定した constant feature 1 つの設定を作る（合成テスト用）" },
  "引数": { "weight": "constant の weight（全 knot で同じ値）" },
  "戻り値": { "EvaluatorConfig": "設定" },
  "副作用": "なし"
}
*/
EvaluatorConfig make_constant_config(double weight) {
    EvaluatorConfig config;
    config.evaluator_id = "synthetic_constant";
    config.features = {FeatureSetting{"constant", 1, true}};
    BoardProfile profile;
    profile.board_size = 6;
    PhaseKnot start;
    start.position = 0.0;
    start.weights = {{"constant", weight}};
    PhaseKnot end;
    end.position = 36.0;
    end.weights = {{"constant", weight}};
    profile.knots = {start, end};
    config.profiles = {profile};
    return config;
}

/*
{
  "責務": { "small_options": "テスト用の小さい条件（盤面 6・8・10、各 2 対局、各 3 局面）を作る" },
  "戻り値": { "AblationOptions": "条件" },
  "副作用": "なし"
}
*/
AblationOptions small_options() {
    AblationOptions options;
    options.games_per_size = 2;
    options.samples_per_game = 3;
    return options;
}

void test_baseline_config_and_variant_set() {
    const EvaluatorConfig baseline = build_handcrafted_baseline_config();
    require(evaluator_config_hash(baseline) == evaluator_config_hash(build_handcrafted_baseline_config()),
            "baseline hash が同じ設定で変わった");

    const std::vector<AblationVariant> variants = build_ablation_variants(baseline, true);
    // baseline 1 + feature_off 5 + interaction_off 1 + feature_only 5
    require(variants.size() == 12, "variant の数が想定と違う");
    require(variants.front().kind == "baseline", "先頭が baseline ではない");

    std::set<std::string> names;
    for (const AblationVariant& variant : variants) {
        names.insert(variant.name);
    }
    require(names.size() == variants.size(), "variant の名前が一意ではない");
    require(names.count("feature_off:mobility") == 1, "feature_off:mobility が無い");
    require(names.count("interaction_off:mobility-x-stable") == 1, "interaction_off が無い");
    require(names.count("feature_only:parity") == 1, "feature_only:parity が無い");

    for (const AblationVariant& variant : variants) {
        if (variant.kind == "feature_off") {
            require(variant.config_hash != variants.front().config_hash, "feature_off の hash が baseline と同じ");
        }
        if (variant.kind == "feature_only") {
            for (const BoardProfile& profile : variant.config.profiles) {
                require(profile.interactions.empty(), "feature_only に interaction が残っている");
            }
        }
    }
}

void test_positions_are_deterministic() {
    AblationOptions options = small_options();
    options.board_sizes = {6, 8, 10};
    const std::vector<AblationPosition> first = build_ablation_positions(options);
    const std::vector<AblationPosition> second = build_ablation_positions(options);
    require(!first.empty(), "局面が 1 つも作られなかった");
    require(first.size() == second.size(), "同じ条件で局面数が変わった");
    for (std::size_t i = 0; i < first.size(); ++i) {
        require(first[i].board_size == second[i].board_size && first[i].ply == second[i].ply,
                "同じ条件で局面の並びが変わった");
        require(first[i].board.size() == first[i].board_size, "盤面サイズと局面のサイズが一致しない");
        for (std::size_t r = 0; r < first[i].board_size; ++r) {
            for (std::size_t c = 0; c < first[i].board_size; ++c) {
                const Position p{r, c};
                require(first[i].board.at(p) == second[i].board.at(p), "同じ条件で盤面が変わった");
            }
        }
    }

    options.seed = 2;
    const std::vector<AblationPosition> other_seed = build_ablation_positions(options);
    bool differs = other_seed.size() != first.size();
    for (std::size_t i = 0; !differs && i < first.size(); ++i) {
        for (std::size_t r = 0; !differs && r < first[i].board_size; ++r) {
            for (std::size_t c = 0; !differs && c < first[i].board_size; ++c) {
                differs = first[i].board.at(Position{r, c}) != other_seed[i].board.at(Position{r, c});
            }
        }
    }
    require(differs, "seed を変えても局面集合が変わらない");
}

void test_disabled_feature_contributes_zero() {
    const EvaluatorConfig baseline = build_handcrafted_baseline_config();
    const std::vector<std::shared_ptr<IEvalFeature>> features = build_handcrafted_features();
    AblationOptions options = small_options();
    options.board_sizes = {6, 8, 10};
    const AblationReport report = run_ablation(options, baseline, features);

    // run_ablation は無効化した feature に寄与が残ると例外にする。ここでは集計結果も 0 を確かめる
    for (const VariantImpact& impact : report.variants) {
        if (impact.kind != "feature_off") {
            continue;
        }
        for (const SizeImpact& size : impact.per_size) {
            require(size.max_abs_target_in_variant == 0.0, impact.name + " で無効化した feature の寄与が 0 でない");
        }
    }

    // 1 局面で直接確かめる。無効化した mobility の寄与を除いた総和が total と一致する
    const std::vector<AblationPosition> positions = build_ablation_positions(options);
    const AblationVariant* off = nullptr;
    const std::vector<AblationVariant> variants = build_ablation_variants(baseline, false);
    for (const AblationVariant& variant : variants) {
        if (variant.name == "feature_off:mobility") {
            off = &variant;
        }
    }
    require(off != nullptr, "feature_off:mobility が無い");
    Evaluator base_eval(baseline, features);
    Evaluator off_eval(off->config, features);
    for (const AblationPosition& position : positions) {
        const ScoreBreakdown base = base_eval.evaluate(position.board, Player::Black);
        const ScoreBreakdown without = off_eval.evaluate(position.board, Player::Black);
        double mobility_contribution = 0.0;
        for (const FeatureResult& feature : base.features) {
            if (feature.id == "mobility") {
                mobility_contribution = feature.contribution;
            }
        }
        for (const FeatureResult& feature : without.features) {
            if (feature.id == "mobility") {
                require(!feature.enabled && feature.contribution == 0.0, "無効化した mobility が寄与している");
            }
        }
        // interaction mobility-x-stable は mobility を含むため、無効化で 0 になる
        double interaction_contribution = 0.0;
        for (const InteractionResult& interaction : base.interactions) {
            if (interaction.id == "mobility-x-stable") {
                interaction_contribution = interaction.contribution;
            }
        }
        const double expected = base.total - mobility_contribution - interaction_contribution;
        require(std::fabs(without.total - expected) < 1e-9, "mobility を外した total が総和と一致しない");
    }
}

void test_synthetic_known_delta() {
    AblationOptions options;
    options.board_sizes = {6};
    options.games_per_size = 1;
    options.samples_per_game = 2;
    const std::vector<std::shared_ptr<IEvalFeature>> features = {
        std::make_shared<FunctionFeature>("constant", 1, constant_value),
    };

    // weight 2 の constant（normalized 0.5）は寄与 1.0。無効化すると total の差は 1.0
    const AblationReport weighted = run_ablation(options, make_constant_config(2.0), features);
    const VariantImpact* off = nullptr;
    for (const VariantImpact& impact : weighted.variants) {
        if (impact.name == "feature_off:constant") {
            off = &impact;
        }
    }
    require(off != nullptr, "feature_off:constant が無い");
    require(std::fabs(off->mean_abs_delta - 1.0) < 1e-12, "weight 2 の寄与の差が 1.0 にならない");
    require(off->sign_flip_rate == 1.0, "符号の変化の割合が 1 にならない");
    require(off->verdict == "affects_score", "寄与がある feature の判定が affects_score ではない");
    require(std::fabs(off->per_size.front().mean_abs_target_contribution - 1.0) < 1e-12,
            "baseline の対象の寄与が 1.0 にならない");

    // weight 0 は寄与が 0 なので、無効化しても差は出ない（採否の根拠として no_effect と残る）
    const AblationReport zero = run_ablation(options, make_constant_config(0.0), features);
    for (const VariantImpact& impact : zero.variants) {
        if (impact.name == "feature_off:constant") {
            require(impact.mean_abs_delta == 0.0, "weight 0 の feature で差が出た");
            require(impact.verdict == "no_effect", "weight 0 の feature の判定が no_effect ではない");
        }
    }
}

void test_report_outputs_are_stable() {
    const AblationReport first = run_handcrafted_ablation(small_options());
    const AblationReport second = run_handcrafted_ablation(small_options());
    const std::string json = ablation_report_to_json(first, false);
    require(json == ablation_report_to_json(second, false), "同じ条件で JSON が変わった");
    require(json.find("\"schema_version\":1") != std::string::npos, "schema_version が無い");
    require(json.find("feature_off:mobility") != std::string::npos, "JSON に feature_off が無い");
    require(json.find("latency_us_per_eval") == std::string::npos, "timing を含めない指定なのに latency がある");
    require(ablation_report_to_json(first, true).find("latency_us_per_eval") != std::string::npos,
            "timing を含める指定なのに latency が無い");

    const std::string text = ablation_report_to_text(first);
    require(text.find("baseline") != std::string::npos, "text に baseline が無い");
    require(text.find("feature_off:parity") != std::string::npos, "text に feature_off:parity が無い");
}

void test_three_board_sizes() {
    const AblationReport report = run_handcrafted_ablation(small_options());
    require(report.variants.front().per_size.size() == 3, "盤面サイズの数が 3 ではない");
    const std::vector<std::size_t> expected = {6, 8, 10};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        require(report.variants.front().per_size[i].board_size == expected[i], "盤面サイズの順が違う");
    }
}

void test_invalid_options() {
    AblationOptions empty;
    empty.board_sizes.clear();
    expect_invalid([&] { validate_ablation_options(empty); }, "空の盤面サイズが通った");

    AblationOptions odd;
    odd.board_sizes = {7};
    expect_invalid([&] { validate_ablation_options(odd); }, "奇数の盤面サイズが通った");

    AblationOptions duplicate;
    duplicate.board_sizes = {8, 8};
    expect_invalid([&] { validate_ablation_options(duplicate); }, "重複した盤面サイズが通った");

    AblationOptions no_games;
    no_games.games_per_size = 0;
    expect_invalid([&] { validate_ablation_options(no_games); }, "対局数 0 が通った");

    AblationOptions too_many_samples;
    too_many_samples.samples_per_game = 9;
    expect_invalid([&] { validate_ablation_options(too_many_samples); }, "局面数 9 が通った");
}

}  // namespace

int main() {
    const std::vector<std::pair<std::string, std::function<void()>>> tests = {
        {"baseline_config_and_variant_set", test_baseline_config_and_variant_set},
        {"positions_are_deterministic", test_positions_are_deterministic},
        {"disabled_feature_contributes_zero", test_disabled_feature_contributes_zero},
        {"synthetic_known_delta", test_synthetic_known_delta},
        {"report_outputs_are_stable", test_report_outputs_are_stable},
        {"three_board_sizes", test_three_board_sizes},
        {"invalid_options", test_invalid_options},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "[ OK ] " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "[FAIL] " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
