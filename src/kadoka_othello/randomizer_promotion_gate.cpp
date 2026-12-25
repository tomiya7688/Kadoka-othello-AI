#include "kadoka_othello/randomizer_promotion_gate.hpp"

#include <algorithm>
#include <cstddef>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/dan_strength_gate.hpp"

namespace kadoka::othello::randomizer_gate {
namespace {

// 小数の比較誤差を吸収する許容値（率の差の比較にだけ使う）
constexpr double kRateTolerance = 1e-12;

/*
{
  "責務": { "fixed4": "数値を小数点以下 4 桁の文字列にする（報告の detail を読みやすくするため）" },
  "引数": { "value": "文字列にする数値" },
  "戻り値": { "std::string": "小数点以下 4 桁の表記" },
  "副作用": "なし"
}
*/
std::string fixed4(double value) {
    std::ostringstream out;
    out.setf(std::ios::fixed);
    out.precision(4);
    out << value;
    return out.str();
}

/*
{
  "責務": { "make_check": "判定条件 1 つ分の結果を組み立てる（名前・slice・合否・理由・内訳を一度に揃えるため）" },
  "引数": {
    "name": "判定条件の名前",
    "slice": "slice の名前。slice に依らない条件は空",
    "passed": "合格かどうか",
    "reason": "不合格の理由コード。合格なら空",
    "detail": "内訳の説明"
  },
  "戻り値": { "RandomizerGateCheck": "組み立てた判定結果" },
  "副作用": "なし"
}
*/
RandomizerGateCheck make_check(const std::string& name, const std::string& slice, bool passed,
                               const std::string& reason, const std::string& detail) {
    RandomizerGateCheck check;
    check.name = name;
    check.slice = slice;
    check.passed = passed;
    check.reason = passed ? std::string() : reason;
    check.detail = detail;
    return check;
}

/*
{
  "責務": { "check_strength_band": "slice の得点率の Wilson 区間が目標の強さの帯に収まるかを確かめる" },
  "処理": [
    "対局数が min_games 未満なら insufficient_evidence で不合格",
    "下限は wilson_lower_bound、上限は勝敗を入れ替えた下限の 1 - 値で求める",
    "下限が band_low 以上かつ上限が band_high 以下なら合格"
  ],
  "引数": {
    "slice": "判定する slice",
    "profile": "判定規則"
  },
  "戻り値": { "RandomizerGateCheck": "strength_band の判定結果" },
  "副作用": "なし"
}
*/
RandomizerGateCheck check_strength_band(const RandomizerSliceEvidence& slice, const RandomizerGateProfile& profile) {
    if (slice.strength.games < profile.min_games) {
        return make_check("strength_band", slice.name, false, "insufficient_evidence",
                          "games=" + std::to_string(slice.strength.games) +
                              " min_games=" + std::to_string(profile.min_games));
    }
    // 勝ちと負けを入れ替えると得点率は 1 - p になるので、上限は反転した下限から求める
    dan_gate::MatchStat mirrored = slice.strength;
    mirrored.wins = slice.strength.losses;
    mirrored.losses = slice.strength.wins;
    const double lower = dan_gate::wilson_lower_bound(slice.strength, profile.z);
    const double upper = 1.0 - dan_gate::wilson_lower_bound(mirrored, profile.z);
    const bool inside = lower >= profile.band_low && upper <= profile.band_high;
    return make_check("strength_band", slice.name, inside, "strength_out_of_band",
                      "wilson=[" + fixed4(lower) + "," + fixed4(upper) + "] band=[" + fixed4(profile.band_low) + "," +
                          fixed4(profile.band_high) + "]");
}

/*
{
  "責務": { "check_diversity": "候補の選択が deterministic base と十分に異なるかを確かめる（多様性の下限）" },
  "処理": [
    "局面数が 0 なら insufficient_evidence で不合格",
    "diverse_positions ÷ positions が min_diversity 以上なら合格"
  ],
  "引数": {
    "slice": "判定する slice",
    "profile": "判定規則"
  },
  "戻り値": { "RandomizerGateCheck": "diversity_minimum の判定結果" },
  "副作用": "なし"
}
*/
RandomizerGateCheck check_diversity(const RandomizerSliceEvidence& slice, const RandomizerGateProfile& profile) {
    if (slice.positions == 0) {
        return make_check("diversity_minimum", slice.name, false, "insufficient_evidence", "positions=0");
    }
    const double diversity = static_cast<double>(slice.diverse_positions) / static_cast<double>(slice.positions);
    return make_check("diversity_minimum", slice.name, diversity + kRateTolerance >= profile.min_diversity,
                      "diversity_below_minimum",
                      "diversity=" + fixed4(diversity) + " min=" + fixed4(profile.min_diversity));
}

/*
{
  "責務": { "check_blunders": "候補の大悪手率が上限以下で、deterministic base より増えていないかを確かめる" },
  "処理": [
    "局面数が 0 なら insufficient_evidence で不合格",
    "候補の大悪手率が max_major_blunder_rate 以下なら blunder_max の合格",
    "候補の率から base の率を引いた値が max_blunder_increase 以下なら blunder_not_increased の合格"
  ],
  "引数": {
    "slice": "判定する slice",
    "profile": "判定規則"
  },
  "戻り値": { "std::vector<RandomizerGateCheck>": "blunder_max と blunder_not_increased の 2 件" },
  "副作用": "なし"
}
*/
std::vector<RandomizerGateCheck> check_blunders(const RandomizerSliceEvidence& slice,
                                                const RandomizerGateProfile& profile) {
    if (slice.positions == 0) {
        return {make_check("blunder_max", slice.name, false, "insufficient_evidence", "positions=0"),
                make_check("blunder_not_increased", slice.name, false, "insufficient_evidence", "positions=0")};
    }
    const double n = static_cast<double>(slice.positions);
    const double candidate_rate = static_cast<double>(slice.candidate_major_blunders) / n;
    const double base_rate = static_cast<double>(slice.base_major_blunders) / n;
    const double increase = candidate_rate - base_rate;
    return {
        make_check("blunder_max", slice.name, candidate_rate <= profile.max_major_blunder_rate + kRateTolerance,
                   "blunder_over_max",
                   "candidate=" + fixed4(candidate_rate) + " max=" + fixed4(profile.max_major_blunder_rate)),
        make_check("blunder_not_increased", slice.name, increase <= profile.max_blunder_increase + kRateTolerance,
                   "blunder_increased",
                   "candidate=" + fixed4(candidate_rate) + " base=" + fixed4(base_rate) +
                       " increase=" + fixed4(increase) + " max_increase=" + fixed4(profile.max_blunder_increase)),
    };
}

/*
{
  "責務": { "check_deterministic": "多様性を切った時に deterministic base と一致するかを確かめる" },
  "処理": [
    "検査数が 0 なら insufficient_evidence で不合格",
    "一致率が min_deterministic_match 以上なら合格"
  ],
  "引数": {
    "slice": "判定する slice",
    "profile": "判定規則"
  },
  "戻り値": { "RandomizerGateCheck": "deterministic_base_match の判定結果" },
  "副作用": "なし"
}
*/
RandomizerGateCheck check_deterministic(const RandomizerSliceEvidence& slice, const RandomizerGateProfile& profile) {
    if (slice.deterministic_total == 0) {
        return make_check("deterministic_base_match", slice.name, false, "insufficient_evidence", "total=0");
    }
    const double rate = static_cast<double>(slice.deterministic_matches) / static_cast<double>(slice.deterministic_total);
    return make_check("deterministic_base_match", slice.name, rate + kRateTolerance >= profile.min_deterministic_match,
                      "deterministic_mismatch",
                      "match=" + fixed4(rate) + " min=" + fixed4(profile.min_deterministic_match));
}

}  // namespace

/*
{
  "責務": { "make_default_profile": "Randomizer promotion gate の既定の profile を返す（#108）" },
  "処理": ["既定値（帯 0.40〜0.65、多様性 0.10 以上、大悪手率 0.05 以下、増加 0 以下）を持つ profile を返す"],
  "戻り値": { "RandomizerGateProfile": "既定の判定規則" },
  "副作用": "なし"
}
*/
RandomizerGateProfile make_default_profile() {
    return RandomizerGateProfile{};
}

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
void validate_slice(const RandomizerSliceEvidence& slice) {
    if (slice.name.empty()) {
        throw std::invalid_argument("randomizer_promotion_gate: slice の名前が空です");
    }
    if (slice.strength.wins + slice.strength.draws + slice.strength.losses != slice.strength.games) {
        throw std::invalid_argument("randomizer_promotion_gate: match stat の内訳が対局数と一致しません: " + slice.name);
    }
    if (slice.candidate_major_blunders > slice.positions || slice.base_major_blunders > slice.positions ||
        slice.diverse_positions > slice.positions) {
        throw std::invalid_argument("randomizer_promotion_gate: 件数が局面数を超えています: " + slice.name);
    }
    if (slice.deterministic_matches > slice.deterministic_total) {
        throw std::invalid_argument("randomizer_promotion_gate: 一致数が検査数を超えています: " + slice.name);
    }
}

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
void validate_profile(const RandomizerGateProfile& profile) {
    const auto in_unit = [](double v) { return v >= 0.0 && v <= 1.0; };
    if (!(profile.z > 0.0)) {
        throw std::invalid_argument("randomizer_promotion_gate: z は 0 より大きい必要があります");
    }
    if (!in_unit(profile.band_low) || !in_unit(profile.band_high) || !(profile.band_low < profile.band_high)) {
        throw std::invalid_argument("randomizer_promotion_gate: 帯は 0〜1 で、下端が上端より小さい必要があります");
    }
    if (!in_unit(profile.min_diversity) || !in_unit(profile.max_major_blunder_rate) ||
        !in_unit(profile.min_deterministic_match)) {
        throw std::invalid_argument("randomizer_promotion_gate: 多様性・大悪手率・一致率は 0〜1 の必要があります");
    }
    if (profile.max_blunder_increase < -1.0 || profile.max_blunder_increase > 1.0) {
        throw std::invalid_argument("randomizer_promotion_gate: 大悪手率の増加の上限は -1〜1 の必要があります");
    }
    if (profile.required_slices.empty()) {
        throw std::invalid_argument("randomizer_promotion_gate: 必須 slice が空です");
    }
    if (profile.min_games == 0) {
        throw std::invalid_argument("randomizer_promotion_gate: 対局数の下限は 1 以上の必要があります");
    }
}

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
RandomizerGateReport evaluate_randomizer_promotion(const std::vector<RandomizerSliceEvidence>& slices,
                                                   const RandomizerGateProfile& profile) {
    validate_profile(profile);
    std::set<std::string> names;
    for (const RandomizerSliceEvidence& slice : slices) {
        validate_slice(slice);
        if (!names.insert(slice.name).second) {
            throw std::invalid_argument("randomizer_promotion_gate: slice の名前が重複しています: " + slice.name);
        }
    }

    RandomizerGateReport report;
    report.version = profile.version;

    // 必須 slice が揃っているか（欠けた色・盤面サイズで昇格させないため）
    for (const std::string& required : profile.required_slices) {
        report.checks.push_back(make_check("required_slice", required, names.count(required) == 1, "slice_missing",
                                           "required=" + required));
    }

    // 入力の各 slice を全条件で検査する
    for (const RandomizerSliceEvidence& slice : slices) {
        report.checks.push_back(check_strength_band(slice, profile));
        report.checks.push_back(check_diversity(slice, profile));
        for (const RandomizerGateCheck& check : check_blunders(slice, profile)) {
            report.checks.push_back(check);
        }
        report.checks.push_back(check_deterministic(slice, profile));
    }

    report.passed = std::all_of(report.checks.begin(), report.checks.end(),
                                [](const RandomizerGateCheck& check) { return check.passed; });
    return report;
}

}  // namespace kadoka::othello::randomizer_gate
