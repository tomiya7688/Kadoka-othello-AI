#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/candidate_randomizer.hpp"
#include "kadoka_othello/glicko2.hpp"

namespace kadoka::othello::strength {

// 強さ帯 profile 一式の版。profile の値を変えたら上げる（reproducible config/version。Issue #107）
inline constexpr const char* kStrengthProfileSetVersion = "strength-profiles.v1";

/*
{
  "責務": { "strength_profile_names": "強さ帯 profile の名前を、強い順に並べて返す（#107）" },
  "処理": [
    "deterministic・low・medium・high の順に返す。deterministic が最も強く、high が最も揺らぎが大きく弱い",
    "揺らぎ（diversity）はこの逆順に増える"
  ],
  "戻り値": "profile 名の一覧（強い順）",
  "副作用": "なし",
  "エラー": "なし"
}
*/
std::vector<std::string> strength_profile_names();

/*
{
  "責務": { "make_strength_profile_set": "強さ帯 profile 一式を、強い順に作る（#107）" },
  "処理": [
    "strength_profile_names の順に randomizer::make_default_profile で作る",
    "作った各 profile は validate_profile を通っている"
  ],
  "戻り値": "RandomizerProfile の一覧（強い順）",
  "副作用": "なし",
  "エラー": "なし（既定値が検査に通らない時は std::invalid_argument）"
}
*/
std::vector<randomizer::RandomizerProfile> make_strength_profile_set();

/*
{
  "責務": { "strength_profile_set_fingerprint": "profile 一式の設定と版から fingerprint を作る（reproducible config/version。#107）" },
  "処理": [
    "一式の各 profile について profile_fingerprint を求め、名前・順序と一緒に連結する",
    "連結した文字列に kStrengthProfileSetVersion を前置し、fingerprint_bytes で要約する"
  ],
  "引数": { "profiles": "fingerprint を作る profile 一式（順序も含めて対象）" },
  "戻り値": "fingerprint 文字列（fnv1a64:で始まる）",
  "副作用": "なし",
  "エラー": "なし（検査は呼び出し側の責務）",
  "補足": ["設定値を 1 つでも変えると fingerprint も変わる。校正結果と一緒に保存して取り違えを検出する"]
}
*/
std::string strength_profile_set_fingerprint(const std::vector<randomizer::RandomizerProfile>& profiles);

/*
{
  "責務": { "AnchorGame": "基準（anchor）の参加者との1局の結果を、profile 側の視点で表す（#107）" },
  "フィールド": {
    "profile_id": "対局した強さ帯 profile の名前（strength_profile_names のいずれか）",
    "profile_score": "profile 側の得点。勝ち 1.0、引き分け 0.5、負け 0.0"
  },
  "補足": ["合成データや実対局の結果を同じ形で渡す。実対局の測定は #107 の範囲外"]
}
*/
struct AnchorGame {
    std::string profile_id;
    double profile_score{0.0};
};

/*
{
  "責務": { "ProfileRatingEstimate": "校正の結果として1つの強さ帯 profile の Glicko-2 と対局数を保持する（#107）" },
  "フィールド": {
    "profile_id": "profile の名前",
    "profile_version": "校正に使った profile の版",
    "rating": "校正後の Glicko-2（rating・RD・volatility）",
    "games・wins・losses・draws": "基準との対局数と勝敗。games は wins + losses + draws と一致する"
  }
}
*/
struct ProfileRatingEstimate {
    std::string profile_id;
    std::uint32_t profile_version{1};
    Glicko2Rating rating;
    std::size_t games{0};
    std::size_t wins{0};
    std::size_t losses{0};
    std::size_t draws{0};
};

/*
{
  "責務": { "calibrate_profile_ratings": "基準の参加者との対局結果から、強さ帯 profile ごとの Glicko-2 を推定する（#107）" },
  "処理": [
    "基準の rating・RD・σ が有限で、RD と σ が正であることを確かめる（不正なら拒否）",
    "各 AnchorGame の profile_id が強さ帯の名前にあることと、profile_score が 0・0.5・1 のいずれかであることを確かめる",
    "profile ごとに、基準との対局を 1 つの rating period として glicko2_update に渡す（初期値は Glicko2Rating の既定値）",
    "対局がない profile は初期値のまま RD だけが広がる（glicko2_update の仕様）",
    "結果は strength_profile_names の順（強い順）に並べる"
  ],
  "引数": {
    "games": "基準との対局結果の一覧。順序は結果に影響しない（同じ period の中で扱う）",
    "anchor": "基準の参加者の Glicko-2。対局中は固定値として扱う"
  },
  "戻り値": "強さ帯 profile ごとの校正結果（強い順）",
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "基準の値が不正、profile 名が未知、得点が 0・0.5・1 以外の時"
  },
  "補足": [
    "同じ入力なら同じ結果になる（浮動小数の計算順は固定）",
    "実対局の rating 測定はこの関数の外で行い、結果だけを渡す"
  ]
}
*/
std::vector<ProfileRatingEstimate> calibrate_profile_ratings(const std::vector<AnchorGame>& games,
                                                             const Glicko2Rating& anchor);

}  // namespace kadoka::othello::strength
