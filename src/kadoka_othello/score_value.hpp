#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "ScoreSemantic": "スコア値が何を表すかを型として区別する" },
  "処理": [
    "Heuristic/Value/Q/WinDrawLoss/DiscDifference の意味を列挙する",
    "文字列表現はartifact・inspect境界だけで使う"
  ]
}
*/
enum class ScoreSemantic {
    Heuristic,
    Value,
    Q,
    WinDrawLoss,
    DiscDifference,
};

/*
{
  "責務": { "ScorePerspective": "スコアの符号がどの手番・プレイヤー基準かを表す" },
  "補足": [
    "RootPlayerは探索の根のプレイヤーを指し、root identityと一緒に解釈する",
    "SideToMoveは局面ごとの手番を指す",
    "Noneは符号の基準を持たない値を指す。None と他の視点の間の変換は拒否する（#450）"
  ]
}
*/
enum class ScorePerspective {
    SideToMove,
    Black,
    White,
    RootPlayer,
    // 符号の基準を持たない（手番やプレイヤーに依存しない値）。他の視点へは変換できない
    None,
};

/*
{
  "責務": { "ScoreCertainty": "スコアが推定値か厳密値かを表す" }
}
*/
enum class ScoreCertainty {
    Estimated,
    Exact,
};

/*
{
  "責務": { "ScoreValue": "スコア値・意味・視点・確からしさ・尺度IDをまとめて保持する" },
  "フィールド": {
    "value": "数値本体",
    "semantic": "数値の意味（ScoreSemantic）",
    "perspective": "符号の基準（ScorePerspective）",
    "certainty": "推定か厳密か（ScoreCertainty）",
    "scale_id": "尺度の識別子（例: eval.manual.v1, normalized[-1,1]）。空は不可"
  },
  "補足": [
    "exact disc differenceを正規化された value へ暗黙に変換しない",
    "hot pathでは列挙型を使い、文字列はartifact・inspect境界でだけ扱う"
  ]
}
*/
struct ScoreValue {
    double value{};
    ScoreSemantic semantic{ScoreSemantic::Heuristic};
    ScorePerspective perspective{ScorePerspective::SideToMove};
    ScoreCertainty certainty{ScoreCertainty::Estimated};
    std::string scale_id;
};

/*
{
  "責務": { "to_string(ScoreSemantic)": "意味の列挙値を artifact 用の文字列へ変換する" },
  "引数": { "semantic": "変換する意味" },
  "戻り値": { "string_view": "列挙名と同じ固定文字列" }
}
*/
std::string_view to_string(ScoreSemantic semantic) noexcept;

/*
{
  "責務": { "to_string(ScorePerspective)": "視点の列挙値を artifact 用の文字列へ変換する" },
  "引数": { "perspective": "変換する視点" },
  "戻り値": { "string_view": "列挙名と同じ固定文字列" }
}
*/
std::string_view to_string(ScorePerspective perspective) noexcept;

/*
{
  "責務": { "to_string(ScoreCertainty)": "確からしさの列挙値を artifact 用の文字列へ変換する" },
  "引数": { "certainty": "変換する確からしさ" },
  "戻り値": { "string_view": "列挙名と同じ固定文字列" }
}
*/
std::string_view to_string(ScoreCertainty certainty) noexcept;

/*
{
  "責務": { "parse_score_semantic": "文字列から ScoreSemantic を復元する" },
  "引数": { "text": "to_string が返す文字列" },
  "戻り値": { "optional<ScoreSemantic>": "認識できれば値、できなければ空" }
}
*/
std::optional<ScoreSemantic> parse_score_semantic(std::string_view text) noexcept;

/*
{
  "責務": { "parse_score_perspective": "文字列から ScorePerspective を復元する" },
  "引数": { "text": "to_string が返す文字列" },
  "戻り値": { "optional<ScorePerspective>": "認識できれば値、できなければ空" }
}
*/
std::optional<ScorePerspective> parse_score_perspective(std::string_view text) noexcept;

/*
{
  "責務": { "parse_score_certainty": "文字列から ScoreCertainty を復元する" },
  "引数": { "text": "to_string が返す文字列" },
  "戻り値": { "optional<ScoreCertainty>": "認識できれば値、できなければ空" }
}
*/
std::optional<ScoreCertainty> parse_score_certainty(std::string_view text) noexcept;

/*
{
  "責務": { "validate_score": "スコアの数値と尺度が契約を満たすかを検査する" },
  "処理": [
    "value が有限数であることを確認する",
    "Value/Q/WinDrawLoss は [-1, 1] に収まることを確認する",
    "DiscDifference は整数値であることを確認する",
    "scale_id が空でないことを確認する"
  ],
  "引数": { "score": "検査するスコア" },
  "戻り値": { "bool": "契約を満たせば true" },
  "補足": [
    "DiscDifference の値域（盤面の石数差）は盤面サイズに依存するため、ここでは整数性のみ検査する"
  ]
}
*/
bool validate_score(const ScoreValue& score) noexcept;

/*
{
  "責務": { "convert_perspective": "スコアの符号を別の視点へ付け替える" },
  "処理": [
    "現在の視点と目標の視点を、手番・根のプレイヤーを使って絶対的なプレイヤーへ解決する",
    "解決結果が異なる場合だけ符号を反転する"
  ],
  "引数": {
    "score": "変換元のスコア",
    "target": "変換先の視点",
    "side_to_move": "局面の手番",
    "root_player": "探索の根のプレイヤー"
  },
  "戻り値": { "ScoreValue": "視点だけを変えたスコア（semantic・certainty・scale_id は保持）" },
  "補足": [
    "RootPlayer は root_player を通して解決する",
    "None は他の視点へ変換できない。同じ None への変換だけ許す"
  ],
  "エラー": { "invalid_argument": "None と他の視点の間の変換を要求した時" }
}
*/
ScoreValue convert_perspective(
    const ScoreValue& score,
    ScorePerspective target,
    Player side_to_move,
    Player root_player);

/*
{
  "責務": { "negate_for_negamax": "ネガマックス探索で親子間に渡す符号反転を行う" },
  "処理": ["value の符号だけを反転し、他のフィールドは保持する"],
  "引数": { "score": "反転元のスコア" },
  "戻り値": { "ScoreValue": "符号を反転したスコア" },
  "補足": [
    "perspective を変えない。SideToMove は手番が入れ替わった時点で基準が変わるため、呼び出し側が意味を確認する",
    "視点を絶対的に変えたい場合は convert_perspective を使う"
  ]
}
*/
ScoreValue negate_for_negamax(const ScoreValue& score) noexcept;

}  // namespace kadoka::othello
