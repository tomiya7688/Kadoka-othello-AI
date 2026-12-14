#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"

namespace kadoka::othello::phase {

// 8x8 の標準 profile で扱う最大の手数。石数の初期値 4 を除いた 60 で、empty_count + ply がこの値になる
inline constexpr std::size_t kMaxPly = 60;

// 論理 phase。評価 weight は PhaseBlend の連続 blend で決まり、この値は代表の phase（primary）を表す
enum class LogicalPhase : std::uint8_t {
    Opening,
    Midgame,
    Parity,
    Late,
};

// 定石の状態。root position の定石参照（#326）の結果と、対局内の sticky book-off を合わせたもの
enum class BookState : std::uint8_t {
    Disabled,
    Hit,
    Miss,
    AlreadyOff,
};

// phase を決めた理由。診断の phase.reason に出す
enum class PhaseReason : std::uint8_t {
    BookHitInOpeningRange,
    BookReentryInOpeningRange,
    BookDisabled,
    BookAlreadyOff,
    BookMiss,
    OpeningPlyExceeded,
    ParityRamp,
    LateRamp,
};

// 閾値の間の補間曲線。linear は直線、smoothstep は 3x^2 - 2x^3 で両端の傾きを 0 にする
enum class TransitionCurve : std::uint8_t {
    Linear,
    Smoothstep,
};

/*
{
  "責務": { "PhaseBlend": "局面の評価 weight の連続 blend を保持する。合計は 1.0（OPENING の時は opening_weight だけが 1.0）" },
  "フィールド": {
    "opening_weight": "定石の経路の weight。OPENING の時だけ 1.0、それ以外は 0.0（定石の手は別経路で選ぶため、評価 weight とは混ぜない）",
    "midgame_weight": "解放度中心の中盤 weight（#328 の評価器へ渡す）",
    "parity_weight": "偶数理論の weight（#329 の評価器へ渡す）",
    "late_weight": "終盤の石数・確定石の weight（#330 の評価器へ渡す）"
  },
  "補足": ["各値は有限で 0 以上 1 以下。合計は浮動小数の誤差の範囲で 1.0"]
}
*/
struct PhaseBlend {
    double opening_weight{0.0};
    double midgame_weight{1.0};
    double parity_weight{0.0};
    double late_weight{0.0};
};

/*
{
  "責務": { "PhaseInput": "phase を決める入力。root position からだけ作る（候補手ごとに作らない）" },
  "フィールド": {
    "ply": "手数（石数から初期の石数 4 を引いた値。0 始まり）",
    "empty_count": "空きマスの数。ply + empty_count は kMaxPly と一致する必要がある",
    "book_enabled": "この profile で定石を使うか。false なら定石の状態は Disabled になる",
    "book_hit": "root position が定石の表に hit したか（#326 の lookup_book の結果）",
    "already_book_off": "この対局で既に定石を外れた（sticky book-off）か"
  },
  "補足": ["手番は入力にしない。phase は手番に依らず、盤面の石数と定石の状態だけで決める"]
}
*/
struct PhaseInput {
    std::size_t ply{0};
    std::size_t empty_count{kMaxPly};
    bool book_enabled{true};
    bool book_hit{false};
    bool already_book_off{false};
};

/*
{
  "責務": { "PhaseProfileConfig": "phase の閾値と profile の識別子を保持する。canonical の文字列を作れ、fingerprint の対象になる" },
  "フィールド": {
    "profile_id": "profile の識別子（英数字と _ . - のみ。空は不可）",
    "profile_version": "profile の版（1 以上）",
    "opening_max_ply": "この手数（0 始まり）以下の定石 hit を OPENING とする（#326 の OpeningBookConfig へ渡す値）。0 ～ kMaxPly",
    "book_reentry": "true なら、一度 book を外れた対局でも定石に戻った局面を OPENING にできる（研究 profile）",
    "parity_start_empties": "この空きマス数から parity weight が増え始める（0 ～ kMaxPly）",
    "parity_full_empties": "この空きマス数以下で parity weight が 1.0 になる。parity_start_empties より小さい必要がある",
    "late_start_empties": "この空きマス数から late weight が増え始める（0 ～ kMaxPly）",
    "late_full_empties": "この空きマス数以下で late weight が 1.0 になる。late_start_empties より小さい必要がある",
    "transition_curve": "閾値の間の補間曲線",
    "transition_curve_version": "補間曲線の版（1 以上）",
    "thresholds_version": "閾値の版（1 以上）。診断 phase.thresholds_version の元になる"
  },
  "補足": ["既定値は dan_like_standard の初期値（#327 の 8x8 標準 profile）。最終値は #333 / #441 の評価で決める"]
}
*/
struct PhaseProfileConfig {
    std::string profile_id{"dan_like_standard"};
    std::uint32_t profile_version{1};
    std::size_t opening_max_ply{12};
    bool book_reentry{false};
    std::size_t parity_start_empties{18};
    std::size_t parity_full_empties{14};
    std::size_t late_start_empties{10};
    std::size_t late_full_empties{6};
    TransitionCurve transition_curve{TransitionCurve::Smoothstep};
    std::uint32_t transition_curve_version{1};
    std::uint32_t thresholds_version{1};
};

/*
{
  "責務": {
    "operator==": "2 つの設定が同じ内容かを比べる（canonical_phase_profile の項目と同じ全項目を比べる）"
  },
  "引数": {
    "lhs": "比べる左の設定",
    "rhs": "比べる右の設定"
  },
  "戻り値": {
    "bool": "全項目が同じなら true"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] inline bool operator==(const PhaseProfileConfig& lhs, const PhaseProfileConfig& rhs) {
    return lhs.profile_id == rhs.profile_id && lhs.profile_version == rhs.profile_version &&
           lhs.opening_max_ply == rhs.opening_max_ply && lhs.book_reentry == rhs.book_reentry &&
           lhs.parity_start_empties == rhs.parity_start_empties &&
           lhs.parity_full_empties == rhs.parity_full_empties &&
           lhs.late_start_empties == rhs.late_start_empties &&
           lhs.late_full_empties == rhs.late_full_empties &&
           lhs.transition_curve == rhs.transition_curve &&
           lhs.transition_curve_version == rhs.transition_curve_version &&
           lhs.thresholds_version == rhs.thresholds_version;
}

/*
{
  "責務": {
    "operator!=": "2 つの設定が異なる内容かを比べる"
  },
  "引数": {
    "lhs": "比べる左の設定",
    "rhs": "比べる右の設定"
  },
  "戻り値": {
    "bool": "1 つでも項目が違えば true"
  },
  "副作用": "なし"
}
*/
[[nodiscard]] inline bool operator!=(const PhaseProfileConfig& lhs, const PhaseProfileConfig& rhs) {
    return !(lhs == rhs);
}

/*
{
  "責務": { "PhaseDecision": "root position の phase 判定の結果と、診断に出す値を保持する" },
  "フィールド": {
    "primary": "blend の中で最も大きい weight の phase（代表の値。評価には blend を使う）。同点は Late・Parity・Midgame の順に優先する",
    "blend": "評価 weight の連続 blend",
    "ply": "入力の手数",
    "empty_count": "入力の空きマス数",
    "book_state": "定石の状態",
    "thresholds_version": "閾値の版（thresholds.v<N> の形式）",
    "reason": "phase を決めた理由"
  }
}
*/
struct PhaseDecision {
    LogicalPhase primary{LogicalPhase::Midgame};
    PhaseBlend blend{};
    std::size_t ply{0};
    std::size_t empty_count{kMaxPly};
    BookState book_state{BookState::Disabled};
    std::string thresholds_version;
    PhaseReason reason{PhaseReason::BookMiss};
};

/*
{
  "責務": { "builtin_phase_profiles": "同梱の phase profile の一覧を返す。現在は dan_like_standard の1つだけ" },
  "処理": [
    "dan_like_standard の初期値を先頭に入れる",
    "将来の low / high は、この一覧に行を足すだけで作る（判定のコードを複製しない）"
  ],
  "戻り値": { "vector<PhaseProfileConfig>": "同梱の profile。どれも validate_phase_profile を通る" }
}
*/
[[nodiscard]] std::vector<PhaseProfileConfig> builtin_phase_profiles();

/*
{
  "責務": { "find_builtin_phase_profile": "profile_id で同梱の profile を探す" },
  "引数": { "profile_id": "探す profile の識別子" },
  "戻り値": { "optional<PhaseProfileConfig>": "見つかれば設定、無ければ空" }
}
*/
[[nodiscard]] std::optional<PhaseProfileConfig> find_builtin_phase_profile(std::string_view profile_id);

/*
{
  "責務": { "validate_phase_profile": "閾値と識別子の順序・範囲を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "版（profile_version・transition_curve_version・thresholds_version）が 1 以上であることを確認する",
    "opening_max_ply と各 empties の閾値が 0 ～ kMaxPly であることを確認する",
    "parity_full_empties < parity_start_empties、late_full_empties < late_start_empties を確認する"
  ],
  "引数": { "config": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_phase_profile(const PhaseProfileConfig& config);

/*
{
  "責務": { "detect_phase": "root position の入力と設定から phase と評価 weight の blend を決める" },
  "処理": [
    "設定と入力を検査する（ply + empty_count が kMaxPly と一致すること）",
    "定石の状態を決める（disabled・already_book_off・hit・miss の順）",
    "OPENING は、定石の状態が Hit で ply が opening_max_ply 以下の時だけ。この時 blend は opening だけ 1.0",
    "それ以外は late = ramp(late)、parity = (1 - late) * ramp(parity)、midgame = (1 - late) * (1 - parity) と置く（合計 1.0）",
    "ramp は empties が start 以上で 0、full 以下で 1、間は transition_curve で補間する",
    "primary は blend の最大。同点は Late、Parity、Midgame の順に優先する"
  ],
  "引数": { "input": "root position の入力", "config": "profile の設定" },
  "戻り値": { "PhaseDecision": "判定の結果" },
  "副作用": "なし。RNG を使わないので、同じ入力・設定には必ず同じ結果を返す",
  "エラー": { "std::invalid_argument": "設定が不正、または入力の ply と empty_count が矛盾する時" },
  "補足": [
    "Hit から Miss への変化（first book miss）は呼び出し側が book-off として記録する。この関数は sticky の状態を持たない",
    "OPENING の境界は連続 blend にしない。定石の有無は離散の事実で、定石の経路は評価 weight と別に選ばれるため"
  ]
}
*/
[[nodiscard]] PhaseDecision detect_phase(const PhaseInput& input, const PhaseProfileConfig& config);

/*
{
  "責務": { "phase_input_from_board": "8x8 の盤面から手数と空きマス数を作る" },
  "処理": [
    "盤面が 8x8 であることを確認する",
    "石数を数え、空きマス数は 64 から石数を引いた値にする",
    "手数は石数から kInitialDiscCount を引いた値にする"
  ],
  "引数": {
    "board": "root position の盤面",
    "book_enabled": "定石を使う profile か",
    "book_hit": "定石の表に hit したか",
    "already_book_off": "この対局で既に定石を外れたか"
  },
  "戻り値": { "PhaseInput": "判定の入力" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "盤面が 8x8 でない、または石数が初期の 4 より少ない時" }
}
*/
[[nodiscard]] PhaseInput phase_input_from_board(const Board& board, bool book_enabled, bool book_hit,
                                                bool already_book_off);

/*
{
  "責務": { "phase_diagnostics": "判定の結果を inspect 用の診断（phase.*）に変換する" },
  "処理": [
    "phase.primary・phase.blend.opening/midgame/parity/late・phase.ply・phase.empty_count・phase.book_state・phase.thresholds_version・phase.reason を作る",
    "blend の値は小数点以下 6 桁の固定書式にする"
  ],
  "引数": { "decision": "判定の結果" },
  "戻り値": { "vector<AIDiagnostic>": "診断の一覧（キーの順は上の順）" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::vector<AIDiagnostic> phase_diagnostics(const PhaseDecision& decision);

/*
{
  "責務": { "canonical_phase_profile": "設定を固定の書式の文字列にする。parse_phase_profile で元に戻せる" },
  "形式": "kadoka.phase_profile.v1|profile_id=...|profile_version=...|...（既定の並び）",
  "処理": ["検査は行わず、各項目を固定の順序・書式で並べる"],
  "引数": { "config": "変換する設定" },
  "戻り値": { "string": "canonical の文字列" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string canonical_phase_profile(const PhaseProfileConfig& config);

/*
{
  "責務": { "parse_phase_profile": "canonical_phase_profile の文字列を設定に戻す。項目の欠け・余分な項目・不正な値は拒否する" },
  "処理": [
    "先頭の書式の版を確認する",
    "項目を固定の順序で読み、値を整数・真偽値・列挙へ変換する",
    "読んだ設定を validate_phase_profile で検査する"
  ],
  "引数": { "text": "canonical の文字列" },
  "戻り値": { "PhaseProfileConfig": "読んだ設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "書式・項目・値が不正な時" }
}
*/
[[nodiscard]] PhaseProfileConfig parse_phase_profile(std::string_view text);

/*
{
  "責務": { "phase_profile_fingerprint": "設定の fingerprint を返す（閾値・識別子・版をすべて含む）" },
  "処理": ["canonical_phase_profile の文字列を fingerprint_bytes へ渡す"],
  "引数": { "config": "設定" },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "副作用": "なし"
}
*/
[[nodiscard]] std::string phase_profile_fingerprint(const PhaseProfileConfig& config);

}  // namespace kadoka::othello::phase
