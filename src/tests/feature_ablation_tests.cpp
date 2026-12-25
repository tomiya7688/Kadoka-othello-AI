#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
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

/*
{
  "責務": { "make_variant": "採否の根拠の区分を確かめる合成の設定の影響を作る" },
  "引数": { "name": "設定名", "kind": "設定の種類", "mean": "平均の絶対差", "flip": "符号変化の割合" },
  "戻り値": { "VariantImpact": "合成の影響（盤面サイズ別の値は空）" },
  "副作用": "なし"
}
*/
VariantImpact make_variant(const std::string& name, const std::string& kind, double mean, double flip) {
    VariantImpact impact;
    impact.name = name;
    impact.kind = kind;
    impact.mean_abs_delta = mean;
    impact.sign_flip_rate = flip;
    return impact;
}

void test_evidence_thresholds_boundary() {
    AblationReport report;
    report.variants = {
        make_variant("baseline", "baseline", 0.0, 0.0),
        make_variant("at_mean", "feature_off", 0.002, 0.0),
        make_variant("below_mean", "feature_off", 0.00199999, 0.0099),
        make_variant("flip_only", "interaction_off", 0.0, 0.01),
        make_variant("no_effect", "feature_off", 0.0, 0.0),
        make_variant("feature_only", "feature_only", 0.5, 0.5),
    };
    EvidenceThresholds thresholds;
    thresholds.min_mean_abs_delta = 0.002;
    thresholds.min_sign_flip_rate = 0.01;
    apply_evidence_thresholds(report, thresholds);

    require(report.variants[0].evidence == "none", "baseline に区分が付いた");
    require(report.variants[1].evidence == "material", "平均差が閾値と等しい時は material ではない");
    require(report.variants[2].evidence == "negligible", "閾値未満なのに material になった");
    require(report.variants[3].evidence == "material", "符号変化が閾値と等しい時は material ではない");
    require(report.variants[4].evidence == "negligible", "効果が 0 の設定が negligible ではない");
    require(report.variants[5].evidence == "none", "feature_only に区分が付いた");
    require(report.thresholds.min_mean_abs_delta == 0.002, "閾値が report に記録されていない");

    EvidenceThresholds zero_mean = thresholds;
    zero_mean.min_mean_abs_delta = 0.0;
    expect_invalid([&] { apply_evidence_thresholds(report, zero_mean); }, "平均差の閾値 0 が通った");
    EvidenceThresholds negative = thresholds;
    negative.min_mean_abs_delta = -1.0;
    expect_invalid([&] { apply_evidence_thresholds(report, negative); }, "負の平均差の閾値が通った");
    EvidenceThresholds nan_mean = thresholds;
    nan_mean.min_mean_abs_delta = std::nan("");
    expect_invalid([&] { apply_evidence_thresholds(report, nan_mean); }, "NaN の閾値が通った");
    EvidenceThresholds zero_flip = thresholds;
    zero_flip.min_sign_flip_rate = 0.0;
    expect_invalid([&] { apply_evidence_thresholds(report, zero_flip); }, "符号変化の閾値 0 が通った");
    EvidenceThresholds over_flip = thresholds;
    over_flip.min_sign_flip_rate = 1.5;
    expect_invalid([&] { apply_evidence_thresholds(report, over_flip); }, "1 を超える符号変化の閾値が通った");
}

void test_markdown_output_is_stable() {
    AblationReport first = run_handcrafted_ablation(small_options());
    apply_evidence_thresholds(first, EvidenceThresholds{});
    const AblationReport second = run_handcrafted_ablation(small_options());
    AblationReport second_applied = second;
    apply_evidence_thresholds(second_applied, EvidenceThresholds{});

    const std::string markdown = ablation_report_to_markdown(first);
    require(markdown == ablation_report_to_markdown(second_applied), "同じ条件で Markdown が変わった");
    require(markdown.find("| feature_off:mobility |") != std::string::npos, "Markdown に feature_off が無い");
    require(markdown.find("| 設定 | 種類 |") != std::string::npos, "Markdown の表見出しが無い");
    require(markdown.find("採否ではない") != std::string::npos, "採否は人が決めることが書かれていない");

    const std::string json = ablation_report_to_json(first, false);
    require(json.find("\"evidence\":\"material\"") != std::string::npos ||
                json.find("\"evidence\":\"negligible\"") != std::string::npos,
            "JSON に feature_off の evidence が無い");
    require(json.find("\"thresholds\":{\"min_mean_abs_delta\":") != std::string::npos, "JSON に閾値が無い");
}

void test_cli_argument_parsing() {
    const AblationCliOptions parsed = parse_ablation_cli_args(
        {"--with-feature-only", "--out", "a.json", "--summary", "b.md", "--min-mean-abs-delta", "0.5",
         "--min-sign-flip-rate", "0.25"});
    require(parsed.include_feature_only, "--with-feature-only が効いていない");
    require(parsed.json_path == "a.json", "--out が効いていない");
    require(parsed.markdown_path == "b.md", "--summary が効いていない");
    require(parsed.thresholds.min_mean_abs_delta == 0.5, "--min-mean-abs-delta が効いていない");
    require(parsed.thresholds.min_sign_flip_rate == 0.25, "--min-sign-flip-rate が効いていない");

    const AblationCliOptions defaults = parse_ablation_cli_args({});
    require(!defaults.include_feature_only && defaults.json_path.empty() && defaults.markdown_path.empty(),
            "既定の引数が違う");
    require(defaults.thresholds.min_mean_abs_delta == EvidenceThresholds{}.min_mean_abs_delta,
            "既定の閾値が違う");

    expect_invalid([&] { static_cast<void>(parse_ablation_cli_args({"--unknown"})); }, "未知の引数が通った");
    expect_invalid([&] { static_cast<void>(parse_ablation_cli_args({"--out"})); }, "値の無い --out が通った");
    expect_invalid([&] { static_cast<void>(parse_ablation_cli_args({"--min-mean-abs-delta", "0.1x"})); }, "数値の後ろの余りが通った");
    expect_invalid([&] { static_cast<void>(parse_ablation_cli_args({"--min-sign-flip-rate", "2"})); }, "範囲外の閾値が通った");
}

void test_cli_exit_codes() {
    std::ostringstream out;
    std::ostringstream err;
    require(run_ablation_cli({"--unknown"}, out, err) == 2, "未知の引数の終了コードが 2 ではない");
    require(run_ablation_cli({"--min-mean-abs-delta", "0"}, out, err) == 2, "閾値 0 の終了コードが 2 ではない");
    require(!err.str().empty(), "引数の誤りの説明が出ていない");

    std::ostringstream ok_out;
    std::ostringstream ok_err;
    require(run_ablation_cli({}, ok_out, ok_err) == 0, "既定の実行の終了コードが 0 ではない");
    require(ok_out.str().find("\"schema_version\":1") != std::string::npos, "標準出力に JSON が無い");
    require(ok_err.str().empty(), "成功時に標準エラーへ出力された");

    std::ostringstream fail_out;
    std::ostringstream fail_err;
    require(run_ablation_cli({"--summary", "/nonexistent-kadoka-188-dir/summary.md"}, fail_out, fail_err) == 1,
            "書けない出力先の終了コードが 1 ではない");
    require(fail_err.str().find("出力に失敗") != std::string::npos, "書き込み失敗の説明が無い");

    const std::filesystem::path json_path = std::filesystem::temp_directory_path() / "kadoka_feature_ablation_test.json";
    std::ostringstream file_out;
    std::ostringstream file_err;
    require(run_ablation_cli({"--out", json_path.string()}, file_out, file_err) == 0, "ファイルへの出力が失敗した");
    require(file_out.str().empty(), "--out 指定時に標準出力へ書いた");
    std::ifstream written(json_path);
    std::stringstream content;
    content << written.rdbuf();
    std::filesystem::remove(json_path);
    require(content.str().find("\"variants\":[") != std::string::npos, "出力ファイルに JSON が無い");
}

/*
{
  "責務": { "small_snapshot_options": "固定 baseline の検査に使う小さい条件（合成の局面だけ・速い）を返す" },
  "戻り値": { "AblationOptions": "盤面サイズ 6 のみ、対局 1、局面 1 の条件" },
  "副作用": "なし"
}
*/
AblationOptions small_snapshot_options() {
    AblationOptions options;
    options.board_sizes = {6};
    options.games_per_size = 1;
    options.samples_per_game = 1;
    return options;
}

/*
{
  "責務": { "test_snapshot_round_trip": "report の JSON を固定 baseline として読み直し、同じ report と一致することを確かめる" },
  "処理": ["JSON を parse_ablation_snapshot で読み、compare_ablation_to_snapshot で今回の report と比べる"],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "一致しない時" }
}
*/
void test_snapshot_round_trip() {
    const AblationReport report = run_handcrafted_ablation(small_snapshot_options());
    const std::string json = ablation_report_to_json(report, false);
    const AblationSnapshot snapshot = parse_ablation_snapshot(json);
    const AblationComparison comparison = compare_ablation_to_snapshot(report, snapshot, 1e-9);
    require(comparison.matches, "同じ report の JSON と一致しない: " +
            (comparison.differences.empty() ? std::string() : comparison.differences.front()));
    require(comparison.differences.empty(), "一致時に差の一覧が空でない");
    require(snapshot.variants.size() == report.variants.size(), "設定の数が読み直しで変わった");
    require(snapshot.baseline_config_hash == report.baseline_config_hash, "baseline hash が読み直しで変わった");
    require(snapshot.variants.front().per_size.size() == 1, "盤面サイズ別の値が読み直せていない");
}

/*
{
  "責務": { "test_snapshot_detects_changes": "固定 baseline と違う項目（判定・値・設定の数・hash）を、差の一覧に 1 件ずつ出すことを確かめる" },
  "処理": [
    "判定と根拠の区分を書き換えた baseline で、verdict と evidence の差が出る",
    "平均の絶対差を大きく変えた baseline で、mean_abs_delta の差が出る",
    "設定を 1 つ減らした baseline で、設定の数の差が出る"
  ],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待した差が出ない時" }
}
*/
void test_snapshot_detects_changes() {
    const AblationReport report = run_handcrafted_ablation(small_snapshot_options());
    const std::string json = ablation_report_to_json(report, false);

    AblationSnapshot changed = parse_ablation_snapshot(json);
    changed.variants.at(1).verdict = "changed_verdict";
    changed.variants.at(1).evidence = "changed_evidence";
    changed.variants.at(1).mean_abs_delta += 0.5;
    const AblationComparison result = compare_ablation_to_snapshot(report, changed, 1e-9);
    require(!result.matches, "変えた baseline が一致と判定された");
    const std::string joined = [&result] {
        std::string text;
        for (const std::string& line : result.differences) text += line + "\n";
        return text;
    }();
    require(joined.find("verdict が違う") != std::string::npos, "verdict の差が出ていない");
    require(joined.find("evidence が違う") != std::string::npos, "evidence の差が出ていない");
    require(joined.find("mean_abs_delta が違う") != std::string::npos, "mean_abs_delta の差が出ていない");

    AblationSnapshot fewer = parse_ablation_snapshot(json);
    fewer.variants.pop_back();
    const AblationComparison count_result = compare_ablation_to_snapshot(report, fewer, 1e-9);
    require(!count_result.matches, "設定の数が違うのに一致と判定された");
    require(count_result.differences.size() == 1, "設定の数の差が 1 件ではない");
}

/*
{
  "責務": { "test_snapshot_tolerance": "数値の差が許容以内なら一致し、超えれば不一致になることを確かめる" },
  "処理": ["平均の差を 1e-12 だけずらすと許容 1e-9 では一致し、0.01 ずらすと不一致になる", "負の許容は拒否する"],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "期待と違う時" }
}
*/
void test_snapshot_tolerance() {
    const AblationReport report = run_handcrafted_ablation(small_snapshot_options());
    const std::string json = ablation_report_to_json(report, false);

    AblationSnapshot tiny = parse_ablation_snapshot(json);
    tiny.variants.at(1).mean_abs_delta += 1e-12;
    require(compare_ablation_to_snapshot(report, tiny, 1e-9).matches, "許容以内の差が不一致になった");

    AblationSnapshot large = parse_ablation_snapshot(json);
    large.variants.at(1).mean_abs_delta += 0.01;
    require(!compare_ablation_to_snapshot(report, large, 1e-9).matches, "許容を超えた差が一致になった");

    bool rejected = false;
    try {
        (void)compare_ablation_to_snapshot(report, large, -1.0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "負の許容が拒否されなかった");
}

/*
{
  "責務": { "test_snapshot_parse_rejects": "対応外の schema・キーの欠落・型の違い・重複キーを拒否することを確かめる" },
  "処理": ["schema_version を 2 にした JSON・evaluator_version を消した JSON・型の違う JSON・重複キーの JSON を読ませる"],
  "副作用": "なし",
  "エラー": { "std::runtime_error": "拒否されなかった時" }
}
*/
void test_snapshot_parse_rejects() {
    const AblationReport report = run_handcrafted_ablation(small_snapshot_options());
    const std::string json = ablation_report_to_json(report, false);

    const auto rejects = [](const std::string& text) {
        try {
            (void)parse_ablation_snapshot(text);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    std::string other_schema = json;
    other_schema.replace(other_schema.find("\"schema_version\":1"), 18, "\"schema_version\":2");
    require(rejects(other_schema), "対応外の schema_version が拒否されなかった");

    std::string missing = json;
    const std::size_t at = missing.find("\"evaluator_version\"");
    missing.replace(at, missing.find(',', at) - at + 1, "");
    require(rejects(missing), "キーの欠落が拒否されなかった");

    std::string wrong_type = json;
    wrong_type.replace(wrong_type.find("\"include_feature_only\":false"), 28, "\"include_feature_only\":1");
    require(rejects(wrong_type), "型の違いが拒否されなかった");

    require(rejects("{\"schema_version\":1,\"schema_version\":1}"), "重複キーが拒否されなかった");
}

/*
{
  "責務": { "test_cli_compare": "CLI の --compare が、一致で 0、条件の違いで 3、読めない基準で 1、不正な許容で 2 を返すことを確かめる" },
  "処理": [
    "既定の条件の JSON を一時ファイルへ書き、それを基準にすると 0 になる",
    "基準の seed を書き換えると 3 になり、差が err に出る",
    "存在しない基準は 1、tolerance が負は 2"
  ],
  "副作用": "一時ファイルを作り、終えたら消す",
  "エラー": { "std::runtime_error": "期待した終了コードでない時" }
}
*/
void test_cli_compare() {
    const std::filesystem::path base_path = std::filesystem::temp_directory_path() / "kadoka_feature_ablation_base_test.json";
    std::ostringstream out;
    std::ostringstream err;
    require(run_ablation_cli({"--out", base_path.string()}, out, err) == 0, "基準 JSON の作成に失敗した");

    std::ostringstream match_out;
    std::ostringstream match_err;
    require(run_ablation_cli({"--compare", base_path.string()}, match_out, match_err) == 0,
            "同じ条件の比較が一致しなかった: " + match_err.str());
    require(match_err.str().find("一致") != std::string::npos, "一致の説明が標準エラーに無い");

    std::ifstream in(base_path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    in.close();
    std::string changed = buffer.str();
    const std::size_t seed_at = changed.find("\"seed\":1,");
    require(seed_at != std::string::npos, "基準 JSON に seed が無い");
    changed.replace(seed_at, 9, "\"seed\":2,");
    const std::filesystem::path changed_path = std::filesystem::temp_directory_path() / "kadoka_feature_ablation_changed_test.json";
    {
        std::ofstream file(changed_path);
        file << changed;
    }
    std::ostringstream diff_out;
    std::ostringstream diff_err;
    require(run_ablation_cli({"--compare", changed_path.string()}, diff_out, diff_err) == 3,
            "基準の条件が違うのに終了コードが 3 ではない");
    require(diff_err.str().find("options.seed") != std::string::npos, "差の説明に seed が無い");

    std::ostringstream missing_out;
    std::ostringstream missing_err;
    require(run_ablation_cli({"--compare", "/nonexistent-kadoka-94-dir/base.json"}, missing_out, missing_err) == 1,
            "読めない基準の終了コードが 1 ではない");
    std::ostringstream bad_out;
    std::ostringstream bad_err;
    require(run_ablation_cli({"--compare", base_path.string(), "--tolerance", "-1"}, bad_out, bad_err) == 2,
            "負の tolerance の終了コードが 2 ではない");

    std::filesystem::remove(base_path);
    std::filesystem::remove(changed_path);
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
        {"evidence_thresholds_boundary", test_evidence_thresholds_boundary},
        {"markdown_output_is_stable", test_markdown_output_is_stable},
        {"cli_argument_parsing", test_cli_argument_parsing},
        {"cli_exit_codes", test_cli_exit_codes},
        {"snapshot_round_trip", test_snapshot_round_trip},
        {"snapshot_detects_changes", test_snapshot_detects_changes},
        {"snapshot_tolerance", test_snapshot_tolerance},
        {"snapshot_parse_rejects", test_snapshot_parse_rejects},
        {"cli_compare", test_cli_compare},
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
