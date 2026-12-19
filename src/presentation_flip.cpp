#include "kadoka_othello/presentation_flip.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

namespace kadoka::othello::presentation {

namespace {

// 盤の大きさが同じで、位置が盤の中にあることを確かめる
void require_same_board(const Board& before, const Board& after, Position placed) {
    if (before.size() != after.size()) {
        throw std::invalid_argument("反映の前後で盤の大きさが違います");
    }
    if (!before.in_bounds(placed)) {
        throw std::invalid_argument("石を置いた位置が盤の外です");
    }
}

// 2 つの位置を (行, 列) の昇順で比べる
bool position_less(Position lhs, Position rhs) noexcept {
    if (lhs.row != rhs.row) {
        return lhs.row < rhs.row;
    }
    return lhs.col < rhs.col;
}

}  // namespace

std::vector<Position> changed_squares(const Board& before, const Board& after, Position placed) {
    require_same_board(before, after, placed);
    std::vector<Position> changed;
    for (std::size_t row = 0; row < before.size(); ++row) {
        for (std::size_t col = 0; col < before.size(); ++col) {
            const Position square{row, col};
            // 置いた石は裏返りではないので含めない
            if (square == placed) {
                continue;
            }
            if (before.at(square) != after.at(square)) {
                changed.push_back(square);
            }
        }
    }
    return changed;
}

FlipSchedule build_flip_schedule(
    const Board& before,
    const Board& after,
    Position placed,
    double placement_time,
    double step) {
    require_same_board(before, after, placed);
    if (!(step > 0.0)) {
        throw std::invalid_argument("step は正の値が必要です");
    }
    if (!(placement_time >= 0.0 && placement_time <= 1.0)) {
        throw std::invalid_argument("placement_time は 0 から 1 の間が必要です");
    }

    FlipSchedule schedule;
    schedule.placed = placed;
    schedule.placement_time = placement_time;
    for (const Position square : changed_squares(before, after, placed)) {
        // 置いた位置からの差。直線上（縦・横・斜め）にある石だけを裏返せる
        const long dr = static_cast<long>(square.row) - static_cast<long>(placed.row);
        const long dc = static_cast<long>(square.col) - static_cast<long>(placed.col);
        const bool on_line = dr == 0 || dc == 0 || std::labs(dr) == std::labs(dc);
        if (!on_line) {
            throw std::invalid_argument("裏返る石が石を置いた位置から直線上にありません");
        }
        // 方向ごとに近い石から裏返る。距離は縦横斜めの歩数（同じ方向の中の順番になる）
        const long distance = std::max(std::labs(dr), std::labs(dc));
        const double time = placement_time + step * static_cast<double>(distance);
        if (time > 1.0) {
            throw std::invalid_argument("裏返りの時刻が 1 を超えます。step を小さくしてください");
        }
        schedule.flips.push_back(FlipKey{square, time});
    }
    // 時刻の昇順。同じ時刻は行・列の昇順で、決定的な順序にする
    std::sort(schedule.flips.begin(), schedule.flips.end(), [](const FlipKey& lhs, const FlipKey& rhs) {
        if (lhs.time != rhs.time) {
            return lhs.time < rhs.time;
        }
        return position_less(lhs.square, rhs.square);
    });
    return schedule;
}

}  // namespace kadoka::othello::presentation
