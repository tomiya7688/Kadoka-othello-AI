#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {

// control profile の書式の版。書式を変えたら版を上げ、既存の fingerprint を変えない
inline constexpr std::string_view kControlProfileFormat = "kadoka.control.v1";

/*
{
  "責務": { "ControlProfile": "比較の基準（control）になる AI の identity を表す。strategy と版を固定し、強化していないことを監査できる形にする（#293）" },
  "フィールド": {
    "id": "AI の ID（例: kadoka.random）",
    "version": "control の版（例: 0.1.0）",
    "strategy": "戦略の名前。禁止語（feature・eval・book・search など）を含めない",
    "uses_legal_moves": "合法手の一覧を使うか。control は合法手から選ぶ前提で true",
    "declared_inputs": "AI が使ってよい入力の名前。既定は board・side_to_move・legal_moves"
  },
  "補足": [
    "値に区切り文字（| = , 改行）を含めない。含むと書式が曖昧になるため拒否する",
    "fingerprint は canonical_control_profile の文字列から作る（fingerprint_bytes）"
  ]
}
*/
struct ControlProfile {
    std::string id;
    std::string version;
    std::string strategy;
    bool uses_legal_moves{true};
    std::vector<std::string> declared_inputs{"board", "side_to_move", "legal_moves"};
};

/*
{
  "責務": { "random_control_profile": "Random AI（kadoka.random）の control profile を返す（#293）" },
  "処理": ["合法手から一様に選ぶ戦略を、版 0.1.0 で固定した profile を作る"],
  "戻り値": { "ControlProfile": "Random AI の profile" },
  "副作用": "なし",
  "補足": ["この値を変えたら版を上げ、League の baseline を登録し直す"]
}
*/
[[nodiscard]] ControlProfile random_control_profile();

/*
{
  "責務": { "canonical_control_profile": "profile を正準な文字列へ変換する。fingerprint の元になる（#293）" },
  "処理": [
    "値に区切り文字が無いことを確かめる",
    "kadoka.control.v1| で始め、フィールドを固定順に | で区切って並べる",
    "declared_inputs は , で並べる"
  ],
  "引数": { "profile": "変換する profile" },
  "戻り値": { "string": "正準な文字列" },
  "エラー": "値に区切り文字が含まれる、id・version・strategy が空の時は std::invalid_argument"
}
*/
[[nodiscard]] std::string canonical_control_profile(const ControlProfile& profile);

/*
{
  "責務": { "control_profile_fingerprint": "profile の内容から fingerprint を作る。control の identity を固定する（#293）" },
  "処理": ["canonical_control_profile の文字列を fingerprint_bytes へ渡す"],
  "引数": { "profile": "識別する profile" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "エラー": "canonical_control_profile と同じ条件で std::invalid_argument"
}
*/
[[nodiscard]] std::string control_profile_fingerprint(const ControlProfile& profile);

/*
{
  "責務": { "audit_no_strengthening": "control が強化されていないかを監査し、違反の一覧を返す（#293）" },
  "処理": [
    "strategy に禁止語（feature・eval・book・search・minimax・mcts・rollout）が含まれるかを見る",
    "uses_legal_moves が false なら違反にする（control は合法手の前提を変えない）",
    "declared_inputs に既定以外の入力が含まれるかを見る"
  ],
  "引数": { "profile": "監査する profile" },
  "戻り値": { "vector<string>": "違反の説明。空なら違反なし" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> audit_no_strengthening(const ControlProfile& profile);

/*
{
  "責務": { "audit_observed_inputs": "実行時に観測した入力が、宣言された入力の範囲内かを検査する。意図しない特徴量への依存を検出する（#293）" },
  "処理": [
    "observed の各名前が profile の declared_inputs に含まれるかを見る",
    "含まれない名前は違反として説明文を作る"
  ],
  "引数": {
    "profile": "宣言された入力を持つ profile",
    "observed": "実行時に観測した入力の名前"
  },
  "戻り値": { "vector<string>": "宣言されていない入力の説明。空なら違反なし" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<std::string> audit_observed_inputs(
    const ControlProfile& profile,
    const std::vector<std::string>& observed);

}  // namespace kadoka::othello
