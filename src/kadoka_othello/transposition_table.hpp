#pragma once

// 探索の置換表（Transposition Table）。同じ局面（hash・盤面の一辺・残り深さ・パス状態）の結果を再利用する。
// 値の意味は EXACT / LOWER / UPPER の境界で表し、窓の外の結果を正確な値として使わない。

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 置換表に保存する値の境界の種類
enum class TranspositionBound : std::uint8_t {
    Exact = 0,  // 値はその局面の正確な値
    Lower = 1,  // 値は真の値以下（真の値は値以上）
    Upper = 2,  // 値は真の値以上（真の値は値以下）
};

/*
{
  "責務": { "TranspositionEntry": "置換表の1件。局面の鍵と、その探索の結果（値・境界・最善手）を保持する" },
  "フィールド": {
    "key": "局面の hash（検査用の鍵を兼ねる）",
    "board_size": "盤面の一辺。6・8・10 の結果を混同しないための検査",
    "depth": "その局面を読んだ残りの深さ。一致する深さの時だけ値で打ち切る",
    "score": "値（手番側視点）",
    "bound": "値の境界の種類",
    "best_move": "最善手。無ければ空。合法手かどうかは使う側が確かめる",
    "generation": "格納した時の世代。古い世代の件は置き換えやすい",
    "occupied": "この件に値が入っているか"
  }
}
*/
struct TranspositionEntry {
    std::uint64_t key{0};
    std::size_t board_size{0};
    std::uint32_t depth{0};
    int score{0};
    TranspositionBound bound{TranspositionBound::Exact};
    std::optional<Position> best_move;
    std::uint8_t generation{0};
    bool occupied{false};
};

/*
{
  "責務": { "TranspositionStats": "置換表の使用量（参照・命中・打ち切り・格納・置換・拒否）を数える" },
  "フィールド": {
    "probes": "参照した回数",
    "hits": "鍵と盤面の一辺が一致した件があった回数",
    "usable_hits": "一致し、かつ残り深さも一致した回数（値を打ち切りに使える候補）",
    "cutoffs": "探索が置換表の値で打ち切った回数（record_cutoff で数える）",
    "collisions": "参照した位置に別の局面の件があった回数（鍵が一致しなかった）",
    "stores": "格納を試みた回数",
    "replacements": "別の局面の件を置き換えた回数",
    "rejects": "格納を拒否した回数（現在の世代の深い件を保護した時）"
  }
}
*/
struct TranspositionStats {
    std::uint64_t probes{0};
    std::uint64_t hits{0};
    std::uint64_t usable_hits{0};
    std::uint64_t cutoffs{0};
    std::uint64_t collisions{0};
    std::uint64_t stores{0};
    std::uint64_t replacements{0};
    std::uint64_t rejects{0};
};

/*
{
  "責務": { "TranspositionTable": "局面の結果を、固定個数の件に hash の下位ビットで割り当てて保持する" },
  "処理": [
    "件数は2の冪に切り下げて決める（hash の下位ビットで位置を決めるため）",
    "参照は位置の件の鍵と盤面の一辺を比べ、一致した時だけ件を返す",
    "格納は同じ局面なら上書き、別の局面なら古い世代か残り深さが深い時だけ置き換える"
  ],
  "補足": [
    "生成時は空で、統計も0。clear で値・統計・世代を初期化する",
    "探索の1回ごとに new_generation を呼ぶと、前の探索の件を置き換えやすくなる"
  ]
}
*/
class TranspositionTable {
public:
    /*
    {
      "責務": { "TranspositionTable(requested_entries)": "要求された件数以下で最大の2の冪の件数を持つ置換表を作る" },
      "引数": { "requested_entries": "要求する件数。1 以上であること" },
      "副作用": "件数分のメモリを確保する",
      "エラー": "requested_entries が 0 の時は std::invalid_argument を投げる（置換表を使わない時は nullptr を渡す）"
    }
    */
    explicit TranspositionTable(std::size_t requested_entries);

    /*
    {
      "責務": { "capacity": "件数（2の冪）を返す" },
      "戻り値": { "size_t": "件数" }
    }
    */
    [[nodiscard]] std::size_t capacity() const noexcept;

    /*
    {
      "責務": { "stats": "これまでの使用量の統計を返す" },
      "戻り値": { "TranspositionStats": "統計の写し" }
    }
    */
    [[nodiscard]] const TranspositionStats& stats() const noexcept;

    /*
    {
      "責務": { "clear": "全件を空にし、統計と世代を初期化する" },
      "副作用": "全件と統計を変える"
    }
    */
    void clear() noexcept;

    /*
    {
      "責務": { "new_generation": "探索の世代を1つ進める（古い世代の件は置き換えやすくなる）" },
      "処理": ["世代は8 bit で、255 の次は 0 に戻る"],
      "副作用": "世代の値を変える"
    }
    */
    void new_generation() noexcept;

    /*
    {
      "責務": { "probe": "局面の件を探し、鍵と盤面の一辺が一致した件を返す" },
      "処理": [
        "参照回数を1増やす",
        "位置の件が空なら何も返さない",
        "鍵または盤面の一辺が一致しない時は collisions を増やして何も返さない",
        "一致した時は hits を増やし、残り深さも一致すれば usable_hits を増やす"
      ],
      "引数": {
        "key": "局面の hash",
        "board_size": "盤面の一辺",
        "depth": "今回の探索で要求する残り深さ"
      },
      "戻り値": { "optional<TranspositionEntry>": "一致した件の写し。無ければ空" },
      "副作用": "統計を変える"
    }
    */
    [[nodiscard]] std::optional<TranspositionEntry> probe(
        std::uint64_t key,
        std::size_t board_size,
        std::uint32_t depth);

    /*
    {
      "責務": { "record_cutoff": "探索が置換表の値で打ち切った回数を1増やす" },
      "副作用": "cutoffs を増やす"
    }
    */
    void record_cutoff() noexcept;

    /*
    {
      "責務": { "store": "局面の結果を格納する。同じ局面は上書きし、別の局面は古い世代か残り深さが深い時だけ置き換える" },
      "処理": [
        "格納回数を1増やす",
        "位置の件が空なら格納する",
        "鍵と盤面の一辺が一致すれば上書きする",
        "別の局面で、件が古い世代、または新しい残り深さ以上の時は置き換え、replacements を増やす",
        "それ以外は格納せず、rejects を増やす"
      ],
      "引数": { "entry": "格納する件。occupied と generation は関数が設定する" },
      "副作用": "件と統計を変える"
    }
    */
    void store(TranspositionEntry entry);

private:
    /*
    {
      "責務": { "slot_index": "hash から件の位置を決める" },
      "引数": { "key": "局面の hash" },
      "戻り値": { "size_t": "件の添字（下位ビットで決まる）" }
    }
    */
    [[nodiscard]] std::size_t slot_index(std::uint64_t key) const noexcept;

    std::vector<TranspositionEntry> entries_;
    std::uint8_t generation_{0};
    TranspositionStats stats_{};
};

}  // namespace kadoka::othello
