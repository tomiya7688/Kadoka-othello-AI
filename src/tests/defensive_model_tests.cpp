// 防御型 model（badness・risk・collapse の 3 出力）の学習経路のテスト。
// 合成の例だけを使い、学習データは読まない。checkpoint は test_support の一時ディレクトリに書く。

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/defensive_model.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "discard": "戻り値を捨てることを明示する（テストで例外の発生だけを見る呼び出しに使う）" },
  "引数": { "value": "捨てる値" }
}
*/
template <typename T>
void discard(T&&) {}

/*
{
  "責務": { "expect_invalid": "式が invalid_argument を投げることを確かめる" },
  "引数": { "callable": "投げることを期待する処理" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
template <typename Callable>
void expect_invalid(Callable callable) {
    bool thrown = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

/*
{
  "責務": { "same_model": "2 つの model の重み・bias・校正器がビット単位で一致するかを確かめる" },
  "引数": { "a": "比較する model", "b": "比較する model" },
  "戻り値": { "bool": "全て一致すれば true" }
}
*/
bool same_model(const DefensiveModel& a, const DefensiveModel& b) {
    if (a.board_size != b.board_size || a.feature_size != b.feature_size) return false;
    for (std::size_t head = 0; head < kDefensiveHeadCount; ++head) {
        if (a.weights[head] != b.weights[head]) return false;
        if (a.bias[head] != b.bias[head]) return false;
        if (a.calibrators[head].slope != b.calibrators[head].slope) return false;
        if (a.calibrators[head].intercept != b.calibrators[head].intercept) return false;
    }
    return true;
}

// 既定の学習設定（テストは合成の小さい例で速く回す）
DefensiveTrainOptions default_options() {
    DefensiveTrainOptions options;
    options.learning_rate = 0.5;
    options.epochs = 60;
    return options;
}

void test_synthetic_samples_are_deterministic_and_in_range() {
    const auto a = make_synthetic_defensive_samples(7, 200, 5);
    const auto b = make_synthetic_defensive_samples(7, 200, 5);
    KADOKA_REQUIRE(a.size() == 200);
    KADOKA_REQUIRE(a.size() == b.size());
    std::size_t risk_count = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        KADOKA_REQUIRE(a[i].features == b[i].features);
        KADOKA_REQUIRE(a[i].badness == b[i].badness);
        KADOKA_REQUIRE(a[i].risk == b[i].risk);
        KADOKA_REQUIRE(a[i].collapse == b[i].collapse);
        KADOKA_REQUIRE(a[i].features.size() == 5);
        KADOKA_REQUIRE(a[i].badness >= 0.0 && a[i].badness <= 1.0);
        risk_count += a[i].risk ? 1U : 0U;
    }
    // 両方のクラスが含まれる（学習と校正が意味を持つ）
    KADOKA_REQUIRE(risk_count > 0 && risk_count < a.size());
    const auto c = make_synthetic_defensive_samples(8, 200, 5);
    KADOKA_REQUIRE(c[0].features != a[0].features);
    expect_invalid([] { discard(make_synthetic_defensive_samples(1, 0, 3)); });
    expect_invalid([] { discard(make_synthetic_defensive_samples(1, 3, 0)); });
}

void test_split_is_deterministic_and_covers_all_samples() {
    const auto samples = make_synthetic_defensive_samples(3, 100, 4);
    const DefensiveSplit split = split_defensive_samples(samples, 11, 0.2);
    KADOKA_REQUIRE(split.validation.size() == 20);
    KADOKA_REQUIRE(split.train.size() == 80);
    const DefensiveSplit again = split_defensive_samples(samples, 11, 0.2);
    KADOKA_REQUIRE(again.validation.size() == split.validation.size());
    for (std::size_t i = 0; i < split.validation.size(); ++i) {
        KADOKA_REQUIRE(again.validation[i].features == split.validation[i].features);
    }
    expect_invalid([&samples] { discard(split_defensive_samples(samples, 1, 0.0)); });
    expect_invalid([&samples] { discard(split_defensive_samples(samples, 1, 1.0)); });
    expect_invalid([] { discard(split_defensive_samples({}, 1, 0.5)); });
    // 1 件では両方に 1 件ずつ置けない
    expect_invalid([&samples] { discard(split_defensive_samples({samples[0]}, 1, 0.5)); });
}

void test_rejects_unsupported_board_size_and_bad_options() {
    expect_invalid([] { discard(init_defensive_model(7, 4)); });
    expect_invalid([] { discard(init_defensive_model(8, 0)); });
    const auto samples = make_synthetic_defensive_samples(5, 20, 3);
    DefensiveTrainOptions bad = default_options();
    bad.learning_rate = 0.0;
    expect_invalid([&samples, &bad] { discard(start_defensive_checkpoint(samples, bad, 8)); });
    bad = default_options();
    bad.epochs = 0;
    expect_invalid([&samples, &bad] { discard(start_defensive_checkpoint(samples, bad, 8)); });
    bad = default_options();
    bad.risk_weight = -1.0;
    expect_invalid([&samples, &bad] { discard(start_defensive_checkpoint(samples, bad, 8)); });
    expect_invalid([] { discard(start_defensive_checkpoint({}, default_options(), 8)); });
    // 一度に進めて良い範囲を超えた epoch は拒否する
    DefensiveCheckpoint ckpt = start_defensive_checkpoint(samples, default_options(), 8);
    expect_invalid([&ckpt, &samples] {
        discard(advance_defensive_training(ckpt, samples, default_options(), default_options().epochs + 1));
    });
}

void test_training_reduces_loss() {
    const auto samples = make_synthetic_defensive_samples(21, 300, 4);
    const DefensiveTrainOptions options = default_options();
    DefensiveCheckpoint ckpt = start_defensive_checkpoint(samples, options, 8);
    const double before = defensive_loss(ckpt.model, samples, options);
    ckpt = advance_defensive_training(ckpt, samples, options, options.epochs);
    KADOKA_REQUIRE(ckpt.next_epoch == options.epochs);
    KADOKA_REQUIRE(ckpt.epoch_loss.size() == options.epochs);
    const double after = defensive_loss(ckpt.model, samples, options);
    KADOKA_REQUIRE(std::isfinite(after));
    KADOKA_REQUIRE(after < before);
    // 学習前に記録した損失は、最初の epoch の損失（重みが 0 の時の値）と一致する
    KADOKA_REQUIRE(std::fabs(ckpt.epoch_loss.front() - before) < 1e-12);
}

void test_resume_from_file_matches_single_run() {
    const auto samples = make_synthetic_defensive_samples(31, 150, 4);
    const DefensiveTrainOptions options = default_options();

    // 一度に最後まで進める
    const DefensiveCheckpoint straight =
        advance_defensive_training(start_defensive_checkpoint(samples, options, 10), samples, options, options.epochs);

    // 途中（15 epoch）で保存し、読み込んで再開する
    const DefensiveCheckpoint half =
        advance_defensive_training(start_defensive_checkpoint(samples, options, 10), samples, options, 15);
    const std::filesystem::path file = test::temp_root() / "defensive_model_checkpoint.json";
    save_defensive_checkpoint(file.string(), half);
    DefensiveCheckpoint loaded = load_defensive_checkpoint(file.string());
    KADOKA_REQUIRE(loaded.next_epoch == 15);
    KADOKA_REQUIRE(loaded.epoch_loss == half.epoch_loss);
    KADOKA_REQUIRE(loaded.dataset_fingerprint == half.dataset_fingerprint);
    loaded = advance_defensive_training(loaded, samples, options, options.epochs);

    // ビット単位で一致する（JSON は %.17g で書くため丸めで変わらない）
    KADOKA_REQUIRE(loaded.next_epoch == straight.next_epoch);
    KADOKA_REQUIRE(loaded.epoch_loss == straight.epoch_loss);
    KADOKA_REQUIRE(same_model(loaded.model, straight.model));
    std::filesystem::remove(file);
}

void test_resume_rejects_changed_data_or_config() {
    const auto samples = make_synthetic_defensive_samples(41, 40, 3);
    const DefensiveTrainOptions options = default_options();
    const DefensiveCheckpoint ckpt =
        advance_defensive_training(start_defensive_checkpoint(samples, options, 6), samples, options, 5);

    // 特徴量が 1 つ違う例では再開できない
    auto changed = samples;
    changed[7].features[1] += 1e-9;
    expect_invalid([&ckpt, &changed, &options] { discard(advance_defensive_training(ckpt, changed, options, 10)); });

    // 学習率が違う設定では再開できない
    DefensiveTrainOptions other = options;
    other.learning_rate = 0.25;
    expect_invalid([&ckpt, &samples, &other] { discard(advance_defensive_training(ckpt, samples, other, 10)); });

    // epochs は総数なので、延ばして再開するのは許す
    DefensiveTrainOptions longer = options;
    longer.epochs = options.epochs + 10;
    const DefensiveCheckpoint extended = advance_defensive_training(ckpt, samples, longer, longer.epochs);
    KADOKA_REQUIRE(extended.next_epoch == longer.epochs);
}

void test_calibrate_and_evaluate_on_holdout() {
    const auto samples = make_synthetic_defensive_samples(51, 400, 4);
    const DefensiveSplit split = split_defensive_samples(samples, 5, 0.25);
    const DefensiveTrainOptions options = default_options();
    DefensiveCheckpoint ckpt = advance_defensive_training(
        start_defensive_checkpoint(split.train, options, 8), split.train, options, options.epochs);

    calibrate_defensive_model(ckpt.model, split.validation);
    // 校正器は Platt として書き込まれ、有限
    KADOKA_REQUIRE(std::isfinite(ckpt.model.calibrators[kDefensiveRiskHead].slope));
    KADOKA_REQUIRE(std::isfinite(ckpt.model.calibrators[kDefensiveCollapseHead].intercept));

    const DefensiveEvalReport report = evaluate_defensive_model(ckpt.model, split.validation, 0.5);
    KADOKA_REQUIRE(report.example_count == split.validation.size());
    KADOKA_REQUIRE(std::isfinite(report.badness_mae));
    for (const DefensiveConfusion* c : {&report.risk, &report.collapse}) {
        KADOKA_REQUIRE(c->true_positive + c->false_positive + c->true_negative + c->false_negative ==
                       split.validation.size());
        KADOKA_REQUIRE(c->false_positive_rate >= 0.0 && c->false_positive_rate <= 1.0);
        KADOKA_REQUIRE(c->false_negative_rate >= 0.0 && c->false_negative_rate <= 1.0);
    }
    // 合成データは badness の線形値から目標を作るため、holdout でも大半を当てられる
    const auto accuracy = [&report](const DefensiveConfusion& c) {
        const double total = static_cast<double>(report.example_count);
        return static_cast<double>(c.true_positive + c.true_negative) / total;
    };
    KADOKA_REQUIRE(accuracy(report.risk) > 0.8);
    KADOKA_REQUIRE(accuracy(report.collapse) > 0.8);

    // 閾値が 0 なら全例が陽性になり、見逃しは 0
    const DefensiveEvalReport all_positive = evaluate_defensive_model(ckpt.model, split.validation, 0.0);
    KADOKA_REQUIRE(all_positive.risk.false_negative == 0);
    KADOKA_REQUIRE(all_positive.risk.true_negative == 0);
    expect_invalid([&ckpt, &split] { discard(evaluate_defensive_model(ckpt.model, split.validation, 1.5)); });
}

void test_checkpoint_json_round_trip_and_tampering() {
    const auto samples = make_synthetic_defensive_samples(61, 30, 3);
    const DefensiveTrainOptions options = default_options();
    const DefensiveCheckpoint ckpt =
        advance_defensive_training(start_defensive_checkpoint(samples, options, 10), samples, options, 4);
    const std::string text = defensive_checkpoint_to_json(ckpt);
    const DefensiveCheckpoint back = defensive_checkpoint_from_json(text);
    KADOKA_REQUIRE(back.next_epoch == 4);
    KADOKA_REQUIRE(back.config_fingerprint == ckpt.config_fingerprint);
    KADOKA_REQUIRE(same_model(back.model, ckpt.model));
    KADOKA_REQUIRE(back.epoch_loss == ckpt.epoch_loss);

    auto replace = [&text](const std::string& from, const std::string& to) {
        const std::size_t pos = text.find(from);
        KADOKA_REQUIRE(pos != std::string::npos);
        std::string copy = text;
        copy.replace(pos, from.size(), to);
        return copy;
    };
    expect_invalid([&] { discard(defensive_checkpoint_from_json(replace("kadoka.defensive_model_checkpoint.v1", "other"))); });
    expect_invalid([&] { discard(defensive_checkpoint_from_json(replace("\"next_epoch\": 4", "\"next_epoch\": 3"))); });
    expect_invalid([&] { discard(defensive_checkpoint_from_json(text + "x")); });
    expect_invalid([&] { discard(defensive_checkpoint_from_json(replace("\"board_size\": 10", "\"board_size\": 7"))); });
}

void test_model_ordering_is_fixed_by_head_index() {
    // 添字の定義が変わると checkpoint の読み書きが壊れるため、固定値で確かめる
    KADOKA_REQUIRE(kDefensiveBadnessHead == 0);
    KADOKA_REQUIRE(kDefensiveRiskHead == 1);
    KADOKA_REQUIRE(kDefensiveCollapseHead == 2);
    KADOKA_REQUIRE(kDefensiveHeadCount == 3);
    const DefensiveModel model = init_defensive_model(6, 2);
    const DefensiveOutput out = forward_defensive(model, {0.5, -0.5});
    KADOKA_REQUIRE(out.badness == 0.0 && out.risk_logit == 0.0 && out.collapse_logit == 0.0);
    expect_invalid([&model] { discard(forward_defensive(model, {1.0})); });
}

}  // namespace

int main() {
    test_synthetic_samples_are_deterministic_and_in_range();
    test_split_is_deterministic_and_covers_all_samples();
    test_rejects_unsupported_board_size_and_bad_options();
    test_training_reduces_loss();
    test_resume_from_file_matches_single_run();
    test_resume_rejects_changed_data_or_config();
    test_calibrate_and_evaluate_on_holdout();
    test_checkpoint_json_round_trip_and_tampering();
    test_model_ordering_is_fixed_by_head_index();
    return 0;
}
