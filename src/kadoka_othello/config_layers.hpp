#pragma once

#include <map>
#include <set>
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

/*
{
  "責務": { "dump_effective_config": "解決後の設定を、鍵の順に1行ずつの文字列にする（effective config dump・#432）" },
  "処理": ["鍵の昇順に、'鍵 = 値 (段)' の形で書く"],
  "引数": { "resolved": "resolve_config の結果" },
  "戻り値": { "vector<string>": "1 行ずつの設定。空なら空の並び" }
}
*/
/*
{
  "責務": { "resolve_config_strict": "宣言された鍵の集合だけを受け入れて設定を解決する。知らない鍵は既定値で埋めず拒否する（#432・unknown key policy）" },
  "処理": [
    "各段の鍵が known_keys に含まれることを確かめる（含まなければ拒否する）",
    "その後は resolve_config と同じ規則で解決する"
  ],
  "引数": {
    "layers": "前から順に並べた段",
    "known_keys": "宣言された鍵の集合"
  },
  "戻り値": { "map<string, ResolvedConfigValue>": "解決後の設定" },
  "エラー": { "invalid_argument": "宣言されていない鍵がある時、または resolve_config と同じ理由" }
}
*/
[[nodiscard]] std::map<std::string, ResolvedConfigValue> resolve_config_strict(
    const std::vector<ConfigLayer>& layers,
    const std::set<std::string>& known_keys);

[[nodiscard]] std::vector<std::string> dump_effective_config(
    const std::map<std::string, ResolvedConfigValue>& resolved);

/*
{
  "責務": { "effective_config_fingerprint": "解決後の設定の鍵と値から fingerprint を作る（#432・fingerprint integration）" },
  "処理": [
    "鍵と値だけを、鍵の昇順・長さ付きで並べる",
    "値を決めた段（source）は含めない。挙動を変えるのは値であり、段の名前は出所の情報だから"
  ],
  "引数": { "resolved": "resolve_config の結果" },
  "戻り値": { "string": "fnv1a64:<16桁>" }
}
*/
[[nodiscard]] std::string effective_config_fingerprint(
    const std::map<std::string, ResolvedConfigValue>& resolved);

}  // namespace kadoka::othello
