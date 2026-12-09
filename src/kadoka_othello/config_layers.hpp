#pragma once

#include <map>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "ConfigEntry": "設定の1項目（名前空間つきの鍵と値）。鍵は ns.name の形（#432）" },
  "フィールド": {
    "key": "名前空間つきの鍵（例: search.budget_ms）",
    "value": "値（文字列として比べる）"
  }
}
*/
struct ConfigEntry {
    std::string key;
    std::string value;
};

/*
{
  "責務": { "ConfigLayer": "優先順位の1段（既定・family・profile・個別指定など）の設定の集まり（#432）" },
  "フィールド": {
    "name": "段の名前（例: defaults・family・profile・override）。空は不可",
    "entries": "この段の設定。同じ段の中で同じ鍵を2回書くことは許さない"
  }
}
*/
struct ConfigLayer {
    std::string name;
    std::vector<ConfigEntry> entries;
};

/*
{
  "責務": { "ResolvedConfigValue": "解決した設定の値と、それを決めた段の名前（#432）" },
  "フィールド": {
    "value": "最終的な値",
    "source": "値を決めた段の名前（最も後ろの段）"
  }
}
*/
struct ResolvedConfigValue {
    std::string value;
    std::string source;
};

/*
{
  "責務": { "resolve_config": "複数の段の設定を、後ろの段ほど優先して1つにまとめる（#432）" },
  "処理": [
    "各段の鍵が ns.name の形（名前空間と名前が空でなく、ドットを1つ含む）であることを確かめる",
    "同じ段の中で同じ鍵が2回現れたら拒否する（どちらが正しいか決められないため）",
    "後ろの段の値が前の段の値を上書きし、どの段が決めたかを source に残す"
  ],
  "引数": { "layers": "前から順に並べた段（既定が先頭、個別指定が末尾）" },
  "戻り値": { "map<string, ResolvedConfigValue>": "鍵ごとの解決後の値" },
  "エラー": { "invalid_argument": "段の名前が空、鍵の形が不正、同じ段で鍵が重複する時" }
}
*/
[[nodiscard]] std::map<std::string, ResolvedConfigValue> resolve_config(
    const std::vector<ConfigLayer>& layers);

}  // namespace kadoka::othello
