#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::hyper_fast {

// 固定長バッファの上限。盤面は 10 以下の偶数の一辺（6 / 8 / 10 を想定）
inline constexpr std::size_t kMaxSize = 10;
inline constexpr std::size_t kMaxCells = kMaxSize * kMaxSize;
// 1手で裏返せる石の上限（一方向は一辺から両端の 2 マスを引いた数を超えない。8 方向の合計）
inline constexpr std::size_t kMaxFlipsPerMove = 8 * (kMaxSize - 2);

/*
{
  "責務": { "UndoRecord": "1手分の差分を保持し、取り消し（undo）に必要な情報を固定長で持つ" },
  "フィールド": {
    "cell": "着手したマスの添字（行 * 盤面の一辺 + 列）",
    "mover": "着手した側",
    "flip_count": "裏返した石の数",
    "flips": "裏返したマスの添字。先頭 flip_count 個だけが有効"
  },
  "補足": [
    "固定長の配列なので、undo の記録で heap を確保しない",
    "取り消しは裏返した石を元の相手の色へ戻すだけで行える"
  ]
}
*/
struct UndoRecord {
    std::uint8_t cell{};
    Player mover{Player::Black};
    std::uint8_t flip_count{};
    std::array<std::uint8_t, kMaxFlipsPerMove> flips{};
};

/*
{
  "責務": { "RuntimeCounters": "差分更新の動作を数える。ホットパスでは加算のみを行い、文字列化や記録の確保はしない" },
  "フィールド": {
    "applies": "成功した着手の回数（1手読みの試し打ちを含む）",
    "undos": "成功した取り消しの回数",
    "dirty_refreshes": "合法手キャッシュを再計算したマスの延べ数"
  },
  "補足": ["数値は単なる整数カウンタ。診断用の詳細な記録は持たない"]
}
*/
struct RuntimeCounters {
    std::uint64_t applies{};
    std::uint64_t undos{};
    std::uint64_t dirty_refreshes{};
};

/*
{
  "責務": { "DirectChoice": "1手読みの直接選択の結果を保持する" },
  "フィールド": {
    "found": "候補手が1つ以上あり、手を選べた時 true",
    "move": "選ばれた手。found が偽の時は無効",
    "opp_mobility_after": "選ばれた手の後の相手の合法手数（小さいほど相手の選択肢が少ない）"
  }
}
*/
struct DirectChoice {
    bool found{false};
    Position move{};
    std::size_t opp_mobility_after{};
};

/*
{
  "責務": { "PlayoutStep": "fixture の1手（手番側と着手マス）を保持する" },
  "フィールド": {
    "player": "着手した側",
    "move": "着手したマス"
  }
}
*/
struct PlayoutStep {
    Player player{Player::Black};
    Position move{};
};

/*
{
  "責務": { "CandidateBuffer": "1 側の合法手を、固定長の配列に行優先で並べて持つ（割り当て 0 回で候補を受け渡すため）" },
  "フィールド": {
    "count": "有効な合法手の数（0 以上 kMaxCells 以下）",
    "moves": "合法手のマスを行優先で並べた配列。先頭 count 個だけが有効"
  },
  "補足": [
    "固定長なので、候補の取り出しで heap を確保しない",
    "マスは行 * 盤面の一辺 + 列 の添字で持つ（UndoRecord と同じ表現）"
  ]
}
*/
struct CandidateBuffer {
    std::size_t count{};
    std::array<std::uint8_t, kMaxCells> moves{};
};

/*
{
  "責務": { "IncrementalBoard": "盤面を固定長配列で持ち、着手と取り消しを差分で更新する。両側の合法手キャッシュも差分で保つ" },
  "フィールド": {
    "size_": "盤面の一辺（4〜10 の偶数）",
    "cells_": "マスの状態を行優先で並べた固定長配列",
    "counts_": "空・黒・白の石数（着手ごとに差分で加減する）",
    "legal_": "両側の合法手フラグ（マスごと。添字は黒が0、白が1）",
    "legal_count_": "両側の合法手数",
    "undo_": "取り消し用の差分スタック（固定長）",
    "undo_depth_": "現在の取り消し可能な手数",
    "dirty_mark_": "同じ更新で同じマスを二度数えないための世代番号",
    "dirty_generation_": "dirty_mark_ と比べる現在の世代番号",
    "counters_": "差分更新の計測値"
  },
  "処理": [
    "着手では、置いた石と裏返した石のマスだけを変える",
    "合法手キャッシュは、変わったマスと同じ直線上にある空きマスだけを再計算する",
    "取り消しでも同じ方法で、裏返した石とキャッシュを戻す"
  ],
  "補足": [
    "全ての保持領域は生成時に確保し、着手・取り消し中は heap を確保しない",
    "合法手の並びは行優先（rules::legal_moves と同じ順）",
    "結果は rules の関数と一致することをテストで確かめる"
  ]
}
*/
class IncrementalBoard {
public:
    /*
    {
      "責務": { "IncrementalBoard": "一辺を指定して初期配置の差分盤面を作る" },
      "処理": ["Board で一辺を検証し、その盤面を読み込む"],
      "引数": { "size": "盤面の一辺（4〜10 の偶数）" },
      "副作用": { "保持領域": "固定長の配列を初期化する（heap は確保しない）" },
      "エラー": { "invalid_argument": "一辺が範囲外・奇数、または 10 を超える" }
    }
    */
    explicit IncrementalBoard(std::size_t size = 8);

    /*
    {
      "責務": { "from_board": "既存の Board から差分盤面を作る（比較・移行用）" },
      "処理": ["盤面の一辺が上限内かを確かめ、マスと石数と合法手キャッシュを全て求め直す"],
      "引数": { "board": "取り込む盤面" },
      "戻り値": { "board": "同じマス・同じ手番の情報を持つ差分盤面" },
      "副作用": "なし（board は変更しない）",
      "エラー": { "invalid_argument": "盤面の一辺が 10 を超える" }
    }
    */
    [[nodiscard]] static IncrementalBoard from_board(const Board& board);

    /*
    {
      "責務": { "to_board": "差分盤面の内容を Board として書き出す（比較・確認用。ホットパスでは使わない）" },
      "処理": ["同じ一辺の Board を作り、全マスの状態を書き写す"],
      "戻り値": { "board": "同じ内容の Board" },
      "副作用": "なし",
      "補足": ["Board の確保を伴うため、対局中の探索では呼ばない"]
    }
    */
    [[nodiscard]] Board to_board() const;

    /*
    {
      "責務": { "size": "盤面の一辺を返す" },
      "戻り値": { "size": "一辺（4〜10）" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t size() const noexcept;

    /*
    {
      "責務": { "at": "マスの状態を返す" },
      "引数": { "position": "調べるマス（盤内であること）" },
      "戻り値": { "cell": "空・黒・白のいずれか。盤外は空として扱う" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] Cell at(Position position) const noexcept;

    /*
    {
      "責務": { "count": "指定の状態の石数（空を含む）を返す" },
      "引数": { "cell": "数える状態" },
      "戻り値": { "count": "その状態のマス数" },
      "副作用": "なし",
      "補足": ["着手ごとに差分で更新された値を返すため、盤面の走査はしない"]
    }
    */
    [[nodiscard]] std::size_t count(Cell cell) const noexcept;

    /*
    {
      "責務": { "undo_depth": "取り消せる手数を返す" },
      "戻り値": { "depth": "取り消し可能な着手の数" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t undo_depth() const noexcept;

    /*
    {
      "責務": { "counters": "差分更新の計測値を返す" },
      "戻り値": { "counters": "着手・取り消し・再計算の延べ数" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] const RuntimeCounters& counters() const noexcept;

    /*
    {
      "責務": { "candidate_count": "指定の側の合法手数をキャッシュから返す" },
      "処理": ["キャッシュの手数をそのまま返す（盤面の走査はしない）"],
      "引数": { "player": "手を打つ側" },
      "戻り値": { "count": "合法手の数" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::size_t candidate_count(Player player) const noexcept;

    /*
    {
      "責務": { "candidate_at": "キャッシュの index 番目の合法手を、行優先の並びで返す" },
      "処理": ["合法フラグを先頭から数え、index 番目のマスを返す（盤面の再計算はしない）"],
      "引数": {
        "player": "手を打つ側",
        "index": "0 以上 candidate_count 未満の番号"
      },
      "戻り値": { "move": "合法手のマス" },
      "副作用": "なし",
      "補足": ["index が範囲外の時の動作は未定義。呼び出し側が candidate_count で確かめる"]
    }
    */
    [[nodiscard]] Position candidate_at(Player player, std::size_t index) const noexcept;

    /*
    {
      "責務": { "collect_candidates": "キャッシュの合法手を、呼び出し側の固定長バッファへ一度の走査で写す（割り当てなし）" },
      "処理": [
        "合法フラグを行優先に1回だけ走査し、立っているマスを buffer.moves へ順に書く",
        "書いた個数を buffer.count に入れる"
      ],
      "引数": {
        "player": "手を打つ側",
        "buffer": "結果を受け取る固定長バッファ（呼び出し前の内容は無視する）"
      },
      "戻り値": { "count": "書いた合法手の数（buffer.count と同じ）" },
      "副作用": { "buffer": "内容を上書きする。盤面・キャッシュは変えない" },
      "補足": [
        "candidate_at を index ごとに呼ぶより走査が1回で済む",
        "heap を確保しないので、探索の内側で呼んでよい"
      ]
    }
    */
    std::size_t collect_candidates(Player player, CandidateBuffer& buffer) const noexcept;

    /*
    {
      "責務": { "is_legal": "キャッシュを使って、指定の側がマスに打てるかを返す" },
      "引数": {
        "position": "調べるマス",
        "player": "手を打つ側"
      },
      "戻り値": { "legal": "打てれば true" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool is_legal(Position position, Player player) const noexcept;

    /*
    {
      "責務": { "apply": "指定の側の着手を盤面に適用し、差分と合法手キャッシュを更新する" },
      "処理": [
        "マスが空で盤内かを確かめる",
        "8 方向の挟める石を固定長の配列に集める",
        "置いた石と裏返した石を書き換え、石数を差分で加減する",
        "取り消し用の差分を積み、変わったマスの周りのキャッシュを再計算する"
      ],
      "引数": {
        "position": "置くマス",
        "player": "置く側"
      },
      "戻り値": { "applied": "着手できた時 true。合法でなければ盤面は変えない" },
      "副作用": { "盤面・石数・キャッシュ・取り消しスタック・計測値": "着手に応じて更新する" },
      "エラー": {},
      "補足": ["合法性は rules::is_legal_move と同じ判定を使う"]
    }
    */
    bool apply(Position position, Player player) noexcept;

    /*
    {
      "責務": { "undo": "直前の着手を取り消し、盤面と合法手キャッシュを元に戻す" },
      "処理": [
        "取り消し用の差分を1つ取り出す",
        "置いた石を空に戻し、裏返した石を相手の色へ戻す",
        "変わったマスの周りのキャッシュを再計算する"
      ],
      "戻り値": { "undone": "取り消せた時 true。取り消す手が無ければ false" },
      "副作用": { "盤面・石数・キャッシュ・取り消しスタック・計測値": "取り消しに応じて更新する" }
    }
    */
    bool undo() noexcept;

    /*
    {
      "責務": { "choose_min_opp_mobility": "1手読みで、着手後の相手の合法手数が最も少ない候補を選ぶ（direct think path）" },
      "処理": [
        "手番側の候補を先に写し取る（盤面の変化で並びが変わらないようにする）",
        "候補を1つずつ打って相手の合法手数を読み、取り消す",
        "相手の合法手数が最小の候補を選ぶ。同数なら行優先で先に並ぶ手"
      ],
      "引数": { "player": "手を打つ側" },
      "戻り値": { "choice": "選ばれた手。候補が無い時は found が偽" },
      "副作用": { "盤面・キャッシュ・計測値": "一時的に試し打ちするが、呼び出し後は元に戻る" },
      "補足": ["学習済みの値は使わない。mobility::move_mobility の opp_mobility_after と同じ値で比べる"]
    }
    */
    [[nodiscard]] DirectChoice choose_min_opp_mobility(Player player) noexcept;

private:
    /*
    {
      "責務": { "load": "Board の内容を差分盤面へ読み込み、石数と合法手キャッシュを全て求め直す" },
      "処理": ["盤面の一辺を確かめ、マスと石数を写す", "両側の合法手をマスごとに求め、数を数える"],
      "引数": { "board": "読み込む盤面" },
      "副作用": { "保持領域": "全マスの状態・石数・キャッシュを上書きする" },
      "エラー": { "invalid_argument": "盤面の一辺が 10 を超える" }
    }
    */
    void load(const Board& board);

    /*
    {
      "責務": { "set_legal": "マスの合法フラグを変え、合法手数を差分で合わせる" },
      "引数": {
        "player_index": "黒なら0、白なら1",
        "cell": "マスの添字",
        "legal": "新しい合法フラグ"
      },
      "副作用": { "legal_ と legal_count_": "値が変わる時だけ更新する" }
    }
    */
    void set_legal(std::size_t player_index, std::size_t cell, bool legal) noexcept;

    /*
    {
      "責務": { "refresh_after_change": "変わったマスと、その直線上の空きマスの合法フラグを再計算する" },
      "処理": [
        "世代番号を進め、変わったマスを先に処理する（空なら再計算、埋まったら両側を偽にする）",
        "変わったマスから8方向へ盤端まで進み、通った空きマスを一度だけ再計算する"
      ],
      "引数": {
        "changed": "変わったマスの添字の配列（置いたマスと裏返したマス）",
        "changed_count": "changed の有効な個数"
      },
      "副作用": { "legal_・legal_count_・dirty_mark_・counters_": "再計算に応じて更新する" },
      "補足": [
        "マスの合法性は、そのマスから出る8方向の石にしか依らないため、直線上にないマスは再計算しなくてよい",
        "直線上の空きマスを多めに数えても結果は変わらない（安全側）"
      ]
    }
    */
    void refresh_after_change(const std::uint8_t* changed, std::size_t changed_count) noexcept;

    /*
    {
      "責務": { "compute_legal": "空きマスについて、指定の側が打てるかを盤面の配列から直接求める" },
      "処理": ["マスが空かを確かめる", "8方向について、相手の石が続いた後に自分の石があるかを見る"],
      "引数": {
        "cell": "マスの添字",
        "player": "手を打つ側"
      },
      "戻り値": { "legal": "打てれば true" },
      "副作用": "なし",
      "エラー": {},
      "補足": ["方向ごとの一時配列を作らない"]
    }
    */
    [[nodiscard]] bool compute_legal(std::size_t cell, Player player) const noexcept;

    std::uint8_t size_{8};
    std::array<Cell, kMaxCells> cells_{};
    std::array<std::size_t, 3> counts_{};
    std::array<std::array<std::uint8_t, kMaxCells>, 2> legal_{};
    std::array<std::size_t, 2> legal_count_{};
    std::array<UndoRecord, kMaxCells> undo_{};
    std::size_t undo_depth_{};
    std::array<std::uint32_t, kMaxCells> dirty_mark_{};
    std::uint32_t dirty_generation_{};
    RuntimeCounters counters_{};
};

/*
{
  "責務": { "make_playout": "決まった seed から、合法手をランダムに選んで進めた対局の手順を作る（benchmark と再現テストの fixture）" },
  "処理": [
    "初期配置から、seed で決まる擬似乱数で手番側の合法手を1つ選んで打つ",
    "手番側が打てない時は相手へ手番を渡す（パス）",
    "両側とも続けて打てない、または max_plies に達した時に止める"
  ],
  "引数": {
    "size": "盤面の一辺（IncrementalBoard の制約に従う）",
    "seed": "擬似乱数の種",
    "max_plies": "進める手数の上限"
  },
  "戻り値": { "steps": "打った手の順序。同じ引数には必ず同じ列を返す" },
  "副作用": "なし（引数のみから決まる）",
  "エラー": { "invalid_argument": "盤面の一辺が範囲外の時" },
  "補足": ["結果は benchmark と再現テストで同じ局面を使うための固定データになる"]
}
*/
[[nodiscard]] std::vector<PlayoutStep> make_playout(std::size_t size, std::uint32_t seed, std::size_t max_plies);

}  // namespace kadoka::othello::hyper_fast
