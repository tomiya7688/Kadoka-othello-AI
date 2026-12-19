#pragma once

#include <string>
#include <string_view>

#include "kadoka_othello/presentation.hpp"
#include "kadoka_othello/turn_state.hpp"

namespace kadoka::othello::presentation {

inline constexpr const char* kPresentationSettingsFormat = "kadoka.presentation_settings.v1";

/*
{
  "責務": { "SettingsLoadResult": "設定の読み込み結果。欠けた値は既定値で補い、その事実を返す（#134）" },
  "フィールド": {
    "settings": "読み込んだ設定（欠けた値は既定値）",
    "used_default": "1 つでも既定値で補ったか",
    "reason": "既定値で補った理由の名前を、カンマで区切って並べたもの（補っていない時は空）"
  }
}
*/
struct SettingsLoadResult {
    PresentationSettings settings{};
    bool used_default{false};
    std::string reason;
};

/*
{
  "責務": { "presentation_settings_to_json": "設定を JSON の文字列にする（保存の形式）（#134）" },
  "処理": [
    "format・obake_mode・black_character・white_character の順のオブジェクトを作る",
    "文字列は json_quote で書く"
  ],
  "引数": { "settings": "保存する設定" },
  "戻り値": { "string": "1 行の JSON 文字列" }
}
*/
[[nodiscard]] std::string presentation_settings_to_json(const PresentationSettings& settings);

/*
{
  "責務": { "presentation_settings_from_json": "保存された設定を読む。壊れていても例外を投げず既定値で返す（#134）" },
  "処理": [
    "JSON として読めなければ既定値（おばけモード OFF）を返し、理由を記録する",
    "format が違えば既定値を返す",
    "obake_mode が無い・真偽値でなければ OFF、キャラクターの名前が無い・文字列でなければ既定の名前を使う"
  ],
  "引数": { "text": "保存された JSON の文字列" },
  "戻り値": { "SettingsLoadResult": "読み込んだ設定と既定値で補った事実" },
  "補足": ["既定値はおばけモード OFF。標準の挙動を壊さないための安全側の既定"]
}
*/
[[nodiscard]] SettingsLoadResult presentation_settings_from_json(std::string_view text);

/*
{
  "責務": { "SettingsHolder": "対局中の設定変更を、手番の境界でだけ反映する（#134）" },
  "処理": [
    "request は次の設定を保留する。active には影響しない",
    "commit_at_turn_boundary は手の段階が Idle の時だけ保留を反映する"
  ],
  "フィールド": {
    "active_": "今の対局で使う設定",
    "pending_": "保留中の次の設定",
    "has_pending_": "保留があるか"
  },
  "補足": ["演出の途中で変えると石の置き方がずれるため、次の手番の開始まで待つ"]
}
*/
class SettingsHolder {
public:
    /*
    {
      "責務": { "SettingsHolder": "初期の設定で作る" },
      "引数": { "initial": "最初に使う設定" }
    }
    */
    explicit SettingsHolder(PresentationSettings initial);

    /*
    {
      "責務": { "active": "今使っている設定を返す" },
      "戻り値": { "PresentationSettings": "有効な設定" }
    }
    */
    [[nodiscard]] const PresentationSettings& active() const noexcept;

    /*
    {
      "責務": { "has_pending": "反映待ちの変更があるか" },
      "戻り値": { "bool": "保留がある時だけ真" }
    }
    */
    [[nodiscard]] bool has_pending() const noexcept;

    /*
    {
      "責務": { "request": "次の設定を保留する。対局中でも有効な設定はすぐには変わらない" },
      "引数": { "next": "次に使う設定" }
    }
    */
    void request(PresentationSettings next);

    /*
    {
      "責務": { "commit_at_turn_boundary": "手番の境界（Idle）でだけ保留を有効にする" },
      "処理": [
        "state が Idle の時、保留があれば active に写し、保留を消す",
        "それ以外（演出中・終局）は何もしない"
      ],
      "引数": { "state": "今の手の段階" },
      "戻り値": { "bool": "反映したか" }
    }
    */
    bool commit_at_turn_boundary(TurnState state);

private:
    PresentationSettings active_;
    PresentationSettings pending_;
    bool has_pending_{false};
};

}  // namespace kadoka::othello::presentation
