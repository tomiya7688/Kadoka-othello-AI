#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "OpeningSet": "リーグの対局に使う開始手順の集合（版つきの成果物）（#392）" },
  "フィールド": {
    "name": "集合の名前。空は不可",
    "version": "集合の版。1 以上",
    "openings": "開始手順の並び。各手順は黒から交互に打つ合法手の列（パスは含まない）"
  }
}
*/
struct OpeningSet {
    std::string name;
    std::size_t version{1};
    std::vector<std::vector<Position>> openings;
};

/*
{
  "責務": { "validate_opening_set": "開始手順が、盤面の大きさの中で全て合法に打てることを確かめる（#392・no illegal/unreachable opening）" },
  "処理": [
    "名前と版が正しいこと、盤面の大きさが 6・8・10 のいずれかであること",
    "各手順を初期局面から黒番で始め、手番を交互にして打つ。途中で合法でない手、またはパスが必要な手順は拒否する"
  ],
  "引数": {
    "set": "確かめる開始手順の集合",
    "board_size": "盤面の一辺"
  },
  "エラー": { "invalid_argument": "名前・版が不正、盤面が対応しない、または合法でない手順がある時（どの手順かを含む）" }
}
*/
void validate_opening_set(const OpeningSet& set, std::size_t board_size);

/*
{
  "責務": { "opening_set_fingerprint": "開始手順の集合の内容から fingerprint を作る（#392・artifact/version）" },
  "処理": ["名前・版・手順の並び（手の位置も含む）を長さ付きで並べる。手順の並びは意味を持つので並べ替えない"],
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "validate_opening_set と同じ条件" }
}
*/
[[nodiscard]] std::string opening_set_fingerprint(const OpeningSet& set, std::size_t board_size);

/*
{
  "責務": { "PairedGame": "対になる対局の1つ。同じ手順を、色を入れ替えて2回打つための指定（#392・paired schedule）" },
  "フィールド": {
    "opening_index": "手順の番号",
    "first_is_black": "この対局で先手（黒）が、AI A かどうか"
  }
}
*/
struct PairedGame {
    std::size_t opening_index{};
    bool first_is_black{true};
};

/*
{
  "責務": { "paired_schedule": "各手順を、色を入れ替えて2回ずつ並べる対局の計画を作る（#392）" },
  "処理": [
    "手順の番号の順に、先手を入れ替えた2局を続けて並べる（同じ手順で色の偏りを打ち消すため）"
  ],
  "引数": { "set": "開始手順の集合" },
  "戻り値": { "vector<PairedGame>": "対局の計画（手順ごとに2局、長さは手順数の2倍）" }
}
*/
[[nodiscard]] std::vector<PairedGame> paired_schedule(const OpeningSet& set);

}  // namespace kadoka::othello
