// 責任の割り当て（blame horizon 別ラベル・根拠・信頼度）のテスト。
// 合成の軌跡だけを使い、学習データは読まない。

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/blame_assignment.hpp"
#include "kadoka_othello/defensive_label.hpp"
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
  "責務": { "make_ply": "合成の1手（手数・評価・代替手の評価）を作る。座標は行だけ変えて盤内に置く" },
  "引数": { "ply": "手数", "eval_after": "着手後の評価", "best_alternative": "代替手の評価（空なら無し）" },
  "戻り値": { "BlameTrajectoryPly": "合成の1手" }
}
*/
BlameTrajectoryPly make_ply(std::size_t ply, double eval_after, std::optional<double> best_alternative) {
    BlameTrajectoryPly p;
    p.ply = ply;
    p.move = Position{ply % 4, 0};
    p.eval_after = eval_after;
    p.best_alternative_eval = best_alternative;
    return p;
}

/*
{
  "責務": { "make_trajectory": "合成の軌跡を作る。ルート評価は 0 とする" },
  "引数": { "board_size": "盤面の一辺", "quality": "評価の品質", "exact": "完全読みか", "plies": "手の列" },
  "戻り値": { "BlameTrajectory": "合成の軌跡" }
}
*/
BlameTrajectory make_trajectory(std::size_t board_size, TeacherQuality quality, bool exact,
                                std::vector<BlameTrajectoryPly> plies) {
    BlameTrajectory t;
    t.trajectory_id = "synthetic-blame-trajectory";
    t.board_size = board_size;
    t.quality = quality;
    t.exact = exact;
    t.root_eval = 0.0;
    t.plies = std::move(plies);
    return t;
}

/*
{
  "責務": { "standard_plies": "8x8 の合成の軌跡の手の列。手数 4 で評価が -20 になり崩壊する（閾値 16）。代替手の評価を付けるか選べる" },
  "引数": { "with_alternatives": "代替手の評価を付けるか" },
  "戻り値": { "vector<BlameTrajectoryPly>": "手の列（手数 0〜5）" }
}
*/
std::vector<BlameTrajectoryPly> standard_plies(bool with_alternatives) {
    auto alt = [&](std::optional<double> value) {
        return with_alternatives ? value : std::nullopt;
    };
    return {
        make_ply(0, 0.0, alt(0.0)),
        make_ply(1, -2.0, alt(-2.0)),
        make_ply(2, -6.0, alt(-4.0)),
        make_ply(3, -12.0, alt(-10.0)),
        make_ply(4, -20.0, alt(-18.0)),
        make_ply(5, -25.0, alt(-24.0)),
    };
}

/*
{
  "責務": { "find_row": "軌跡の手（手数）と blame horizon に対応する行を探す" },
  "引数": { "build": "作った責任ラベル", "ply": "手数", "horizon": "blame horizon" },
  "戻り値": { "optional<BlameLabelRow>": "見つかった行（無ければ空）" }
}
*/
std::optional<BlameLabelRow> find_row(const BlameBuild& build, std::size_t ply, std::size_t horizon) {
    for (const BlameLabelRow& row : build.rows) {
        if (row.ply == ply && row.blame_horizon == horizon) {
            return row;
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "test_horizon_rows_and_blame_values": "崩壊の手（手数4）から blame horizon 1〜4 の行を作り、行数・責任の値・深さを確かめる（手数0は枠外）" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_horizon_rows_and_blame_values() {
    const BlameTrajectory t = make_trajectory(8, TeacherQuality::T0Exact, true, standard_plies(true));
    const BlameBuild build = build_blame_labels(t);

    KADOKA_REQUIRE(build.collapse_ply.has_value());
    KADOKA_REQUIRE(*build.collapse_ply == 4);
    // 手数 1〜4 が枠内（深さ 4・3・2・1）。行数は 1 + 2 + 3 + 4 = 10
    KADOKA_REQUIRE(build.rows.size() == 10);
    KADOKA_REQUIRE(!find_row(build, 0, 1).has_value());

    // 崩壊の手（手数 4）は深さ 1 で、全 horizon に行がある。regret 2、severity 2/16、blame は深さで割る
    for (std::size_t h = 1; h <= kBlameHorizonMax; ++h) {
        const auto row = find_row(build, 4, h);
        KADOKA_REQUIRE(row.has_value());
        KADOKA_REQUIRE(row->punishment_depth == 1);
        KADOKA_REQUIRE(std::abs(row->regret - 2.0) < 1e-12);
        KADOKA_REQUIRE(std::abs(row->severity - 2.0 / 16.0) < 1e-12);
        KADOKA_REQUIRE(std::abs(row->blame - 2.0 / 16.0) < 1e-12);
    }

    // 手数 3 は深さ 2。horizon 1 には入らず、2 以上に行がある。blame は severity を 2 で割る
    KADOKA_REQUIRE(!find_row(build, 3, 1).has_value());
    for (std::size_t h = 2; h <= kBlameHorizonMax; ++h) {
        const auto row = find_row(build, 3, h);
        KADOKA_REQUIRE(row.has_value());
        KADOKA_REQUIRE(row->punishment_depth == 2);
        KADOKA_REQUIRE(std::abs(row->blame - (2.0 / 16.0) / 2.0) < 1e-12);
    }

    // 手数 1 は深さ 4。horizon 4 の1行だけ
    KADOKA_REQUIRE(find_row(build, 1, 4).has_value());
    KADOKA_REQUIRE(!find_row(build, 1, 3).has_value());
    KADOKA_REQUIRE(find_row(build, 1, 4)->blame == 0.0);
}

/*
{
  "責務": { "test_provenance_and_confidence_by_basis": "完全読みの ground truth・反実仮想・差分の近似で、根拠・出所・信頼度が変わることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_provenance_and_confidence_by_basis() {
    // 完全読み（T0・exact）: ground truth。信頼度は T0 の基準値 1.0
    const BlameBuild exact_build =
        build_blame_labels(make_trajectory(8, TeacherQuality::T0Exact, true, standard_plies(true)));
    for (const BlameLabelRow& row : exact_build.rows) {
        KADOKA_REQUIRE(row.basis == BlameBasis::Exact);
        KADOKA_REQUIRE(row.exact);
        KADOKA_REQUIRE(row.label_source == DefensiveLabelSource::Exact);
        KADOKA_REQUIRE(row.confidence == kDefensiveConfidenceT0);
    }

    // 探索の反実仮想（T2・exact なし）: 信頼度は T2 の基準値
    const BlameBuild counterfactual_build =
        build_blame_labels(make_trajectory(8, TeacherQuality::T2StrongEnsemble, false, standard_plies(true)));
    for (const BlameLabelRow& row : counterfactual_build.rows) {
        KADOKA_REQUIRE(row.basis == BlameBasis::Counterfactual);
        KADOKA_REQUIRE(!row.exact);
        KADOKA_REQUIRE(row.label_source == DefensiveLabelSource::MultiEngine);
        KADOKA_REQUIRE(row.confidence == kDefensiveConfidenceT2);
    }

    // 代替手が無い（差分の近似）: 信頼度は基準値に係数を掛けたもの。regret は前後の悪化分
    const BlameBuild proxy_build =
        build_blame_labels(make_trajectory(8, TeacherQuality::T2StrongEnsemble, false, standard_plies(false)));
    KADOKA_REQUIRE(proxy_build.collapse_ply.has_value() && *proxy_build.collapse_ply == 4);
    for (const BlameLabelRow& row : proxy_build.rows) {
        KADOKA_REQUIRE(row.basis == BlameBasis::DeltaProxy);
        KADOKA_REQUIRE(std::abs(row.confidence - kDefensiveConfidenceT2 * kBlameProxyConfidenceFactor) < 1e-12);
    }
    // 崩壊の手（手数 4）の差分は -12 から -20 への 8
    const auto collapse_row = find_row(proxy_build, 4, 1);
    KADOKA_REQUIRE(collapse_row.has_value());
    KADOKA_REQUIRE(std::abs(collapse_row->regret - 8.0) < 1e-12);
    KADOKA_REQUIRE(std::abs(collapse_row->severity - 0.5) < 1e-12);

    KADOKA_REQUIRE(blame_basis_name(BlameBasis::Exact) == "exact");
    KADOKA_REQUIRE(blame_basis_name(BlameBasis::Counterfactual) == "counterfactual");
    KADOKA_REQUIRE(blame_basis_name(BlameBasis::DeltaProxy) == "delta_proxy");
}

/*
{
  "責務": { "test_no_collapse_gives_no_rows": "崩壊が無い軌跡からは行を作らないことを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_no_collapse_gives_no_rows() {
    std::vector<BlameTrajectoryPly> plies = {make_ply(0, -1.0, -1.0), make_ply(1, -3.0, -2.0), make_ply(2, -5.0, -4.0)};
    const BlameBuild build = build_blame_labels(make_trajectory(8, TeacherQuality::T1StrongDeterministic, false, plies));
    KADOKA_REQUIRE(!build.collapse_ply.has_value());
    KADOKA_REQUIRE(build.rows.empty());
}

/*
{
  "責務": { "test_each_board_size_fixture": "6・8・10 のそれぞれで、閾値の定義どおりに崩壊の手が決まり、行が作れることを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_each_board_size_fixture() {
    for (const std::size_t size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const double collapse = defensive_label_thresholds(size).collapse;
        // 手数 1 で崩壊の閾値ちょうどまで下がる。手数 0 は崩壊しない
        std::vector<BlameTrajectoryPly> plies = {make_ply(0, -1.0, -1.0), make_ply(1, -collapse, -collapse + 1.0)};
        const BlameBuild build = build_blame_labels(make_trajectory(size, TeacherQuality::T3SingleEngine, false, plies));
        KADOKA_REQUIRE(build.collapse_ply.has_value() && *build.collapse_ply == 1);
        KADOKA_REQUIRE(find_row(build, 1, 1).has_value());
        // 代替手の評価を付けているので反実仮想の根拠。T3 の基準値のまま
        KADOKA_REQUIRE(find_row(build, 1, 1)->basis == BlameBasis::Counterfactual);
        KADOKA_REQUIRE(find_row(build, 1, 1)->confidence == kDefensiveConfidenceT3);
        for (const BlameLabelRow& row : build.rows) {
            KADOKA_REQUIRE(row.severity >= 0.0 && row.severity <= 1.0);
            KADOKA_REQUIRE(row.blame >= 0.0 && row.blame <= 1.0);
            KADOKA_REQUIRE(row.confidence >= 0.0 && row.confidence <= 1.0);
        }
    }
}

/*
{
  "責務": { "test_rejects_invalid_trajectories": "盤面サイズ・品質・exact の対応・手数の連続・座標・有限性の違反を拒否することを確かめる" },
  "副作用": "期待どおりでなければテストを失敗させる"
}
*/
void test_rejects_invalid_trajectories() {
    expect_invalid([] {
        (void)build_blame_labels(make_trajectory(7, TeacherQuality::T0Exact, true, standard_plies(true)));
    });
    expect_invalid([] {
        (void)build_blame_labels(make_trajectory(8, TeacherQuality::T4OutcomeOnly, false, standard_plies(true)));
    });
    expect_invalid([] {
        (void)build_blame_labels(make_trajectory(8, TeacherQuality::T2StrongEnsemble, true, standard_plies(true)));
    });

    auto gap = standard_plies(true);
    gap[3].ply = 7;
    expect_invalid([&] { (void)build_blame_labels(make_trajectory(8, TeacherQuality::T0Exact, true, gap)); });

    auto outside = standard_plies(true);
    outside[2].move = Position{8, 0};
    expect_invalid([&] { (void)build_blame_labels(make_trajectory(8, TeacherQuality::T0Exact, true, outside)); });

    auto nan_eval = standard_plies(true);
    nan_eval[1].eval_after = std::numeric_limits<double>::quiet_NaN();
    expect_invalid([&] { (void)build_blame_labels(make_trajectory(8, TeacherQuality::T0Exact, true, nan_eval)); });

    auto inf_alt = standard_plies(true);
    inf_alt[2].best_alternative_eval = std::numeric_limits<double>::infinity();
    expect_invalid([&] { (void)build_blame_labels(make_trajectory(8, TeacherQuality::T0Exact, true, inf_alt)); });
}

}  // namespace

int main() {
    test_horizon_rows_and_blame_values();
    test_provenance_and_confidence_by_basis();
    test_no_collapse_gives_no_rows();
    test_each_board_size_fixture();
    test_rejects_invalid_trajectories();
    return 0;
}
