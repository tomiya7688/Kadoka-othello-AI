#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace kadoka::othello {

// 盤面の一辺の下限（偶数のみ受理）
inline constexpr std::size_t kBoardSizeMin = 4;
// 盤面の一辺の上限。二乗のマス数を確実に小さく保つための明示上限
inline constexpr std::size_t kBoardSizeMax = 32;

/*
{
  "責務": { "is_valid_board_size": "盤面の一辺が偶数かつ下限以上上限以下かを確かめる" },
  "処理": [
    "値が kBoardSizeMin 以上 kBoardSizeMax 以下か確かめる",
    "値が偶数か確かめる"
  ],
  "引数": { "size": "確かめる盤面の一辺（JSON 由来の値も含め uint64 で受ける）" },
  "戻り値": { "bool": "受理できる盤面の一辺なら true" },
  "補足": [
    "uint64 で受けるため、size_t へ変換する前に範囲外の値を弾ける",
    "乗算は行わないので、この関数は overflow しない"
  ]
}
*/
inline bool is_valid_board_size(std::uint64_t size) noexcept {
    // 範囲外（下限未満・上限超過）は受理しない
    if (size < kBoardSizeMin || size > kBoardSizeMax) {
        return false;
    }
    // 盤面は偶数の一辺だけを受理する
    return size % 2 == 0;
}

/*
{
  "責務": { "square_cell_count": "盤面の一辺からマス数（一辺の二乗）を、範囲を確かめてから求める" },
  "処理": [
    "盤面の一辺が受理できる値か確かめる。受理できなければ例外にする",
    "上限の範囲内なので、二乗の乗算は overflow しない"
  ],
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "size_t": "マス数（size の二乗）" },
  "エラー": { "invalid_argument": "盤面の一辺が偶数の範囲（kBoardSizeMin 以上 kBoardSizeMax 以下）の外、または奇数" },
  "補足": [
    "vector の確保や長さの比較より前に呼ぶ",
    "乗算の前に範囲を確かめるので、size * size の overflow を起こさない"
  ]
}
*/
inline std::size_t square_cell_count(std::size_t size) {
    if (!is_valid_board_size(size)) {
        throw std::invalid_argument("board size must be an even number between 4 and 32");
    }
    // 範囲確認済みなので乗算は安全
    return size * size;
}

/*
{
  "責務": { "saturating_square_cell_count": "noexcept の場面で、盤面の一辺の二乗を overflow せず求める" },
  "処理": [
    "一辺が 0 なら 0 を返す",
    "二乗が size_t の最大値を超えるなら最大値を返す（overflow させない）",
    "それ以外は二乗を返す"
  ],
  "引数": { "size": "盤面の一辺（範囲の検証はしない）" },
  "戻り値": { "size_t": "二乗の値。overflow する時は size_t の最大値" },
  "補足": [
    "例外を投げられない noexcept 関数向けの版",
    "最大値を返した時の値は意味を持たないため、呼び出し側で盤面の範囲を別に確かめる"
  ]
}
*/
inline std::size_t saturating_square_cell_count(std::size_t size) noexcept {
    // 0 で割る計算を避けるため先に判定する
    if (size == 0) {
        return 0;
    }
    // size * size が size_t を超えるかを、割り算で乗算の前に判定する
    if (size > std::numeric_limits<std::size_t>::max() / size) {
        return std::numeric_limits<std::size_t>::max();
    }
    return size * size;
}

}  // namespace kadoka::othello
