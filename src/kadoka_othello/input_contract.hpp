#pragma once

#include <cstddef>
#include <string>

namespace kadoka::othello {

/*
{
  "責務": { "InputContract": "モデルが入力を読む契約（盤面の大きさ・入力の長さ・手の表現・視点）を表す。学習と実行で同じ契約を使うことを確かめるために使う（#406）" },
  "フィールド": {
    "name": "契約の識別名（例: kadoka.simple_learning.input.v1）。空は不可",
    "board_size": "入力が対象とする盤面の一辺。1 以上",
    "input_size": "入力ベクトルの長さ。1 以上",
    "move_encoding": "手の表現の版（例: kadoka.move.row_col.v1）。空は不可",
    "perspective": "入力の視点。side_to_move・black・white のいずれか"
  },
  "補足": ["フィールドの並びと意味は fingerprint の対象。どれか1つでも違えば別の契約になる"]
}
*/
struct InputContract {
    std::string name;
    std::size_t board_size{};
    std::size_t input_size{};
    std::string move_encoding;
    std::string perspective;

    friend bool operator==(const InputContract& lhs, const InputContract& rhs) noexcept {
        return lhs.name == rhs.name && lhs.board_size == rhs.board_size &&
               lhs.input_size == rhs.input_size && lhs.move_encoding == rhs.move_encoding &&
               lhs.perspective == rhs.perspective;
    }
};

/*
{
  "責務": { "validate_input_contract": "入力契約の値が、使える範囲にあることを確かめる（#406）" },
  "処理": [
    "name と move_encoding が空でないこと",
    "board_size と input_size が 1 以上であること",
    "perspective が side_to_move・black・white のどれかであること"
  ],
  "引数": { "contract": "確かめる入力契約" },
  "エラー": { "invalid_argument": "どれかの条件を満たさない時" }
}
*/
void validate_input_contract(const InputContract& contract);

/*
{
  "責務": { "input_contract_fingerprint": "入力契約の内容から fingerprint を作る（#406）" },
  "処理": [
    "validate_input_contract で確かめてから計算する",
    "各フィールドを長さ付きで並べ、区切りの位置で別の契約と混ざらないようにする"
  ],
  "引数": { "contract": "fingerprint を計算する入力契約" },
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "validate_input_contract と同じ" }
}
*/
[[nodiscard]] std::string input_contract_fingerprint(const InputContract& contract);

/*
{
  "責務": { "check_input_contract_compatible": "学習時の入力契約と実行時の入力契約が一致することを確かめる（#406）" },
  "処理": [
    "両方を validate_input_contract で確かめる",
    "1 つでも違うフィールドがあれば、そのフィールド名を含めて拒否する（学習と実行の drift を黙って通さない）"
  ],
  "引数": {
    "trained": "モデルの学習時に記録した入力契約",
    "runtime": "実行時に用意する入力契約"
  },
  "エラー": { "invalid_argument": "どちらかが不正、または違うフィールドがある時" }
}
*/
void check_input_contract_compatible(const InputContract& trained, const InputContract& runtime);

}  // namespace kadoka::othello
