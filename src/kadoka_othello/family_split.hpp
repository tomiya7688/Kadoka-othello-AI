#pragma once

#include "kadoka_othello/types.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::othello {

inline constexpr const char* kFamilySplitFormat = "kadoka.family_split.v1";

/*
{
  "責務": { "FamilySplitSide": "1 つの family（または、その family に属するラベル）が入る学習データの側を表す" },
  "補足": [
    "Train: 学習に使う側",
    "Validation: 評価に使う側。学習と同じ family を含んではならない"
  ]
}
*/
enum class FamilySplitSide : std::uint8_t {
    Train = 0,
    Validation = 1,
};

/*
{
  "責務": { "FamilySplitRule": "family 単位の train/validation 分割の規則（seed と validation の比率）を表す" },
  "フィールド": {
    "seed": "分割の並べ替えに使う利用者の seed。同じ seed と同じ family の集合なら同じ分割になる",
    "validation_permille": "validation 側に回す family の割合（千分率、0 以上 1000 以下）。family 数に対して床関数で数える"
  },
  "補足": [
    "比率は family の数に対して守る。ラベル数は family ごとのラベル数に依るため、ラベル単位の比率はおおむねになる",
    "seed は family_id と混ぜて使うため、family_id が同じでも seed が違えば分割は変わる"
  ]
}
*/
struct FamilySplitRule {
    std::uint64_t seed{0};
    std::uint32_t validation_permille{100};
};

/*
{
  "責務": { "family_split_key": "seed と family_id から、分割の並べ替えに使う決定的な 64 bit の鍵を作る" },
  "処理": [
    "seed を splitmix64 で撹拌して鍵の材料にする",
    "family_id と材料を XOR し、splitmix64 で撹拌した値を返す"
  ],
  "引数": {
    "seed": "分割規則の seed",
    "family_id": "CanonicalFamily の family_id"
  },
  "戻り値": { "uint64_t": "並べ替えに使う鍵。同じ入力なら常に同じ値" },
  "補足": ["鍵の大小は分割の規則そのものなので、撹拌の式を変えると分割が変わる（分割の版を上げる時の注意点）"]
}
*/
[[nodiscard]] std::uint64_t family_split_key(std::uint64_t seed, std::uint64_t family_id) noexcept;

/*
{
  "責務": { "assign_family_splits": "ラベルごとの family_id から、同じ family を同じ側へ入れる分割を決める" },
  "処理": [
    "family_id の重複を除いて、family_split_key の昇順（同じ鍵なら family_id の昇順）に並べる",
    "先頭から floor(family 数 × validation_permille / 1000) 個の family を Validation にし、残りを Train にする",
    "各ラベルへ、その family_id の側を割り当てる（入力と同じ順）"
  ],
  "引数": {
    "item_family_ids": "ラベルごとの family_id。同じ family のラベルは同じ値を持つ",
    "rule": "分割の規則（seed と validation の比率）"
  },
  "戻り値": { "std::vector<FamilySplitSide>": "入力と同じ順の、各ラベルが入る側" },
  "エラー": { "std::invalid_argument": "validation_permille が 1000 を超える時" },
  "補足": [
    "入力が空なら空を返す",
    "同じ family の全ラベルは必ず同じ側になる（family 単位で決めるため）"
  ]
}
*/
[[nodiscard]] std::vector<FamilySplitSide> assign_family_splits(const std::vector<std::uint64_t>& item_family_ids,
                                                                const FamilySplitRule& rule);

/*
{
  "責務": { "find_cross_split_families": "同じ family が train と validation の両方に現れていないかを検査する" },
  "処理": [
    "ラベルごとに family_id と側の組を見る",
    "同じ family_id が両方の側に現れたものを集める"
  ],
  "引数": {
    "item_family_ids": "ラベルごとの family_id",
    "item_sides": "ラベルごとの側（item_family_ids と同じ長さ）"
  },
  "戻り値": { "std::vector<uint64_t>": "両方の側に現れた family_id の昇順の一覧。跨がりが無ければ空" },
  "エラー": { "std::invalid_argument": "2 つの入力の長さが違う時" }
}
*/
[[nodiscard]] std::vector<std::uint64_t> find_cross_split_families(const std::vector<std::uint64_t>& item_family_ids,
                                                                   const std::vector<FamilySplitSide>& item_sides);

/*
{
  "責務": { "require_no_cross_split_families": "分割に family の跨がりが無いことを確認し、あれば拒否する" },
  "処理": ["find_cross_split_families を呼び、跨がりがあれば件数を含めて例外を投げる"],
  "引数": {
    "item_family_ids": "ラベルごとの family_id",
    "item_sides": "ラベルごとの側"
  },
  "エラー": {
    "std::runtime_error": "同じ family が train と validation の両方にある時（学習データの分割を使わせない）",
    "std::invalid_argument": "2 つの入力の長さが違う時"
  }
}
*/
void require_no_cross_split_families(const std::vector<std::uint64_t>& item_family_ids,
                                     const std::vector<FamilySplitSide>& item_sides);

/*
{
  "責務": { "family_split_to_json": "分割の規則と結果の件数を kadoka.family_split.v1 の1行 JSON にし、分割の理由を残す" },
  "処理": [
    "規則（seed と validation_permille）と決め方の説明を書く",
    "ラベル数、family 数、train/validation それぞれの family 数とラベル数を書く"
  ],
  "引数": {
    "rule": "使った分割規則",
    "item_family_ids": "ラベルごとの family_id",
    "item_sides": "ラベルごとの側"
  },
  "戻り値": { "std::string": "kadoka.family_split.v1 の1行 JSON 文字列" },
  "エラー": { "std::invalid_argument": "2 つの入力の長さが違う時" },
  "補足": ["数値だけを書くため、文字列のエスケープは不要"]
}
*/
[[nodiscard]] std::string family_split_to_json(const FamilySplitRule& rule,
                                               const std::vector<std::uint64_t>& item_family_ids,
                                               const std::vector<FamilySplitSide>& item_sides);

} // namespace kadoka::othello
