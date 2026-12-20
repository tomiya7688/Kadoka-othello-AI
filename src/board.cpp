#include "kadoka_othello/board.hpp"

#include <algorithm>
#include <stdexcept>

namespace kadoka::othello {

/*
{
  "責務": { "Board": "一辺の長さを持つ正方形の盤面を、初期配置を置いた状態で作る" },
  "処理": [
    "一辺が受理できる値か検証する（vector の確保より前）",
    "検証済みの一辺からマス数を求め、空のマスで確保する",
    "初期配置を置く"
  ],
  "引数": { "size": "盤面の一辺（偶数・4 以上 32 以下）" },
  "副作用": { "cells_": "マス数ぶんの領域を確保し、空と初期配置で埋める" },
  "エラー": { "invalid_argument": "一辺が偶数の範囲外、または奇数" }
}
*/
Board::Board(std::size_t size)
    : size_(size) {
    // 確保前に寸法を検証し、乗算の overflow や巨大な確保を防ぐ
    validate_size(size_);
    cells_.assign(square_cell_count(size_), Cell::Empty);
    reset();
}

std::size_t Board::size() const noexcept {
    return size_;
}

bool Board::in_bounds(Position position) const noexcept {
    return position.row < size_ && position.col < size_;
}

Cell Board::at(Position position) const {
    return cells_.at(index(position));
}

std::size_t Board::count(Cell cell) const noexcept {
    return static_cast<std::size_t>(std::count(cells_.begin(), cells_.end(), cell));
}

bool Board::full() const noexcept {
    return std::none_of(cells_.begin(), cells_.end(), [](Cell cell) {
        return cell == Cell::Empty;
    });
}

void Board::set(Position position, Cell cell) {
    cells_.at(index(position)) = cell;
}

void Board::reset() {
    std::fill(cells_.begin(), cells_.end(), Cell::Empty);

    const std::size_t upper = (size_ / 2) - 1;
    const std::size_t lower = size_ / 2;

    set({upper, upper}, Cell::White);
    set({upper, lower}, Cell::Black);
    set({lower, upper}, Cell::Black);
    set({lower, lower}, Cell::White);
}

std::size_t Board::index(Position position) const {
    if (!in_bounds(position)) {
        throw std::out_of_range("board position is out of range");
    }
    return position.row * size_ + position.col;
}

void Board::validate_size(std::size_t size) const {
    // 受理条件は board_size.hpp の is_valid_board_size に一本化する
    if (!is_valid_board_size(size)) {
        throw std::invalid_argument("board size must be an even number between 4 and 32");
    }
}

}  // namespace kadoka::othello
