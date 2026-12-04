#pragma once

#include <cstdint>
#include <memory>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/package.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "IAIEngineFactory": "package から、対局ごとに新しい AI の実体を作る（#444）" },
  "処理": [
    "読み込み済みの共有資源（モデルの設定など）は読み取り専用として持つ",
    "実体は create_match_instance ごとに作り、対局の状態を実体へ閉じ込める"
  ],
  "補足": [
    "作った実体は他の対局と共有しない。乱数・記憶・外部プロセスは実体ごとに別になる",
    "実装は package の種類（組み込み・外部プロセス・スクリプト）ごとに分かれる"
  ]
}
*/
class IAIEngineFactory {
public:
    virtual ~IAIEngineFactory() = default;

    /*
    {
      "責務": { "create_match_instance": "1対局分の AI の実体を新しく作る（#444）" },
      "引数": { "context": "対局の文脈。seed・game_id を実体へ渡す" },
      "戻り値": { "unique_ptr<IAIEngine>": "この対局だけが使う実体" },
      "副作用": "外部プロセスの実体では、この時点ではプロセスを起動しない（start_game か think で起動する）",
      "エラー": { "invalid_argument": "context が実体の作成に使えない時" }
    }
    */
    [[nodiscard]] virtual std::unique_ptr<IAIEngine> create_match_instance(
        const MatchAIContext& context) const = 0;
};

/*
{
  "責務": { "LoadedAIPackage": "読み込み済みの AI package。宣言と実体の作り方を持つ（#444）" },
  "フィールド": {
    "manifest": "読み込み時の宣言。読み込み後は変えない",
    "factory": "対局ごとの実体を作る工場。共有の読み取り専用資源を持つ"
  },
  "処理": [
    "実体は持たない。対局ごとに create_match_instance で作る",
    "同じ package から複数の対局の実体を作っても、互いの状態は混ざらない"
  ],
  "補足": ["旧 API の view() は撤去した。AIPackage が必要な時は作った実体から AIPackage{engine.get()} を作る"]
}
*/
struct LoadedAIPackage {
    AIPackageManifest manifest;
    std::shared_ptr<const IAIEngineFactory> factory;

    /*
    {
      "責務": { "create_match_instance": "この package の 1 対局分の AI の実体を作る（#444）" },
      "引数": { "context": "対局の文脈" },
      "戻り値": { "unique_ptr<IAIEngine>": "この対局だけが使う実体" },
      "エラー": { "logic_error": "factory を持たない時" }
    }
    */
    [[nodiscard]] std::unique_ptr<IAIEngine> create_match_instance(
        const MatchAIContext& context) const;
};

/*
{
  "責務": { "load_ai_package": "宣言から AI package を読み込み、共有資源と factory を用意する（#444）" },
  "処理": [
    "interface に応じた factory を作る",
    "組み込み AI のモデルや評価器の設定は、ここで一度だけ読む",
    "未知の組み込み AI や未実装の interface は読み込み時に拒否する"
  ],
  "引数": { "manifest": "検証済みの宣言" },
  "戻り値": { "LoadedAIPackage": "宣言と factory を持つ package" },
  "副作用": "モデルファイルを読む。外部プロセスは起動しない",
  "エラー": { "invalid_argument": "未知の組み込み AI の時", "runtime_error": "未実装の interface の時、またはモデルを読めない時" }
}
*/
[[nodiscard]] LoadedAIPackage load_ai_package(const AIPackageManifest& manifest);

}  // namespace kadoka::othello
