#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello {

// 防御型ラベル（badness / risk / collapse）の書式版。読み書きの両方でこの版だけを受け付ける
inline constexpr int kDefensiveLabelVersion = 1;

// 防御型ラベルの JSON の format 名
inline constexpr std::string_view kDefensiveLabelFormat = "kadoka.defensive_label.v1";

// ラベルの作り方の版。教師の regret と閾値だけから決める（再評価で危険度を教師化する）
inline constexpr std::string_view kDefensiveLabelCriterion = "teacher_regret:v1";

// 信頼度の基準値（教師の品質ごと）。値が小さいほど弱い教師で、確からしさも下がる
inline constexpr double kDefensiveConfidenceT0 = 1.0;
inline constexpr double kDefensiveConfidenceT1 = 0.9;
inline constexpr double kDefensiveConfidenceT2 = 0.75;
inline constexpr double kDefensiveConfidenceT3 = 0.5;

/*
{
  "責務": { "DefensiveLabelSource": "防御型ラベルの出所（教師の品質を、学習が読む名前に写したもの）を表す" },
  "補足": [
    "Exact: T0。完全読みの結果",
    "StrongSearch: T1。決定的な深い探索の結果",
    "MultiEngine: T2。2つ以上のエンジン評価の集約（分散を使える）",
    "SingleEngine: T3。エンジン評価が1つだけ（分散は使えない）"
  ]
}
*/
enum class DefensiveLabelSource {
    Exact = 0,
    StrongSearch = 1,
    MultiEngine = 2,
    SingleEngine = 3,
};

/*
{
  "責務": { "DefensiveLabelThresholds": "盤面サイズごとの risk と collapse の閾値を1組で保持する" },
  "処理": [
    "risk の閾値（eval_drop）以上を危険な手、collapse の閾値以上を壊滅的な手とする",
    "collapse の閾値は risk の閾値以上であること"
  ],
  "フィールド": {
    "board_size": "盤面の一辺（6・8・10 のいずれか）",
    "risk": "危険と判定する regret の下限（教師の評価値の単位）",
    "collapse": "壊滅的と判定する regret の下限（risk 以上）"
  },
  "補足": "既定値は暫定の目安である。#280 の校正で見直す。値を変えたら版を上げ、テストの期待値も同時に更新する"
}
*/
struct DefensiveLabelThresholds {
    std::size_t board_size{0};
    double risk{0.0};
    double collapse{0.0};
};

/*
{
  "責務": { "DefensiveLabelRow": "合法手1つ分の防御型の教師（badness・risk・collapse・信頼度と出所）を表す。JSON Lines の1行に対応する" },
  "処理": [
    "eval_drop は教師の regret（最善値との差。0 以上）",
    "badness は eval_drop を collapse の閾値で割り、1 で頭打ちにした値（0〜1）",
    "risk と collapse は閾値以上かどうかの 0/1 の判定",
    "risk_probability と collapse_probability は、分散（value_stddev）があれば正規分布の超過確率、無ければ 0/1 の判定と同じ値"
  ],
  "フィールド": {
    "schema_version": "書式版（kDefensiveLabelVersion）",
    "label_id": "元の教師ラベルの ID",
    "game_id": "元の対局 ID",
    "ply": "局面の手数",
    "board_size": "盤面の一辺（6・8・10）",
    "move": "評価した合法手の座標",
    "teacher_quality": "元の教師の品質名（T0_exact など）",
    "label_source": "出所（exact・strong_search・multi_engine・single_engine）",
    "exact": "完全読みの結果なら真（T0 の時だけ真）",
    "engine_count": "候補の評価に使ったエンジン評価の数",
    "criterion": "ラベルの作り方の版（kDefensiveLabelCriterion）",
    "eval_drop": "候補の regret（0 以上）",
    "value_stddev": "候補の評価の標準偏差。2件以上の評価が無ければ空",
    "risk_threshold": "使った risk の閾値",
    "collapse_threshold": "使った collapse の閾値",
    "badness": "0〜1 の悪さの目標",
    "risk": "risk の 0/1 判定",
    "risk_probability": "risk の確率（0〜1）",
    "collapse": "collapse の 0/1 判定",
    "collapse_probability": "collapse の確率（0〜1）",
    "confidence": "ラベルの信頼度（0〜1）。品質の基準値を、分散で割り引いたもの"
  }
}
*/
struct DefensiveLabelRow {
    int schema_version{kDefensiveLabelVersion};
    std::string label_id;
    std::string game_id;
    std::size_t ply{0};
    std::size_t board_size{0};
    Position move{};
    TeacherQuality teacher_quality{TeacherQuality::T0Exact};
    DefensiveLabelSource label_source{DefensiveLabelSource::Exact};
    bool exact{false};
    std::size_t engine_count{0};
    std::string criterion{std::string(kDefensiveLabelCriterion)};
    double eval_drop{0.0};
    std::optional<double> value_stddev;
    double risk_threshold{0.0};
    double collapse_threshold{0.0};
    double badness{0.0};
    bool risk{false};
    double risk_probability{0.0};
    bool collapse{false};
    double collapse_probability{0.0};
    double confidence{0.0};
};

/*
{
  "責務": { "DefensiveLabelBuild": "1つの教師ラベルから作った防御型ラベルの行と、regret が無くて作れなかった候補の数を保持する" },
  "フィールド": {
    "rows": "作れた候補ごとの行（合法手の順）",
    "skipped_without_regret": "regret が無い候補の数（行を作らない）"
  }
}
*/
struct DefensiveLabelBuild {
    std::vector<DefensiveLabelRow> rows;
    std::size_t skipped_without_regret{0};
};

/*
{
  "責務": { "defensive_label_thresholds": "盤面サイズに対応する risk と collapse の閾値を返す" },
  "引数": { "board_size": "盤面の一辺（6・8・10 のいずれか）" },
  "戻り値": { "DefensiveLabelThresholds": "その盤面サイズの閾値" },
  "エラー": { "invalid_argument": "6・8・10 以外の盤面サイズの時" }
}
*/
[[nodiscard]] DefensiveLabelThresholds defensive_label_thresholds(std::size_t board_size);

/*
{
  "責務": { "defensive_label_source_for_quality": "教師の品質から防御型ラベルの出所を決める" },
  "引数": { "quality": "元の教師の品質" },
  "戻り値": { "DefensiveLabelSource": "T0 は Exact、T1 は StrongSearch、T2 は MultiEngine、T3 は SingleEngine" },
  "エラー": { "invalid_argument": "T4（候補が無く、ラベルを作れない）の時" }
}
*/
[[nodiscard]] DefensiveLabelSource defensive_label_source_for_quality(TeacherQuality quality);

/*
{
  "責務": { "defensive_label_source_name": "出所を JSON 用の固定文字列にする" },
  "引数": { "source": "変換する出所" },
  "戻り値": { "string_view": "exact・strong_search・multi_engine・single_engine のいずれか" }
}
*/
[[nodiscard]] std::string_view defensive_label_source_name(DefensiveLabelSource source) noexcept;

/*
{
  "責務": { "build_defensive_label_rows": "教師ラベルの候補ごとに、badness・risk・collapse・信頼度を持つ防御型ラベルの行を作る" },
  "処理": [
    "ラベルの盤面サイズ・品質と exact の対応を検査する（T0 だけが exact、T4 は作らない）",
    "候補ごとに regret が無ければ数えるだけで行を作らない。負の regret は 0 とする",
    "分散が有れば正規分布の超過確率、無ければ 0/1 の判定で確率を出す",
    "信頼度は品質の基準値を 1 + 分散 / risk の閾値 で割り、0〜1 に収める"
  ],
  "引数": { "label": "元の教師ラベル（候補の regret・分散・エンジン数を使う）" },
  "戻り値": { "DefensiveLabelBuild": "作った行と、regret が無くて飛ばした候補の数" },
  "エラー": { "invalid_argument": "盤面サイズが 6・8・10 以外、T4 の時、または exact と品質が対応しない時" }
}
*/
[[nodiscard]] DefensiveLabelBuild build_defensive_label_rows(const TeacherLabel& label);

/*
{
  "責務": { "validate_defensive_label_row": "防御型ラベルの1行が書式・範囲・有限性・出所と品質の対応・閾値の一致を満たすか検査する" },
  "処理": [
    "書式版・盤面サイズ・盤内の座標・T4 でないこと・criterion を確かめる",
    "exact は T0 の時だけ真。出所と品質・エンジン数（T2 は2以上、T3 は1）の対応を確かめる",
    "閾値が盤面サイズの既定値と一致し、risk ≤ collapse であることを確かめる",
    "risk・collapse の 0/1 判定が閾値の比較と一致することを確かめる"
  ],
  "引数": { "row": "検査する行" },
  "エラー": { "invalid_argument": "上の規則のどれかに違反する時" }
}
*/
void validate_defensive_label_row(const DefensiveLabelRow& row);

/*
{
  "責務": { "defensive_label_row_to_json": "防御型ラベルの1行を JSON Lines の1行の文字列にする" },
  "処理": [
    "書く前に validate_defensive_label_row で検査する",
    "数値は 17 桁で書き、読み直しても同じ値になる",
    "項目の順序は固定（format を先頭に置く）"
  ],
  "引数": { "row": "書く行" },
  "戻り値": { "string": "1行の JSON 文字列（改行を含まない）" },
  "エラー": { "invalid_argument": "行が検査に通らない時" }
}
*/
[[nodiscard]] std::string defensive_label_row_to_json(const DefensiveLabelRow& row);

/*
{
  "責務": { "defensive_label_row_from_json": "defensive_label_row_to_json の出力を読み直す（厳密な JSON 読み取り・未知の書式版は拒否）" },
  "引数": { "text": "1行の JSON 文字列" },
  "戻り値": { "DefensiveLabelRow": "読み直した行（検査に通ったもの）" },
  "エラー": { "invalid_argument": "JSON として不正・format や版が違う・項目が欠ける・検査に通らない時" }
}
*/
[[nodiscard]] DefensiveLabelRow defensive_label_row_from_json(std::string_view text);

}  // namespace kadoka::othello
