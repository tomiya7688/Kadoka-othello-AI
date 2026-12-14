#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/game.hpp"

namespace kadoka::othello::misere {

/*
{
  "責務": { "DeterministicRng": "処理系に依存しない SplitMix64 の乱数。同じ seed なら同じ列を返す（#320）" },
  "フィールド": { "state": "内部状態" },
  "補足": "std の分布関数は実装ごとに結果が違うため使わず、剰余で添字を決める"
}
*/
class DeterministicRng {
public:
    explicit DeterministicRng(std::uint64_t seed) noexcept;

    /*
    {
      "責務": { "next": "次の 64 bit 乱数を返す" },
      "副作用": "内部状態を進める",
      "戻り値": { "uint64_t": "乱数" }
    }
    */
    [[nodiscard]] std::uint64_t next() noexcept;

    /*
    {
      "責務": { "index": "0 以上 n 未満の一様な添字を返す" },
      "引数": { "n": "選択肢の数（1 以上）" },
      "戻り値": { "size_t": "添字" },
      "エラー": { "invalid_argument": "n が 0 の時" }
    }
    */
    [[nodiscard]] std::size_t index(std::size_t n);

private:
    std::uint64_t state_;
};

/*
{
  "責務": { "SelfPlayPolicy": "自己対戦で手を選ぶ方策を表す（#320）" },
  "値": {
    "Random": "合法手から一様に選ぶ",
    "BaselineGreedy": "固定の基準評価（baseline_weights）で子局面を比べ、最良の手を選ぶ"
  }
}
*/
enum class SelfPlayPolicy : std::uint8_t {
    Random,
    BaselineGreedy,
};

/*
{
  "責務": { "Provenance": "生成した対局の出所（再現に必要な情報）を保持する（#320）" },
  "フィールド": {
    "seed": "対局の乱数 seed",
    "policy": "使った方策",
    "board_size": "盤面の一辺",
    "rules_version": "規則の版",
    "game_index": "生成の中で何局目か"
  }
}
*/
struct Provenance {
    std::uint64_t seed{};
    SelfPlayPolicy policy{SelfPlayPolicy::Random};
    std::size_t board_size{8};
    std::uint32_t rules_version{1};
    std::size_t game_index{};
};

/*
{
  "責務": { "PositionSample": "手番側が行動する直前の 1 局面と、その手を保持する（#320）" },
  "フィールド": {
    "cells": "盤面のマス（行優先）",
    "side_to_move": "その局面で行動する側",
    "ply": "その局面までの手数（パスを含む）",
    "action": "選んだ着手。パスの時は空",
    "pass_forced": "合法手が無く強制パスになった局面か"
  }
}
*/
struct PositionSample {
    std::vector<Cell> cells;
    Player side_to_move{Player::Black};
    std::size_t ply{};
    std::optional<Position> action;
    bool pass_forced{false};
};

/*
{
  "責務": { "MisereGameRecord": "1 局の自己対戦の記録（局面列・終局結果・出所）を保持する（#320）" },
  "フィールド": {
    "positions": "行動直前の局面列（パスを含む）",
    "result": "終局時の石数と勝者（負けオセロの規則）",
    "provenance": "対局の出所",
    "pass_count": "対局中のパス回数"
  }
}
*/
struct MisereGameRecord {
    std::vector<PositionSample> positions;
    GameResult result{};
    Provenance provenance{};
    std::size_t pass_count{0};
};

/*
{
  "責務": { "TrainingSample": "学習用の 1 サンプル（局面と最終結果の目的値）を保持する（#320）" },
  "フィールド": {
    "cells": "盤面のマス",
    "side_to_move": "評価する側（この側視点の値を学習する）",
    "wdl": "この側から見た最終結果（勝ち +1、引き分け 0、負け -1）",
    "disc_diff_target": "（相手の最終石数 − この側の最終石数）を総マス数で割った値（-1 以上 1 以下）。負けオセロでは石が少ない側が有利なので、高いほどこの側に有利に揃えている",
    "ply": "局面の手数"
  }
}
*/
struct TrainingSample {
    std::vector<Cell> cells;
    Player side_to_move{Player::Black};
    int wdl{0};
    double disc_diff_target{0.0};
    std::size_t ply{0};
};

/*
{
  "責務": { "SelfPlayConfig": "自己対戦の生成条件を保持する（#320）" },
  "フィールド": {
    "board_size": "盤面の一辺",
    "games": "生成する局数",
    "base_seed": "局ごとの seed の基点（局 i は base_seed + i）",
    "policy_black": "黒の方策",
    "policy_white": "白の方策"
  }
}
*/
struct SelfPlayConfig {
    std::size_t board_size{8};
    std::size_t games{0};
    std::uint64_t base_seed{1};
    SelfPlayPolicy policy_black{SelfPlayPolicy::Random};
    SelfPlayPolicy policy_white{SelfPlayPolicy::Random};
};

/*
{
  "責務": { "play_misere_game": "負けオセロの 1 局を、指定した方策と seed で最後まで自己対戦する（#320）" },
  "処理": [
    "規則は負けオセロ（Misere）の Game を使い、標準規則の状態には触れない",
    "手番ごとに合法手を列挙し、方策で手を選ぶ。合法手が無ければパスする",
    "行動直前の局面を記録し、終局後に結果と出所を付ける"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "seed": "この局の乱数 seed",
    "policy_black": "黒の方策",
    "policy_white": "白の方策",
    "game_index": "生成の中で何局目か"
  },
  "戻り値": { "MisereGameRecord": "1 局の記録" }
}
*/
[[nodiscard]] MisereGameRecord play_misere_game(
    std::size_t board_size,
    std::uint64_t seed,
    SelfPlayPolicy policy_black,
    SelfPlayPolicy policy_white,
    std::size_t game_index = 0);

/*
{
  "責務": { "generate_misere_games": "設定どおりに複数局の自己対戦記録を生成する（#320）" },
  "処理": ["局 i の seed を base_seed + i として play_misere_game を順に呼ぶ"],
  "引数": { "config": "生成条件" },
  "戻り値": { "vector": "局ごとの記録（生成順）" }
}
*/
[[nodiscard]] std::vector<MisereGameRecord> generate_misere_games(const SelfPlayConfig& config);

/*
{
  "責務": { "build_training_samples": "1 局の記録から、各局面の学習用サンプルを作る（#320）" },
  "処理": [
    "各局面について、その手番側から見た最終 WDL を決める（負けオセロなので石数の少ない側が勝ち）",
    "最終石数差を総マス数で割った値を disc_diff_target とする",
    "パスで強制された局面も手番側視点でサンプルに含める"
  ],
  "引数": { "record": "1 局の記録" },
  "戻り値": { "vector": "学習用サンプル（局面順）" }
}
*/
[[nodiscard]] std::vector<TrainingSample> build_training_samples(const MisereGameRecord& record);

}  // namespace kadoka::othello::misere
