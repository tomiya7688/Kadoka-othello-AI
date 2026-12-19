#include "kadoka_othello/presentation_motion.hpp"

#include <stdexcept>
#include <utility>

namespace kadoka::othello::presentation {

MotionKey waiting_position(Player side) noexcept {
    // 黒（かどか）は盤の左外、白（まる）は盤の右外に待つ。縦は中央
    constexpr double kOffsetOutside = 0.15;
    MotionKey key;
    key.x = side == Player::Black ? -kOffsetOutside : 1.0 + kOffsetOutside;
    key.y = 0.5;
    key.time = 0.0;
    return key;
}

MotionKey cell_center(Position target, std::size_t board_size) {
    if (board_size == 0) {
        throw std::invalid_argument("board_size は 1 以上が必要です");
    }
    if (target.row >= board_size || target.col >= board_size) {
        throw std::invalid_argument("対象マスが盤の外です");
    }
    MotionKey key;
    key.x = (static_cast<double>(target.col) + 0.5) / static_cast<double>(board_size);
    key.y = (static_cast<double>(target.row) + 0.5) / static_cast<double>(board_size);
    key.time = 0.0;
    return key;
}

PlacementMotion build_placement_motion(
    Player side,
    const CharacterId& character,
    Position target,
    std::size_t board_size,
    const MotionProfile& profile) {
    // 時刻の順序が崩れると、石を置く前に退場するなどの破綻が起きるので拒否する
    if (!(0.0 < profile.enter_end && profile.enter_end < profile.placement && profile.placement < profile.leave_start &&
          profile.leave_start < 1.0)) {
        throw std::invalid_argument("MotionProfile の時刻の順序が正しくありません");
    }
    const MotionKey center = cell_center(target, board_size);
    const MotionKey waiting = waiting_position(side);

    PlacementMotion motion;
    motion.character = character;
    motion.keys.push_back(waiting);

    // 対象マスの上まで移動して構える
    MotionKey hover = center;
    hover.y -= profile.hover_height;
    hover.time = profile.enter_end;
    motion.keys.push_back(hover);

    // 石を置く同期点。対象マスの中心へ降りる
    MotionKey placement = center;
    placement.time = profile.placement;
    motion.placement_index = motion.keys.size();
    motion.keys.push_back(placement);

    // 退場は対象マスの上へ戻ることから始め、待機位置で終える
    MotionKey leave = center;
    leave.y -= profile.hover_height;
    leave.time = profile.leave_start;
    motion.keys.push_back(leave);

    MotionKey back = waiting;
    back.time = 1.0;
    motion.keys.push_back(back);
    return motion;
}

}  // namespace kadoka::othello::presentation
