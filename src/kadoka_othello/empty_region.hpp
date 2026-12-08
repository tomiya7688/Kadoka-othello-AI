#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::region {

// 空き領域の偶奇。領域の空きマス数が奇数なら Odd、偶数なら Even
enum class RegionParity : std::uint8_t {
    Odd,
    Even,
};

/*
{
  "責務": { "EmptyRegion": "上下左右の 4 近傍でつながった空きマスの 1 領域を保持する（斜めだけで接する空きは別領域）" },
  "フィールド": {
    "id": "領域の識別子。行優先で最初に現れる空きマスの順に 0 から振る（決定的）",
    "size": "領域の空きマス数（members の数と一致する）",
    "parity": "size の偶奇（size が奇数なら Odd）",
    "members": "領域に属する空きマス。行優先の昇順",
    "mask": "領域に属するマスの bit 集合。bit 番号は row * 8 + col",
    "contains_corner": "領域が隅のマスを含むか（metadata。優先度は決めない）"
  },
  "補足": ["8x8 盤面だけを扱う。石の色は見ず、空きか否かだけで分ける"]
}
*/
struct EmptyRegion {
    std::size_t id{0};
    std::size_t size{0};
    RegionParity parity{RegionParity::Even};
    std::vector<Position> members;
    std::uint64_t mask{0};
    bool contains_corner{false};
};

/*
{
  "責務": { "EmptyRegionMap": "盤面の全空き領域と、マスから領域 id への対応を保持する" },
  "フィールド": {
    "regions": "領域の一覧。添字は id と一致する",
    "region_of": "マスの添字（row * 8 + col）から領域 id を引く表。空きでないマスは -1",
    "odd_mask": "奇数の領域に属するマスの bit 集合",
    "even_mask": "偶数の領域に属するマスの bit 集合"
  },
  "補足": ["8x8 盤面専用。kSquareCount は 64 である"]
}
*/
struct EmptyRegionMap {
    static constexpr std::size_t kSquareCount = 64;

    std::vector<EmptyRegion> regions;
    std::array<int, kSquareCount> region_of{};
    std::uint64_t odd_mask{0};
    std::uint64_t even_mask{0};
};

/*
{
  "責務": { "decompose_empty_regions": "盤面の空きマスを 4 近傍の連結成分（領域）に分ける（#394 の raw decomposition 相当）" },
  "処理": [
    "盤面が 8x8 で、全マスが有効な Cell であることを確認する",
    "行優先で空きマスを走査し、未割当の空きから 4 近傍の幅優先探索で領域を作る",
    "領域の id は発見順（行優先で最初のマスの順）で振る。同じ盤面からは必ず同じ id になる",
    "領域ごとに members を行優先で並べ、size・parity・mask・隅の有無を決める"
  ],
  "引数": { "board": "分解する盤面（8x8）" },
  "戻り値": { "EmptyRegionMap": "領域の一覧と対応表" },
  "副作用": "なし（board は変更しない）",
  "エラー": { "std::invalid_argument": "盤面が 8x8 でない時、または不正な Cell の値がある時" },
  "補足": ["空きマスが無い盤面では領域は 0 個になる"]
}
*/
[[nodiscard]] EmptyRegionMap decompose_empty_regions(const Board& board);

/*
{
  "責務": { "region_id_at": "マスが属する領域 id を返す" },
  "引数": {
    "map": "decompose_empty_regions の結果",
    "position": "調べるマス"
  },
  "戻り値": { "int": "領域 id。空きでないマス、または盤面の外は -1" },
  "副作用": "なし"
}
*/
[[nodiscard]] int region_id_at(const EmptyRegionMap& map, Position position) noexcept;

/*
{
  "責務": { "count_regions_by_parity": "指定した偶奇の領域数を数える" },
  "引数": {
    "map": "領域の対応表",
    "parity": "数える偶奇"
  },
  "戻り値": { "size_t": "その偶奇の領域の数" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::size_t count_regions_by_parity(const EmptyRegionMap& map, RegionParity parity) noexcept;

/*
{
  "責務": { "sorted_region_sizes": "領域の大きさを昇順に並べた列を返す（size histogram の元になる）" },
  "引数": { "map": "領域の対応表" },
  "戻り値": { "vector<size_t>": "各領域の size の昇順の列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::size_t> sorted_region_sizes(const EmptyRegionMap& map);

/*
{
  "責務": { "to_string": "偶奇を診断用の文字列にする" },
  "引数": { "parity": "変換する偶奇" },
  "戻り値": { "string_view": "odd または even" },
  "副作用": "なし"
}
*/
[[nodiscard]] const char* to_string(RegionParity parity) noexcept;

}  // namespace kadoka::othello::region
