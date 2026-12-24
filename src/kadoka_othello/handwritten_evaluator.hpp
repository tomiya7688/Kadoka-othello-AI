#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "kadoka_othello/evaluator_core.hpp"

// 手書き評価の weight schema（Issue #92）。
// 既存の adapter（evaluator_features の #175〜#179、stable の #178）を evaluator_core の設定へ接続し、
// 6x6 / 8x8 / 10x10 の手書き weight を 1 つの設定として持つ。
// 学習済み parameter・checkpoint・棋譜由来の表は読まない。weight は人間が決めた固定値である。
namespace kadoka::othello::evalcore::handwritten {

// 手書き評価の設定の識別子（evaluator_id）
inline constexpr const char* kHandwrittenEvaluatorId = "handwritten_v1";

// 手書き評価の設定の版（weight の意味を変えたら上げる）
inline constexpr std::uint32_t kHandwrittenRevision = 1;

/*
{
  "責務": { "handwritten_feature_ids": "手書き評価に含める feature の識別子を昇順で返す" },
  "処理": ["mobility・frontier・corner・edge・parity・tempo・stable 系の 14 個を返す（evaluator_features の adapter と stable）"],
  "戻り値": { "vector<string>": "識別子の昇順の一覧（重複なし）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> handwritten_feature_ids();

/*
{
  "責務": { "build_handwritten_features": "手書き評価の feature 実装を作る（config の feature と同じ識別子・版）" },
  "処理": ["各 adapter（make_mobility_feature など）と make_stable_feature を作る"],
  "戻り値": { "vector<shared_ptr<IEvalFeature>>": "handwritten_feature_ids の順の feature 実装（版は全て 1）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::shared_ptr<IEvalFeature>> build_handwritten_features();

/*
{
  "責務": { "build_handwritten_config": "手書き評価の設定（weight schema）を作る。6・8・10 の profile と 1 つの interaction を含む" },
  "処理": [
    "全 feature を有効にして宣言する（識別子の昇順）",
    "盤面サイズごとに knot を 3 行置く（空きマス数 0・盤面面積の半分・盤面面積）。weight は人間が決めた固定値",
    "interaction は mobility と corner_access の積（weight は固定の 0.25）",
    "evalcore::validate_evaluator_config で検査してから返す"
  ],
  "戻り値": { "EvaluatorConfig": "検査済みの手書き評価の設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "内部の設定が検査に通らない時（通常は起きない）" }
}
*/
[[nodiscard]] EvaluatorConfig build_handwritten_config();

/*
{
  "責務": { "make_handwritten_evaluator": "手書き評価の設定と feature 実装から、評価器を作る" },
  "処理": ["build_handwritten_config と build_handwritten_features を渡して Evaluator を構築する（検査は Evaluator の構築時に行う）"],
  "戻り値": { "shared_ptr<Evaluator>": "構築した評価器" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "設定が不正な時（通常は起きない）" }
}
*/
[[nodiscard]] std::shared_ptr<Evaluator> make_handwritten_evaluator();

}  // namespace kadoka::othello::evalcore::handwritten
