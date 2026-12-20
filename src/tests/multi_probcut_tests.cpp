#include "kadoka_othello/multi_probcut.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/strong_search.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
namespace mp = kadoka::othello::multi_probcut;
namespace pc = kadoka::othello::probcut;

namespace {

// 同じ盤面と手番か（セルを全部比べる）
bool same_position(const mp::SyntheticPosition& lhs, const mp::SyntheticPosition& rhs) {
    if (lhs.side != rhs.side || lhs.board.size() != rhs.board.size()) return false;
    for (std::size_t row = 0; row < lhs.board.size(); ++row) {
        for (std::size_t col = 0; col < lhs.board.size(); ++col) {
            if (lhs.board.at(Position{row, col}) != rhs.board.at(Position{row, col})) return false;
        }
    }
    return true;
}

// 既定の校正の検査用の固定の種（校正の種とは別にし、保留データとして使う）
constexpr std::uint64_t kHoldoutSeed = 0x5EED162ULL;

// 既定で無効なら、有効化していない設定の探索は従来の探索と同じ結果と同じノード数になる
void test_default_config_is_disabled_and_changes_nothing() {
    const pc::ProbCutConfig defaults;
    KADOKA_REQUIRE(!defaults.enabled);
    KADOKA_REQUIRE(defaults.entries.empty());

    const auto positions = mp::make_synthetic_positions(6, kHoldoutSeed);
    KADOKA_REQUIRE(positions.size() == 6);
    for (const auto& position : positions) {
        const auto off = mp::search_root_probcut(position.board, position.side, 4, nullptr, nullptr);
        const auto disabled = mp::search_root_probcut(position.board, position.side, 4, &defaults, nullptr);
        KADOKA_REQUIRE(off.has_move && disabled.has_move);
        KADOKA_REQUIRE(off.best_move == disabled.best_move);
        KADOKA_REQUIRE(off.value == disabled.value);
        KADOKA_REQUIRE(off.nodes == disabled.nodes);
    }
}

// 合成局面の生成は決定的で、終局の局面を含まない
void test_synthetic_positions_are_deterministic() {
    const auto first = mp::make_synthetic_positions(12, kHoldoutSeed);
    const auto second = mp::make_synthetic_positions(12, kHoldoutSeed);
    KADOKA_REQUIRE(first.size() == 12);
    KADOKA_REQUIRE(second.size() == first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        KADOKA_REQUIRE(same_position(first[i], second[i]));
        KADOKA_REQUIRE(rules::has_legal_move(first[i].board, first[i].side) ||
            rules::has_legal_move(first[i].board, opponent(first[i].side)));
    }
}

// 既定の校正は決定的で、有効な組を持ち、傾きは正・sigma は有限の非負
void test_default_calibration_is_valid_and_deterministic() {
    const auto& entries = mp::default_calibration();
    KADOKA_REQUIRE(entries.size() == 2);
    for (const auto& entry : entries) {
        KADOKA_REQUIRE(entry.valid);
        KADOKA_REQUIRE(entry.deep_depth == entry.shallow_depth + 2);
        KADOKA_REQUIRE(entry.slope > 0.0);
        KADOKA_REQUIRE(entry.sigma >= 0.0);
        KADOKA_REQUIRE(entry.train_samples >= 16);
        KADOKA_REQUIRE(entry.validation_samples >= 1);
    }
    // 静的に保存されるので、2回目の呼び出しは同じ要素を返す
    const auto& again = mp::default_calibration();
    KADOKA_REQUIRE(&again == &entries);
    KADOKA_REQUIRE(again[0].slope == entries[0].slope);
    KADOKA_REQUIRE(again[1].sigma == entries[1].sigma);
}

// 有効な MPC でも、根は合法手を返し、最善手は合法手の中にある
void test_enabled_probcut_returns_legal_move() {
    const auto config = mp::enabled_default_config();
    KADOKA_REQUIRE(config.enabled);
    const auto positions = mp::make_synthetic_positions(8, kHoldoutSeed);
    for (const auto& position : positions) {
        const auto legal = rules::legal_moves(position.board, position.side);
        const auto result = mp::search_root_probcut(position.board, position.side, 5, &config, nullptr);
        KADOKA_REQUIRE(result.has_move);
        bool found = false;
        for (const Position move : legal) found = found || move == result.best_move;
        KADOKA_REQUIRE(found);
    }
}

// 校正の無い深さ（根の深さ 2 は子が深さ 1 で、組の深さ 4・5 に当たらない）では、有効でも結果は変わらない
void test_no_calibrated_depth_means_no_change() {
    const auto config = mp::enabled_default_config();
    const auto positions = mp::make_synthetic_positions(6, kHoldoutSeed);
    for (const auto& position : positions) {
        pc::ProbCutStats stats;
        const auto off = mp::search_root_probcut(position.board, position.side, 2, nullptr, nullptr);
        const auto on = mp::search_root_probcut(position.board, position.side, 2, &config, &stats);
        KADOKA_REQUIRE(off.best_move == on.best_move);
        KADOKA_REQUIRE(off.value == on.value);
        KADOKA_REQUIRE(off.nodes == on.nodes);
        KADOKA_REQUIRE(stats.attempted == 0);
    }
}

// 終盤の扱い（min_empties）と窓の上限（value_limit）の安全条件を満たす時は、切りを試さない
void test_safety_guards_block_cuts() {
    auto config = mp::enabled_default_config();
    config.min_empties = 100;  // どの局面も終盤扱い
    const auto positions = mp::make_synthetic_positions(6, kHoldoutSeed);
    for (const auto& position : positions) {
        pc::ProbCutStats stats;
        const auto off = mp::search_root_probcut(position.board, position.side, 5, nullptr, nullptr);
        const auto on = mp::search_root_probcut(position.board, position.side, 5, &config, &stats);
        KADOKA_REQUIRE(stats.attempted == 0);
        KADOKA_REQUIRE(off.nodes == on.nodes);
        KADOKA_REQUIRE(off.value == on.value);
        KADOKA_REQUIRE(off.best_move == on.best_move);
    }
}

// 根の深さ 6 では、子の深さ 4 の節に窓の狭まった探索が届き、MPC の判定が実際に働く（試行と採用が出る）
void test_enabled_probcut_engages_at_depth_six() {
    const auto config = mp::enabled_default_config();
    const auto positions = mp::make_synthetic_positions(8, kHoldoutSeed);
    pc::ProbCutStats total;
    for (const auto& position : positions) {
        pc::ProbCutStats stats;
        const auto on = mp::search_root_probcut(position.board, position.side, 6, &config, &stats);
        KADOKA_REQUIRE(on.has_move);
        total.attempted += stats.attempted;
        total.accepted += stats.accepted;
    }
    KADOKA_REQUIRE(total.attempted > 0);
    KADOKA_REQUIRE(total.accepted > 0);
    KADOKA_REQUIRE(total.accepted <= total.attempted * 2);
}

// 監査モードでは、採用候補をすべて深い探索で照合する（verified == accepted）
void test_audit_verifies_every_candidate_when_stride_is_one() {
    auto config = mp::enabled_default_config();
    config.audit_stride = 1;
    const auto positions = mp::make_synthetic_positions(8, kHoldoutSeed);
    const auto rows = mp::run_probcut_experiment(positions, 5, config);
    const auto summary = mp::summarize_probcut_experiment(rows);
    KADOKA_REQUIRE(summary.positions == positions.size());
    KADOKA_REQUIRE(summary.stats_total.verified == summary.stats_total.accepted);
    KADOKA_REQUIRE(summary.stats_total.false_cut <= summary.stats_total.verified);
}

// 実験の集計が行と一致し、ノード数の比が定義どおり
void test_experiment_summary_matches_rows() {
    const auto config = mp::enabled_default_config();
    const auto positions = mp::make_synthetic_positions(8, kHoldoutSeed);
    const auto rows = mp::run_probcut_experiment(positions, 5, config);
    KADOKA_REQUIRE(rows.size() == positions.size());
    const auto summary = mp::summarize_probcut_experiment(rows);
    std::uint64_t off_total = 0;
    std::uint64_t on_total = 0;
    std::size_t same_move = 0;
    for (const auto& row : rows) {
        off_total += row.off_nodes;
        on_total += row.on_nodes;
        if (row.same_move) ++same_move;
    }
    KADOKA_REQUIRE(summary.off_nodes_total == off_total);
    KADOKA_REQUIRE(summary.on_nodes_total == on_total);
    KADOKA_REQUIRE(summary.same_move_count == same_move);
    KADOKA_REQUIRE(summary.node_ratio == static_cast<double>(on_total) / static_cast<double>(off_total));
}

}  // namespace

int main() {
    test_default_config_is_disabled_and_changes_nothing();
    test_synthetic_positions_are_deterministic();
    test_default_calibration_is_valid_and_deterministic();
    test_enabled_probcut_returns_legal_move();
    test_no_calibrated_depth_means_no_change();
    test_safety_guards_block_cuts();
    test_enabled_probcut_engages_at_depth_six();
    test_audit_verifies_every_candidate_when_stride_is_one();
    test_experiment_summary_matches_rows();
    return 0;
}
