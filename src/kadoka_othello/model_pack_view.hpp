#pragma once

#include <functional>
#include <string>
#include <string_view>

#include "kadoka_othello/model_pack_catalog.hpp"
#include "kadoka_othello/model_pack_manifest.hpp"

namespace kadoka::othello {

// Advanced が強さの保証ではないことを示す常設の文（#341）
inline constexpr std::string_view kAdvancedNotice =
    "Advanced は資源を多く使う区分です。強さが上がることを保証するものではありません。";

// 利用できない理由の文を作る hook。空の文字列を返せば既定の文を使う（#341）
using UnavailableLabelHook = std::function<std::string(std::string_view reason)>;

/*
{
  "責務": { "ModelPackView": "一覧の 1 件を表示するための文字列の集まり。強さ・資源の区分・導入の状態を別々の項目で持つ（#341）" },
  "フィールド": {
    "title": "id と版",
    "class_label": "区分（標準・Advanced）。Advanced には資源の区分であることを添える",
    "strength_label": "強さの目安。宣言が無ければ『未評価』。資源の区分とは別の項目",
    "resource_label": "資源の要求（メモリ・VRAM・GPU・CPU・想定時間）。未宣言の項目は『未宣言』と書く",
    "board_label": "対応する盤面",
    "variant_label": "対応する規則",
    "size_label": "成果物の合計サイズ（Standard は『同梱』）",
    "download_required": "導入に取得が必要なら true（Advanced で未導入）",
    "available": "今すぐ選べるなら true（導入済みかつ互換）",
    "unavailable_label": "選べない時の理由の文。選べるなら空",
    "advanced_notice": "Advanced の時だけ入る、強さではないことの説明"
  }
}
*/
struct ModelPackView {
    std::string title;
    std::string class_label;
    std::string strength_label;
    std::string resource_label;
    std::string board_label;
    std::string variant_label;
    std::string size_label;
    bool download_required{false};
    bool available{false};
    std::string unavailable_label;
    std::string advanced_notice;
};

/*
{
  "責務": { "build_model_pack_view": "宣言と一覧の 1 件から、表示用の ModelPackView を作る（#341）" },
  "処理": [
    "区分は標準と Advanced で書き分け、Advanced には資源の区分であって強さではないことを添える",
    "強さの目安は宣言の strength_estimate を使い、資源の文とは別の項目にする",
    "資源は宣言された項目だけを書き、未宣言は『未宣言』と書く（0 と表示しない）",
    "未導入の Advanced は取得が必要と示す。選べない理由は hook の文を優先し、空なら既定の文を使う"
  ],
  "引数": {
    "manifest": "表示する宣言",
    "entry": "カタログの一覧の 1 件（導入の状態と互換性）",
    "unavailable_hook": "理由の文を作る hook（省略可能）"
  },
  "戻り値": { "ModelPackView": "表示用の文字列の集まり" }
}
*/
[[nodiscard]] ModelPackView build_model_pack_view(
    const ModelPackManifest& manifest,
    const CatalogEntry& entry,
    const UnavailableLabelHook& unavailable_hook = {});

}  // namespace kadoka::othello
