// 防御型ラベル（badness・risk・collapse・信頼度と出所）のテスト。
// 合成の教師ラベルだけを使い、学習データは読まない。

#include <cmath>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/defensive_label.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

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
  "責務": { "make_candidate": "合成の候補（手・評価数・regret・分散）を作る" },
  "引数": { "row": "手の行", "regret": "regret（空なら無し）", "engines": "評価の数", "stddev": "分散（空なら無し）" },
  "戻り値": { "TeacherLabelCandidate": "合成の候補" }
}
*/
TeacherLabelCandidate make_candidate(std::size_t row, std::optional<double> regret, std::size_t engines,
                                     std::optional<double> stddev) {
    TeacherLabelCandidate candidate;
    candidate.move = Position{row, 0};
    candidate.engine_count = engines;
    candidate.regret = regret;
    candidate.value_stddev = stddev;
    return candidate;
}

/*
{
  "責務": { "make_label": "合成の教師ラベルを作る（盤面サイズ・品質・exact・候補を指定できる）" },
  "引数": { "board_size": "盤面の一辺", "quality": "教師の品質", "exact": "完全読みの結果か", "candidates": "候補の列" },
  "戻り値": { "TeacherLabel": "合成の教師ラベル" }
}
*/
TeacherLabel make_label(std::size_t board_size, TeacherQuality quality, bool exact,
                        std::vector<TeacherLabelCandidate> candidates) {
    TeacherLabel label;
    label.label_id = "synthetic-defensive-label";
    label.game_id = "synthetic-game";
    label.ply = 7;
    label.board_size = board_size;
    label.quality = quality;
    label.exact = exact;
    label.candidates = std::move(candidates);
    return label;
}

/*
{
  "責務": { "test_thresholds_per_board_size": "6・8・10 だけに閾値があり、他の盤面サイズは拒否されることを確かめる。collapse は risk 以上" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_thresholds_per_board_size() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const DefensiveLabelThresholds t = defensive_label_thresholds(size);
        KADOKA_REQUIRE(t.board_size == size);
        KADOKA_REQUIRE(t.risk > 0.0);
        KADOKA_REQUIRE(t.collapse >= t.risk);
    }
    expect_invalid([] { (void)defensive_label_thresholds(7); });
    expect_invalid([] { (void)defensive_label_thresholds(4); });
    expect_invalid([] { (void)defensive_label_thresholds(12); });
}

/*
{
  "責務": { "test_source_mapping": "品質と出所の対応を確かめる。T4 からは作らない" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_source_mapping() {
    KADOKA_REQUIRE(defensive_label_source_for_quality(TeacherQuality::T0Exact) == DefensiveLabelSource::Exact);
    KADOKA_REQUIRE(defensive_label_source_for_quality(TeacherQuality::T1StrongDeterministic) ==
                   DefensiveLabelSource::StrongSearch);
    KADOKA_REQUIRE(defensive_label_source_for_quality(TeacherQuality::T2StrongEnsemble) ==
                   DefensiveLabelSource::MultiEngine);
    KADOKA_REQUIRE(defensive_label_source_for_quality(TeacherQuality::T3SingleEngine) ==
                   DefensiveLabelSource::SingleEngine);
    expect_invalid([] { (void)defensive_label_source_for_quality(TeacherQuality::T4OutcomeOnly); });
    KADOKA_REQUIRE(defensive_label_source_name(DefensiveLabelSource::MultiEngine) == "multi_engine");
}

/*
{
  "責務": { "test_exact_label_rows": "T0 の完全読みから、badness・risk・collapse の判定と確率（分散なしで 0/1）と信頼度 1 を作ることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_exact_label_rows() {
    const DefensiveLabelThresholds t = defensive_label_thresholds(8);
    const double safe = 0.0;
    const double risky = t.risk;
    const double collapse = t.collapse;
    const TeacherLabel label = make_label(
        8, TeacherQuality::T0Exact, true,
        {make_candidate(0, safe, 0, std::nullopt), make_candidate(1, risky, 0, std::nullopt),
         make_candidate(2, collapse, 0, std::nullopt)});

    const DefensiveLabelBuild build = build_defensive_label_rows(label);
    KADOKA_REQUIRE(build.skipped_without_regret == 0);
    KADOKA_REQUIRE(build.rows.size() == 3);

    const DefensiveLabelRow& a = build.rows[0];
    KADOKA_REQUIRE(a.label_source == DefensiveLabelSource::Exact);
    KADOKA_REQUIRE(a.exact);
    KADOKA_REQUIRE(!a.risk && !a.collapse);
    KADOKA_REQUIRE(a.badness == 0.0);
    KADOKA_REQUIRE(a.risk_probability == 0.0 && a.collapse_probability == 0.0);
    KADOKA_REQUIRE(a.confidence == kDefensiveConfidenceT0);

    const DefensiveLabelRow& b = build.rows[1];
    KADOKA_REQUIRE(b.risk && !b.collapse);
    KADOKA_REQUIRE(b.risk_probability == 1.0 && b.collapse_probability == 0.0);

    const DefensiveLabelRow& c = build.rows[2];
    KADOKA_REQUIRE(c.risk && c.collapse);
    KADOKA_REQUIRE(c.badness == 1.0);
    KADOKA_REQUIRE(c.collapse_probability == 1.0);
}

/*
{
  "責務": { "test_multi_engine_provenance_and_confidence": "2件以上の評価の分散から、risk の超過確率と、分散で割り引いた信頼度を作ることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_multi_engine_provenance_and_confidence() {
    const DefensiveLabelThresholds t = defensive_label_thresholds(10);
    const double stddev = t.risk;  // 閾値と同じ分散。平均が閾値に一致する時の確率は 0.5
    const TeacherLabel label = make_label(
        10, TeacherQuality::T2StrongEnsemble, false,
        {make_candidate(0, t.risk, 3, stddev), make_candidate(1, 0.0, 3, stddev)});

    const DefensiveLabelBuild build = build_defensive_label_rows(label);
    KADOKA_REQUIRE(build.rows.size() == 2);
    const DefensiveLabelRow& at_threshold = build.rows[0];
    KADOKA_REQUIRE(at_threshold.label_source == DefensiveLabelSource::MultiEngine);
    KADOKA_REQUIRE(!at_threshold.exact);
    KADOKA_REQUIRE(at_threshold.engine_count == 3);
    KADOKA_REQUIRE(at_threshold.value_stddev.has_value());
    KADOKA_REQUIRE(std::fabs(at_threshold.risk_probability - 0.5) < 1e-12);
    // 信頼度 = 基準値 / (1 + 分散 / 閾値) = 0.75 / 2
    KADOKA_REQUIRE(std::fabs(at_threshold.confidence - kDefensiveConfidenceT2 / 2.0) < 1e-12);

    // 超過確率は collapse の方が risk より小さい（collapse の閾値は risk 以上）
    for (const DefensiveLabelRow& row : build.rows) {
        KADOKA_REQUIRE(row.collapse_probability <= row.risk_probability);
        KADOKA_REQUIRE(row.confidence >= 0.0 && row.confidence <= 1.0);
    }
}

/*
{
  "責務": { "test_single_engine_drops_dispersion": "評価が1件の候補は分散を持たず、信頼度は T3 の基準値のまま、確率は 0/1 になることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_single_engine_drops_dispersion() {
    const TeacherLabel label = make_label(
        6, TeacherQuality::T3SingleEngine, false,
        {make_candidate(0, 5.0, 1, 3.0)});
    const DefensiveLabelBuild build = build_defensive_label_rows(label);
    KADOKA_REQUIRE(build.rows.size() == 1);
    const DefensiveLabelRow& row = build.rows[0];
    KADOKA_REQUIRE(row.label_source == DefensiveLabelSource::SingleEngine);
    KADOKA_REQUIRE(!row.value_stddev.has_value());
    KADOKA_REQUIRE(row.confidence == kDefensiveConfidenceT3);
    KADOKA_REQUIRE(row.risk_probability == 1.0);  // 分散が無いので 0/1 の判定
}

/*
{
  "責務": { "test_skip_and_clamp": "regret が無い候補は数えるだけで行を作らず、負の regret は 0 にすることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_skip_and_clamp() {
    const TeacherLabel label = make_label(
        8, TeacherQuality::T1StrongDeterministic, false,
        {make_candidate(0, std::nullopt, 2, std::nullopt), make_candidate(1, -1e-9, 2, std::nullopt)});
    const DefensiveLabelBuild build = build_defensive_label_rows(label);
    KADOKA_REQUIRE(build.skipped_without_regret == 1);
    KADOKA_REQUIRE(build.rows.size() == 1);
    KADOKA_REQUIRE(build.rows[0].eval_drop == 0.0);
    KADOKA_REQUIRE(build.rows[0].label_source == DefensiveLabelSource::StrongSearch);
}

/*
{
  "責務": { "test_rejects_inconsistent_labels": "T4・exact と品質の不一致・盤面サイズ外のラベルからは作らないことを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_rejects_inconsistent_labels() {
    expect_invalid([] {
        (void)build_defensive_label_rows(make_label(8, TeacherQuality::T4OutcomeOnly, false, {}));
    });
    expect_invalid([] {
        (void)build_defensive_label_rows(
            make_label(8, TeacherQuality::T2StrongEnsemble, true, {make_candidate(0, 1.0, 2, std::nullopt)}));
    });
    expect_invalid([] {
        (void)build_defensive_label_rows(
            make_label(8, TeacherQuality::T0Exact, false, {make_candidate(0, 1.0, 0, std::nullopt)}));
    });
    expect_invalid([] {
        (void)build_defensive_label_rows(
            make_label(7, TeacherQuality::T0Exact, true, {make_candidate(0, 1.0, 0, std::nullopt)}));
    });
}

/*
{
  "責務": { "test_each_board_size_round_trip": "6・8・10 の盤面それぞれで行を作り、JSON Lines の往復で同じ行に戻ることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_each_board_size_round_trip() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const DefensiveLabelThresholds t = defensive_label_thresholds(size);
        const TeacherLabel label = make_label(
            size, TeacherQuality::T2StrongEnsemble, false,
            {make_candidate(size - 1, t.collapse * 0.5, 2, 0.5), make_candidate(0, t.risk, 4, t.risk)});
        const DefensiveLabelBuild build = build_defensive_label_rows(label);
        KADOKA_REQUIRE(build.rows.size() == 2);
        for (const DefensiveLabelRow& row : build.rows) {
            KADOKA_REQUIRE(row.board_size == size);
            const std::string json = defensive_label_row_to_json(row);
            KADOKA_REQUIRE(json.find("{\"format\":\"kadoka.defensive_label.v1\"") == 0);
            const DefensiveLabelRow back = defensive_label_row_from_json(json);
            KADOKA_REQUIRE(back.board_size == size);
            KADOKA_REQUIRE(back.move == row.move);
            KADOKA_REQUIRE(back.eval_drop == row.eval_drop);
            KADOKA_REQUIRE(back.value_stddev == row.value_stddev);
            KADOKA_REQUIRE(back.badness == row.badness);
            KADOKA_REQUIRE(back.risk == row.risk);
            KADOKA_REQUIRE(back.collapse == row.collapse);
            KADOKA_REQUIRE(back.risk_probability == row.risk_probability);
            KADOKA_REQUIRE(back.collapse_probability == row.collapse_probability);
            KADOKA_REQUIRE(back.confidence == row.confidence);
            KADOKA_REQUIRE(back.label_source == row.label_source);
            KADOKA_REQUIRE(defensive_label_row_to_json(back) == json);
        }
    }
    // 盤面サイズ 7 の行は作れず、読み直しても拒否される
    const std::string good = defensive_label_row_to_json(
        build_defensive_label_rows(make_label(8, TeacherQuality::T0Exact, true, {make_candidate(0, 1.0, 0, std::nullopt)}))
            .rows[0]);
    const std::size_t pos = good.find("\"board_size\":8");
    KADOKA_REQUIRE(pos != std::string::npos);
    std::string copy = good;
    copy.replace(pos, std::string("\"board_size\":8").size(), "\"board_size\":7");
    expect_invalid([&] { (void)defensive_label_row_from_json(copy); });
}

/*
{
  "責務": { "test_json_rejects_tampering": "書式・出所・閾値・判定・範囲・分散の不整合を、JSON の読み直しで拒否することを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_json_rejects_tampering() {
    const DefensiveLabelThresholds t = defensive_label_thresholds(8);
    const TeacherLabel label = make_label(8, TeacherQuality::T2StrongEnsemble, false,
                                          {make_candidate(0, t.risk, 2, 1.0)});
    const std::string good = defensive_label_row_to_json(build_defensive_label_rows(label).rows[0]);

    auto replace = [&good](const std::string& from, const std::string& to) {
        const std::size_t pos = good.find(from);
        KADOKA_REQUIRE(pos != std::string::npos);
        std::string copy = good;
        copy.replace(pos, from.size(), to);
        return copy;
    };

    expect_invalid([&] { (void)defensive_label_row_from_json(replace("kadoka.defensive_label.v1", "kadoka.other.v1")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"schema_version\":1", "\"schema_version\":2")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"label_source\":\"multi_engine\"", "\"label_source\":\"exact\"")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"exact\":false", "\"exact\":true")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"engine_count\":2", "\"engine_count\":1")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"risk\":true", "\"risk\":false")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"risk_threshold\":4", "\"risk_threshold\":3")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"confidence\":", "\"confidence\":2,\"x\":")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"criterion\":\"teacher_regret:v1\"", "\"criterion\":\"other\"")); });
    expect_invalid([&] { (void)defensive_label_row_from_json(good + " x"); });
    expect_invalid([&] { (void)defensive_label_row_from_json("[]"); });
    expect_invalid([&] { (void)defensive_label_row_from_json(replace("\"move\":{\"row\":0,\"col\":0}", "\"move\":{\"row\":9,\"col\":0}")); });
}

}  // namespace

int main() {
    test_thresholds_per_board_size();
    test_source_mapping();
    test_exact_label_rows();
    test_multi_engine_provenance_and_confidence();
    test_single_engine_drops_dispersion();
    test_skip_and_clamp();
    test_rejects_inconsistent_labels();
    test_each_board_size_round_trip();
    test_json_rejects_tampering();
    return 0;
}
