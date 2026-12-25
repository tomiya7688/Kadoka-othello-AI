#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 盤面由来の防御型特徴量の書式版（diagnostics の版）。特徴量の定義や重みを変えたら上げる
inline constexpr int kDefensiveBoardFeatureVersion = 1;

// 盤面の面積で割る基準の除数（正規化の尺度は盤面の面積 / この値。8x8 で 4）。#280 の校正で見直す
inline constexpr double kDefensiveBoardScaleDivisor = 16.0;

// 隅（corner）の数。隅の占有の増分を割る基準
inline constexpr double kDefensiveCornerCount = 4.0;

// X/C 打ちの危険な位置（隅ごとに X の1つと C の2つ）の総数。盤面サイズによらず 12 とする
inline constexpr double kDefensiveXcSquareCount = 12.0;

// 盤面由来の badness の重み（合計 1）。暫定値で、#280 の校正で見直す
inline constexpr double kDefensiveWeightCorner = 0.25;
inline constexpr double kDefensiveWeightXc = 0.20;
inline constexpr double kDefensiveWeightOwnMobility = 0.15;
inline constexpr double kDefensiveWeightOpponentMobility = 0.15;
inline constexpr double kDefensiveWeightFrontier = 0.10;
inline constexpr double kDefensiveWeightStable = 0.10;
inline constexpr double kDefensiveWeightParity = 0.05;

// 盤面由来の risk と判定する badness の下限（0〜1）。暫定値
inline constexpr double kDefensiveBoardRiskThreshold = 0.5;

/*
{
  "責務": { "DefensiveBoardFeatures": "1つの合法手を指した後の、盤面由来の危険度（隅・X/C・mobility・frontier・stable・parity）を候補ごとに保持する。値はすべて手番側から見た手の前後の差（after - before）で、正が悪い方向" },
  "処理": [
    "raw の差は符号付きのまま残す（診断用）",
    "board_badness は、各特徴量の差を正に切り、盤面面積などで割って重み付きで足し、1 で頭打ちにした値（0〜1）",
    "board_risk は board_badness が kDefensiveBoardRiskThreshold 以上の時に真"
  ],
  "フィールド": {
    "schema_version": "診断の書式版（kDefensiveBoardFeatureVersion）",
    "board_size": "盤面の一辺（6・8・10）",
    "move": "評価した合法手の座標",
    "eval_drop": "教師の候補の regret（教師に無ければ空）。盤面の特徴量とは別の metadata",
    "corner_concession": "相手が次に取れる隅の数の増分（相手の視点の合法な隅の数の差）",
    "xc_risk": "手番側が X・C の位置に石を持ち、その隅が空いている数の増分",
    "own_mobility_drop": "手番側の合法手数の減少の近似（指す前の合法手数 - 指した後の盤面での手番側の合法手数）。正が悪い",
    "opponent_mobility_gain": "相手の合法手数の増分（指した後 - 指す前）",
    "frontier_increase": "手番側の frontier（空きに接する石）の増分",
    "stable_gain_opponent": "相手の stable の推定（隅から辺に連なる石）の増分",
    "parity_damage": "奇数サイズの空き領域の数の増分（手番側の parity が崩れる目安）",
    "board_badness": "盤面由来の悪さ（0〜1）",
    "board_risk": "盤面由来の risk の 0/1 判定"
  },
  "補足": [
    "すべての重み・尺度は暫定値である。盤面サイズごとに面積で正規化するため、6・8・10 で同じ尺度で比べられる",
    "own_mobility_drop は、相手の手番を飛ばした盤面での近似であり、正確な先読みではない",
    "eval_drop は盤面の特徴量ではなく、既存の教師の値を並べて読むための metadata である"
  ]
}
*/
struct DefensiveBoardFeatures {
    int schema_version{kDefensiveBoardFeatureVersion};
    std::size_t board_size{0};
    Position move{};
    std::optional<double> eval_drop;
    int corner_concession{0};
    int xc_risk{0};
    int own_mobility_drop{0};
    int opponent_mobility_gain{0};
    int frontier_increase{0};
    int stable_gain_opponent{0};
    int parity_damage{0};
    double board_badness{0.0};
    bool board_risk{false};
};

/*
{
  "責務": { "build_defensive_board_features": "教師ラベルの候補ごとに、その手を指した後の盤面由来の防御型特徴量を作る" },
  "処理": [
    "盤面の一辺がラベルの盤面サイズと一致することを確かめる",
    "候補の手ごとに、指す前の盤面と指した後の盤面の差を取り、特徴量と badness を求める",
    "候補の順番のまま返す。regret（eval_drop）は候補の値を写す"
  ],
  "引数": {
    "label": "元の教師ラベル（候補の手と regret を使う）",
    "board": "指す前の盤面（ラベルと同じ盤面サイズ）",
    "side_to_move": "手番側"
  },
  "戻り値": { "vector<DefensiveBoardFeatures>": "候補ごとの特徴量（ラベルの候補の順）" },
  "副作用": "なし（盤面は引数の複製に対して動かす）",
  "エラー": { "invalid_argument": "盤面サイズが一致しない時、または候補の手が手番側の合法手でない時" }
}
*/
[[nodiscard]] std::vector<DefensiveBoardFeatures> build_defensive_board_features(
    const TeacherLabel& label,
    const Board& board,
    Player side_to_move);

/*
{
  "責務": { "defensive_board_features_to_json": "盤面由来の特徴量を診断用の JSON の1行にする" },
  "引数": { "features": "書く特徴量" },
  "戻り値": { "string": "1行の JSON 文字列（改行を含まない）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string defensive_board_features_to_json(const DefensiveBoardFeatures& features);

}  // namespace kadoka::othello
