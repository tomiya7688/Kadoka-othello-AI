#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello::randomizer_gate {

// Randomizer AI の promotion gate の判定規則の版。判定規則を変えたら版を上げる（#108）
inline constexpr const char* kRandomizerPromotionGateVersion = "randomizer_promotion_gate.v1";

/*
{
  "責務": { "RandomizerSliceEvidence": "色と盤面サイズの 1 slice（例: black_8x8）の判定材料を保持する（#108）" },
  "フィールド": {
    "name": "slice の名前（例: black_8x8）。判定の報告と required_slices で使う",
    "strength": "目標の強さの帯を見るための、基準（参照 AI）に対する対戦成績（候補の視点）",
    "positions": "blunder と多様性を数えた局面数。0 の時は判定に使えない",
    "candidate_major_blunders": "候補が大悪手を選んだ局面数",
    "base_major_blunders": "deterministic base（多様性なし）が同じ局面で大悪手を選んだ局面数",
    "diverse_positions": "候補の選択が deterministic base の選択と異なった局面数（多様性の指標）",
    "deterministic_matches": "多様性を切った時に deterministic base と一致した局面数",
    "deterministic_total": "deterministic 一致を検査した局面数"
  },
  "補足": ["数値は合成データか計測済みの件数だけを入れる。実対局の測定はこの module の外で行う"]
}
*/
struct RandomizerSliceEvidence {
    std::string name;
    dan_gate::MatchStat strength;
    std::size_t positions{0};
    std::size_t candidate_major_blunders{0};
    std::size_t base_major_blunders{0};
    std::size_t diverse_positions{0};
    std::size_t deterministic_matches{0};
    std::size_t deterministic_total{0};
};

/*
{
  "責務": { "RandomizerGateProfile": "Randomizer AI の promotion gate の判定規則と閾値を保持する（#108）" },
  "フィールド": {
    "version": "判定規則の版。報告に必ず残す",
    "required_slices": "必須の slice 名（例: black_8x8・white_8x8）。入力に無ければ insufficient_evidence として不合格",
    "z": "Wilson 区間の z 値（既定 1.96 は両側 95%）",
    "band_low": "得点率の Wilson 下限がこの値以上であることを要求する（目標の強さの帯の下端）",
    "band_high": "得点率の Wilson 上限がこの値以下であることを要求する（目標の強さの帯の上端）",
    "min_games": "帯の判定に必要な最小対局数。未満は insufficient_evidence",
    "min_diversity": "diverse_positions ÷ positions の下限。多様性が無い候補を昇格させないため",
    "max_major_blunder_rate": "候補の大悪手率の上限（絶対値）",
    "max_blunder_increase": "候補の大悪手率から deterministic base の大悪手率を引いた値の上限。多様性を上げても悪化させないため",
    "min_deterministic_match": "deterministic 一致率の下限。既定 1.0（一致しなければ不合格）"
  },
  "補足": ["既定値は初期値。実測後に見直す時は version を上げる"]
}
*/
struct RandomizerGateProfile {
    std::string version{kRandomizerPromotionGateVersion};
    std::vector<std::string> required_slices{"black_8x8", "white_8x8"};
    double z{1.96};
    double band_low{0.40};
    double band_high{0.65};
    std::size_t min_games{200};
    double min_diversity{0.10};
    double max_major_blunder_rate{0.05};
    double max_blunder_increase{0.0};
    double min_deterministic_match{1.0};
};

/*
{
  "責務": { "RandomizerGateCheck": "1 つの判定条件の結果を保持する（#108）" },
  "フィールド": {
    "name": "判定条件の名前（strength_band・diversity_minimum・blunder_max・blunder_not_increased・deterministic_base_match・required_slice）",
    "slice": "判定した slice の名前。slice に依らない条件は空",
    "passed": "条件を満たせば true",
    "reason": "不合格の機械可読な理由コード（空なら合格）",
    "detail": "人が読むための補足（数値の内訳）"
  },
  "補足": ["reason は insufficient_evidence・strength_out_of_band・diversity_below_minimum・blunder_over_max・blunder_increased・deterministic_mismatch・slice_missing のいずれか"]
}
*/
struct RandomizerGateCheck {
    std::string name;
    std::string slice;
    bool passed{false};
    std::string reason;
    std::string detail;
};

/*
{
  "責務": { "RandomizerGateReport": "Randomizer AI の promotion gate の判定結果。全条件の一覧と合否を保持する（#108）" },
  "フィールド": {
    "version": "使った判定規則の版",
    "passed": "全条件が合格した時だけ true",
    "checks": "判定条件の結果の一覧（途中で止めず全部を残す）"
  }
}
*/
struct RandomizerGateReport {
    std::string version;
    bool passed{false};
    std::vector<RandomizerGateCheck> checks;
};

/*
{
  "責務": { "make_default_profile": "Randomizer promotion gate の既定の profile を返す（#108）" },
  "処理": ["既定値（帯 0.40〜0.65、多様性 0.10 以上、大悪手率 0.05 以下、増加 0 以下）を持つ profile を返す"],
  "戻り値": { "RandomizerGateProfile": "既定の判定規則" },
  "副作用": "なし"
}
*/
[[nodiscard]] RandomizerGateProfile make_default_profile();

/*
{
  "責務": { "validate_slice": "1 slice の内訳が矛盾しないかを確かめる（矛盾した入力で誤った合否を出さないため）" },
  "処理": [
    "対局の内訳が対局数と一致し、名前が空でないことを確かめる",
    "各件数が局面数以下で、deterministic 一致数が検査数以下であることを確かめる"
  ],
  "引数": { "slice": "検査する slice の判定材料" },
  "戻り値": { "void": "矛盾が無ければ何もしない" },
  "エラー": "std::invalid_argument: 名前が空、内訳が不一致、件数が局面数を超える時"
}
*/
void validate_slice(const RandomizerSliceEvidence& slice);

/*
{
  "責務": { "validate_profile": "判定規則の値が意味を持つかを確かめる（閾値の誤設定で通さないため）" },
  "処理": [
    "z が 0 より大きく、帯の下端が上端より小さく、0〜1 に収まることを確かめる",
    "多様性・大悪手率・deterministic 一致率の閾値が 0〜1 に収まることを確かめる",
    "必須 slice が 1 つ以上あり、対局数の下限が 1 以上であることを確かめる"
  ],
  "引数": { "profile": "検査する判定規則" },
  "戻り値": { "void": "妥当なら何もしない" },
  "エラー": "std::invalid_argument: 閾値が範囲の外、または必須 slice が空の時"
}
*/
void validate_profile(const RandomizerGateProfile& profile);

/*
{
  "責務": { "evaluate_randomizer_promotion": "Randomizer AI の promotion gate を全 slice に行い、結果を 1 つの報告にまとめる（#108）" },
  "処理": [
    "必須 slice が入力に揃っているかを確かめる（無ければ slice_missing）",
    "各 slice の得点率の Wilson 区間が帯に収まるか（strength_band）、対局数が足りるか（insufficient_evidence）を確かめる",
    "多様性（diverse_positions ÷ positions）が下限以上か（diversity_minimum）を確かめる",
    "候補の大悪手率が上限以下か（blunder_max）、deterministic base より増えていないか（blunder_not_increased）を確かめる",
    "deterministic 一致率が下限以上か（deterministic_base_match）を確かめる",
    "全条件を検査し、途中で止めない。全 slice が全条件を通った時だけ passed を true にする"
  ],
  "引数": {
    "slices": "slice ごとの判定材料",
    "profile": "判定規則"
  },
  "戻り値": { "RandomizerGateReport": "判定結果と全条件の一覧" },
  "副作用": "なし",
  "エラー": "validate_slice・validate_profile が投げる std::invalid_argument をそのまま投げる（fail closed）"
}
*/
[[nodiscard]] RandomizerGateReport evaluate_randomizer_promotion(const std::vector<RandomizerSliceEvidence>& slices,
                                                                 const RandomizerGateProfile& profile);

}  // namespace kadoka::othello::randomizer_gate
