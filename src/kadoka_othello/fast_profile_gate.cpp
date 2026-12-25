#include "kadoka_othello/fast_profile_gate.hpp"

#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::othello::fast_gate {
namespace {

/*
{
  "責務": { "require_positive_finite": "基準の p95 のような、割る数として使う値が正の有限値かを確かめる" },
  "引数": { "value": "検査する値", "name": "エラー文に出す項目名" },
  "エラー": "値が 0 以下・有限でない時は std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
void require_positive_finite(double value, const char* name) {
    if (!std::isfinite(value) || value <= 0.0) {
        throw std::invalid_argument(std::string("fast_profile_gate: ") + name + " は正の有限値でなければなりません");
    }
}

/*
{
  "責務": { "require_finite": "計測値が有限であるかを確かめる（NaN や無限大で合否を出さないため）" },
  "引数": { "value": "検査する値", "name": "エラー文に出す項目名" },
  "エラー": "値が有限でない時は std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string("fast_profile_gate: ") + name + " は有限値でなければなりません");
    }
}

/*
{
  "責務": { "find_input": "盤サイズに対応する入力を探す。無ければ null を返す" },
  "引数": { "inputs": "盤サイズごとの入力", "board_size": "探す盤サイズ" },
  "戻り値": { "const FastProfileBoardInput*": "見つかった入力。無ければ nullptr" },
  "副作用": "なし"
}
*/
const FastProfileBoardInput* find_input(const std::vector<FastProfileBoardInput>& inputs, std::size_t board_size) {
    for (const FastProfileBoardInput& input : inputs) {
        if (input.board_size == board_size) return &input;
    }
    return nullptr;
}

/*
{
  "責務": { "check_one_board": "盤サイズ 1 つについて、速度の上限を先に見て、合格した時だけ強さの下限を見る（#100）" },
  "処理": [
    "current ÷ baseline を速度の比として求め、max_p95_ratio 以下なら速度を合格にする",
    "速度が不合格なら強さは見ず、speed_over_budget として返す",
    "速度が合格なら strength_floor を evaluate_superiority で判定する",
    "evaluate_reference は得点率だけ記録する（合否には使わない）"
  ],
  "引数": { "input": "盤サイズ 1 つ分の入力", "profile": "判定規則" },
  "戻り値": { "FastProfileBoardCheck": "盤サイズ 1 つ分の判定結果" },
  "エラー": "計測値が不正、または対戦成績の内訳と対局数が一致しない時は std::invalid_argument を投げる",
  "副作用": "なし"
}
*/
FastProfileBoardCheck check_one_board(const FastProfileBoardInput& input, const FastProfileGateProfile& profile) {
    require_positive_finite(input.baseline_p95_us, "baseline_p95_us");
    require_finite(input.current_p95_us, "current_p95_us");

    FastProfileBoardCheck check;
    check.board_size = input.board_size;
    check.speed_ratio = input.current_p95_us / input.baseline_p95_us;
    check.speed_passed = check.speed_ratio <= profile.max_p95_ratio;
    check.evaluate_score_rate = dan_gate::score_rate_of(input.evaluate_reference);

    // 速度が上限を超えたら強さは見ない。速度を落として勝率だけ上げた候補を通さない
    if (!check.speed_passed) {
        check.reason = "speed_over_budget";
        return check;
    }

    // 速度が合格の時だけ、強さの下限を dan_strength_gate の規則で判定する
    dan_gate::DanGateProfile gate_profile;
    gate_profile.z = profile.z;
    gate_profile.score_threshold = profile.score_threshold;
    const dan_gate::GateCheck strength =
        dan_gate::evaluate_superiority("strength_floor", input.strength_floor, profile.min_games, gate_profile);

    check.strength_checked = true;
    check.strength_passed = strength.passed;
    check.reason = strength.reason;
    check.score_rate = strength.score_rate;
    check.lower_bound = strength.lower_bound;
    return check;
}

}  // namespace

FastProfileGateReport evaluate_fast_profile_gate(
    const std::vector<FastProfileBoardInput>& inputs,
    const FastProfileGateProfile& profile) {
    if (!std::isfinite(profile.max_p95_ratio) || profile.max_p95_ratio <= 1.0) {
        throw std::invalid_argument("fast_profile_gate: max_p95_ratio は 1 より大きい有限値でなければなりません");
    }

    // 入力の盤サイズが profile の範囲に収まり、重複が無いかを先に確かめる
    const std::set<std::size_t> required(profile.board_sizes.begin(), profile.board_sizes.end());
    std::set<std::size_t> seen;
    for (const FastProfileBoardInput& input : inputs) {
        if (required.count(input.board_size) == 0) {
            throw std::invalid_argument("fast_profile_gate: profile の盤サイズ以外の入力があります");
        }
        if (!seen.insert(input.board_size).second) {
            throw std::invalid_argument("fast_profile_gate: 同じ盤サイズの入力が重複しています");
        }
    }

    FastProfileGateReport report;
    report.profile_version = profile.version;
    report.passed = true;

    // profile の盤サイズを順に判定し、入力が無い盤サイズは不合格にする
    for (std::size_t board_size : profile.board_sizes) {
        const FastProfileBoardInput* input = find_input(inputs, board_size);
        if (input == nullptr) {
            FastProfileBoardCheck missing;
            missing.board_size = board_size;
            missing.reason = "board_size_missing";
            report.checks.push_back(missing);
            report.failed.push_back(std::to_string(board_size) + ":board_size_missing");
            report.passed = false;
            continue;
        }

        const FastProfileBoardCheck check = check_one_board(*input, profile);
        report.checks.push_back(check);
        if (!check.speed_passed || !check.strength_passed) {
            report.failed.push_back(std::to_string(board_size) + ":" + check.reason);
            report.passed = false;
        }
    }
    return report;
}

}  // namespace kadoka::othello::fast_gate
