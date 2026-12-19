#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>

#include "kadoka_othello/presentation_motion.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// 2 つの座標が十分近いか
bool near(double a, double b) {
    return std::fabs(a - b) < 1e-12;
}

// 石を置くキーフレームが対象マスの中心と一致する（6・8・10 の盤で位置ずれなし）（#132）
void test_placement_aligns_with_target_cell_for_each_size() {
    const std::size_t sizes[] = {6, 8, 10};
    for (const std::size_t size : sizes) {
        for (std::size_t row = 0; row < size; row += size - 1) {
            for (std::size_t col = 0; col < size; col += size - 1) {
                const Position target{row, col};
                const PlacementMotion motion =
                    build_placement_motion(Player::Black, "kadoka", target, size, MotionProfile{});
                const MotionKey& placed = motion.keys[motion.placement_index];
                const MotionKey center = cell_center(target, size);
                KADOKA_REQUIRE(near(placed.x, center.x));
                KADOKA_REQUIRE(near(placed.y, center.y));
            }
        }
    }
}

// 盤の大きさに依らず、対象マスの中心は盤の内側（0 から 1 の間）（#132）
void test_cell_center_is_normalized_inside_board() {
    const MotionKey corner = cell_center(Position{0, 0}, 10);
    KADOKA_REQUIRE(near(corner.x, 0.05) && near(corner.y, 0.05));
    const MotionKey far = cell_center(Position{5, 7}, 8);
    KADOKA_REQUIRE(far.x > 0.0 && far.x < 1.0 && far.y > 0.0 && far.y < 1.0);
    KADOKA_REQUIRE(near(far.x, 7.5 / 8.0) && near(far.y, 5.5 / 8.0));
}

// 黒は盤の左外、白は盤の右外から出る（待機位置）（#132）
void test_waiting_positions_are_outside_the_board_by_side() {
    const MotionKey black = waiting_position(Player::Black);
    const MotionKey white = waiting_position(Player::White);
    KADOKA_REQUIRE(black.x < 0.0);
    KADOKA_REQUIRE(white.x > 1.0);
    KADOKA_REQUIRE(near(black.y, 0.5) && near(white.y, 0.5));
}

// キーフレームは待機位置で始まり、待機位置へ戻って終わり、時刻は昇順（#132）
void test_motion_starts_and_ends_at_waiting_position_in_order() {
    const PlacementMotion motion =
        build_placement_motion(Player::White, "maru", Position{2, 3}, 8, MotionProfile{});
    KADOKA_REQUIRE(motion.keys.size() == 5);
    KADOKA_REQUIRE(near(motion.keys.front().time, 0.0));
    KADOKA_REQUIRE(near(motion.keys.back().time, 1.0));
    KADOKA_REQUIRE(near(motion.keys.front().x, waiting_position(Player::White).x));
    KADOKA_REQUIRE(near(motion.keys.back().x, waiting_position(Player::White).x));
    for (std::size_t i = 1; i < motion.keys.size(); ++i) {
        KADOKA_REQUIRE(motion.keys[i - 1].time < motion.keys[i].time);
    }
    KADOKA_REQUIRE(motion.placement_index == 2);
    KADOKA_REQUIRE(near(motion.keys[motion.placement_index].time, MotionProfile{}.placement));
    KADOKA_REQUIRE(motion.character == "maru");
}

// 基本モーションを差し替えても、置く位置は変わらず、時刻だけが変わる（キャラクター別の差し替え）（#132）
void test_profile_swap_changes_timing_not_position() {
    MotionProfile slow;
    slow.enter_end = 0.5;
    slow.placement = 0.7;
    slow.leave_start = 0.85;
    const Position target{4, 4};
    const PlacementMotion base = build_placement_motion(Player::Black, "kadoka", target, 10, MotionProfile{});
    const PlacementMotion other = build_placement_motion(Player::Black, "kadoka", target, 10, slow);
    KADOKA_REQUIRE(near(base.keys[base.placement_index].x, other.keys[other.placement_index].x));
    KADOKA_REQUIRE(near(base.keys[base.placement_index].y, other.keys[other.placement_index].y));
    KADOKA_REQUIRE(!near(base.keys[base.placement_index].time, other.keys[other.placement_index].time));
}

// 不正な入力は例外で拒否する（盤の外・盤の大きさ 0・時刻の順序違い）（#132）
void test_invalid_inputs_are_refused() {
    bool rejected = false;
    try {
        static_cast<void>(cell_center(Position{8, 0}, 8));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    rejected = false;
    try {
        static_cast<void>(cell_center(Position{0, 0}, 0));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    MotionProfile bad;
    bad.placement = 0.9;  // leave_start 0.75 より後になっている
    rejected = false;
    try {
        static_cast<void>(build_placement_motion(Player::Black, "kadoka", Position{0, 0}, 8, bad));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

}  // namespace

int main() {
    try {
        test_placement_aligns_with_target_cell_for_each_size();
        test_cell_center_is_normalized_inside_board();
        test_waiting_positions_are_outside_the_board_by_side();
        test_motion_starts_and_ends_at_waiting_position_in_order();
        test_profile_swap_changes_timing_not_position();
        test_invalid_inputs_are_refused();
        std::cout << "presentation motion tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
