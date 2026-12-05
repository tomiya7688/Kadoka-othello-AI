#include "kadoka_othello/empty_region.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace kadoka::othello::region {
namespace {

// 盤面の一辺（この実装は 8x8 専用）
constexpr std::size_t kSide = 8;

// 4 近傍の方向（斜めは含めない）
constexpr std::array<std::pair<int, int>, 4> kOrthogonalDirections{{
    {-1, 0},
    {1, 0},
    {0, -1},
    {0, 1},
}};

/*
{
  "責務": { "square_index": "マスを 0 から 63 の添字へ変換する（行優先）" },
  "引数": { "position": "変換するマス（盤面内であること）" },
  "戻り値": { "size_t": "row * 8 + col" },
  "副作用": "なし"
}
*/
std::size_t square_index(Position position) noexcept {
    return position.row * kSide + position.col;
}

/*
{
  "責務": { "validate_region_board": "分解に使う盤面が 8x8 で、全マスが有効な Cell であることを検査する" },
  "引数": { "board": "検査する盤面" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 8x8 でない時、または不正な Cell の値がある時" }
}
*/
void validate_region_board(const Board& board) {
    if (board.size() != kSide) {
        throw std::invalid_argument("empty_region: board must be 8x8");
    }
    for (std::size_t row = 0; row < kSide; ++row) {
        for (std::size_t col = 0; col < kSide; ++col) {
            const auto raw = static_cast<std::uint8_t>(board.at(Position{row, col}));
            if (raw > static_cast<std::uint8_t>(Cell::White)) {
                throw std::invalid_argument("empty_region: invalid cell value");
            }
        }
    }
}

/*
{
  "責務": { "is_corner": "マスが 4 隅の 1 つかを判定する" },
  "引数": { "position": "判定するマス" },
  "戻り値": { "bool": "隅なら true" },
  "副作用": "なし"
}
*/
bool is_corner(Position position) noexcept {
    const bool row_edge = position.row == 0 || position.row == kSide - 1;
    const bool col_edge = position.col == 0 || position.col == kSide - 1;
    return row_edge && col_edge;
}

}  // namespace

EmptyRegionMap decompose_empty_regions(const Board& board) {
    validate_region_board(board);

    EmptyRegionMap map;
    map.region_of.fill(-1);

    // 行優先の走査。最初に見つけた未割当の空きが、その領域の最小マスになる
    for (std::size_t row = 0; row < kSide; ++row) {
        for (std::size_t col = 0; col < kSide; ++col) {
            const Position start{row, col};
            if (board.at(start) != Cell::Empty || map.region_of[square_index(start)] >= 0) {
                continue;
            }

            EmptyRegion region;
            region.id = map.regions.size();
            const int id = static_cast<int>(region.id);

            // 4 近傍の幅優先探索（探索順は結果に影響しない。members は後で並べ直す）
            std::vector<Position> queue{start};
            map.region_of[square_index(start)] = id;
            for (std::size_t head = 0; head < queue.size(); ++head) {
                const Position current = queue[head];
                region.members.push_back(current);
                region.mask |= std::uint64_t{1} << square_index(current);
                for (const auto [dr, dc] : kOrthogonalDirections) {
                    const long long next_row = static_cast<long long>(current.row) + dr;
                    const long long next_col = static_cast<long long>(current.col) + dc;
                    if (next_row < 0 || next_col < 0 || next_row >= static_cast<long long>(kSide) ||
                        next_col >= static_cast<long long>(kSide)) {
                        continue;
                    }
                    const Position next{static_cast<std::size_t>(next_row), static_cast<std::size_t>(next_col)};
                    if (board.at(next) == Cell::Empty && map.region_of[square_index(next)] < 0) {
                        map.region_of[square_index(next)] = id;
                        queue.push_back(next);
                    }
                }
            }

            // members を行優先に並べ、size・parity・隅の metadata を決める
            std::sort(region.members.begin(), region.members.end(), [](Position lhs, Position rhs) {
                return lhs.row != rhs.row ? lhs.row < rhs.row : lhs.col < rhs.col;
            });
            region.size = region.members.size();
            region.parity = (region.size % 2 == 1) ? RegionParity::Odd : RegionParity::Even;
            region.contains_corner = std::any_of(region.members.begin(), region.members.end(), is_corner);

            if (region.parity == RegionParity::Odd) {
                map.odd_mask |= region.mask;
            } else {
                map.even_mask |= region.mask;
            }
            map.regions.push_back(std::move(region));
        }
    }
    return map;
}

int region_id_at(const EmptyRegionMap& map, Position position) noexcept {
    if (position.row >= kSide || position.col >= kSide) {
        return -1;
    }
    return map.region_of[square_index(position)];
}

std::size_t count_regions_by_parity(const EmptyRegionMap& map, RegionParity parity) noexcept {
    return static_cast<std::size_t>(std::count_if(
        map.regions.begin(), map.regions.end(),
        [parity](const EmptyRegion& region) { return region.parity == parity; }));
}

std::vector<std::size_t> sorted_region_sizes(const EmptyRegionMap& map) {
    std::vector<std::size_t> sizes;
    sizes.reserve(map.regions.size());
    for (const EmptyRegion& region : map.regions) {
        sizes.push_back(region.size);
    }
    std::sort(sizes.begin(), sizes.end());
    return sizes;
}

const char* to_string(RegionParity parity) noexcept {
    return parity == RegionParity::Odd ? "odd" : "even";
}

}  // namespace kadoka::othello::region
