#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/search_budget.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "TimeProfile": "Kadoka Best の時間 profile（fast・5sec・strongest_offline など）の設定を保持する" },
  "フィールド": {
    "id": "profile の識別子（英数字と _ - だけ）",
    "nominal_ms": "1手の計画上の時間（ミリ秒）。序盤の節約・持ち越しの基準になる。0 は壁時計を使わない（offline）",
    "hard_ms": "1手の決定期限の上限（ミリ秒）。契約として超えない。0 は壁時計を使わない（offline）",
    "carry_cap_ms": "序盤で節約して後の手へ持ち越せる時間の上限（ミリ秒）",
    "opening_use_permille": "序盤の1手で使う割合（千分率、1 ～ 1000）。残りは節約に回す",
    "endgame_reserve_ms": "終盤（空きマス数が endgame_max_empties 以下）で完全読み（exact）に確保する時間（ミリ秒）"
  },
  "補足": ["時間の値はすべて決定的な設定で、実時間の計測は行わない"]
}
*/
struct TimeProfile {
    std::string id;
    std::uint64_t nominal_ms{0};
    std::uint64_t hard_ms{0};
    std::uint64_t carry_cap_ms{0};
    std::uint32_t opening_use_permille{1000};
    std::uint64_t endgame_reserve_ms{0};
};

/*
{
  "責務": { "EmptyPhase": "1手の計算資源の配分に使う局面の段階（序盤・中盤・終盤）を表す" },
  "処理": [
    "Opening は空きマス数が kOpeningMinEmpties 以上（手数が少ない）",
    "Endgame は空きマス数が kEndgameMaxEmpties 以下",
    "それ以外は Midgame"
  ]
}
*/
enum class EmptyPhase : std::uint8_t {
    Opening,
    Midgame,
    Endgame,
};

// 序盤とみなす空きマス数の下限（手数 12 以下、すなわち空きマス 48 以上）
inline constexpr std::size_t kOpeningMinEmpties = 48;
// 終盤とみなす空きマス数の上限
inline constexpr std::size_t kEndgameMaxEmpties = 14;

/*
{
  "責務": { "MoveAllocation": "1手ぶんの決定期限と、探索・MC・exact への時間の配分を保持する" },
  "フィールド": {
    "unbounded": "壁時計を使わない時は true（offline）。この時は deadline_ms と配分はすべて空・0",
    "phase": "この手の段階",
    "deadline_ms": "この手の決定期限（ミリ秒）。hard_ms を超えない",
    "carry_used_ms": "この手で持ち越しから使った時間（ミリ秒）",
    "search_ms": "探索（Evaluate・Selective 系）に割り振る時間（ミリ秒）",
    "mc_ms": "モンテカルロに割り振る時間（ミリ秒）",
    "exact_ms": "完全読み（exact）に確保する時間（ミリ秒）。序盤・中盤は 0"
  },
  "補足": ["unbounded でない時は search_ms + mc_ms + exact_ms == deadline_ms が成り立つ"]
}
*/
struct MoveAllocation {
    bool unbounded{false};
    EmptyPhase phase{EmptyPhase::Midgame};
    std::optional<std::uint64_t> deadline_ms;
    std::uint64_t carry_used_ms{0};
    std::uint64_t search_ms{0};
    std::uint64_t mc_ms{0};
    std::uint64_t exact_ms{0};
};

/*
{
  "責務": { "MoveBudgets": "配分を SearchBudget の列に変換したもの。探索・MC・exact へそのまま渡す" },
  "フィールド": {
    "search": "探索の時間上限（max_time_ms）",
    "mc": "モンテカルロの時間上限（max_time_ms）",
    "exact": "完全読みの時間上限（max_time_ms）"
  },
  "補足": ["unbounded の時は3つとも未指定（無制限）になる"]
}
*/
struct MoveBudgets {
    SearchBudget search;
    SearchBudget mc;
    SearchBudget exact;
};

/*
{
  "責務": { "builtin_time_profiles": "同梱の時間 profile の一覧を返す（fast・5sec・strongest_offline）" },
  "処理": [
    "fast は1手 300ms（期限 500ms）で持ち越しなし",
    "5sec は計画 4000ms・期限 5000ms（5秒契約）で、序盤の節約を最大 1000ms まで持ち越す",
    "strongest_offline は壁時計を使わない"
  ],
  "戻り値": "同梱の profile の一覧",
  "副作用": "なし"
}
*/
std::vector<TimeProfile> builtin_time_profiles();

/*
{
  "責務": { "find_builtin_time_profile": "識別子から同梱の時間 profile を探す" },
  "引数": { "id": "profile の識別子" },
  "戻り値": "見つかれば profile、無ければ空",
  "副作用": "なし"
}
*/
std::optional<TimeProfile> find_builtin_time_profile(std::string_view id);

/*
{
  "責務": { "validate_time_profile": "時間 profile の値が契約を満たすかを検査する（fail closed）" },
  "処理": [
    "id が空でなく、英数字と _ - だけからなる",
    "offline（hard_ms が 0）は nominal_ms・carry_cap_ms・endgame_reserve_ms も 0 でなければならない",
    "壁時計を使う時は 1 <= nominal_ms <= hard_ms <= 3600000 を求める",
    "carry_cap_ms は nominal_ms 以下、endgame_reserve_ms は hard_ms 以下",
    "opening_use_permille は 1 ～ 1000"
  ],
  "引数": { "profile": "検査する profile" },
  "戻り値": "なし",
  "エラー": "std::invalid_argument（契約を外れた時）",
  "副作用": "なし"
}
*/
void validate_time_profile(const TimeProfile& profile);

/*
{
  "責務": { "time_profile_fingerprint": "時間 profile の設定を canonical 文字列にし、fingerprint を返す" },
  "処理": [
    "validate_time_profile で検査してから、全項目を固定の順に並べた文字列を作る",
    "その文字列を fingerprint_bytes で fingerprint にする（同じ設定は同じ値になる）"
  ],
  "引数": { "profile": "検査済みの profile" },
  "戻り値": "fingerprint 文字列",
  "エラー": "std::invalid_argument（validate_time_profile の違反）",
  "副作用": "なし"
}
*/
std::string time_profile_fingerprint(const TimeProfile& profile);

/*
{
  "責務": { "allocate_move_budget": "時間 profile と局面の段階から、1手の決定期限と計算資源の配分を決める純粋関数" },
  "処理": [
    "空きマス数から段階（EmptyPhase）を決める",
    "offline は壁時計を使わず、配分も空にして unbounded を返す",
    "序盤は nominal_ms * opening_use_permille / 1000 を期限にし、持ち越しは使わない",
    "中盤・終盤は nominal_ms に持ち越し（上限 carry_cap_ms と残り carry_ms の小さい方）を足し、hard_ms で頭打ちにする",
    "探索 30%・MC 70%（序盤）、探索 50%・MC 50%（中盤）に期限を割る",
    "終盤は endgame_reserve_ms を exact に確保し、残りを探索 50%・MC 50% に割る",
    "期限は必ず hard_ms 以下になる"
  ],
  "引数": {
    "profile": "検査済みの時間 profile",
    "empties": "空きマス数（0 ～ 60）",
    "carry_ms": "これまでの手で持ち越している時間（ミリ秒）"
  },
  "戻り値": "1手の配分",
  "エラー": "std::invalid_argument（empties が 60 を超える時）",
  "副作用": "なし"
}
*/
MoveAllocation allocate_move_budget(const TimeProfile& profile, std::size_t empties, std::uint64_t carry_ms);

/*
{
  "責務": { "next_carry_ms": "1手の後に次の手へ持ち越す時間を決める純粋関数" },
  "処理": [
    "持ち越しから使った分を、持ち越しの残りから引く",
    "期限より早く終わった分（nominal_ms から使った時間を引いた分）を足す",
    "結果は carry_cap_ms で頭打ちにする（offline は 0）"
  ],
  "引数": {
    "profile": "検査済みの時間 profile",
    "allocation": "この手の配分",
    "used_ms": "この手で実際に使った時間（ミリ秒）",
    "carry_before_ms": "この手の前の持ち越し（ミリ秒）"
  },
  "戻り値": "次の手へ持ち越す時間（ミリ秒）",
  "副作用": "なし"
}
*/
std::uint64_t next_carry_ms(
    const TimeProfile& profile,
    const MoveAllocation& allocation,
    std::uint64_t used_ms,
    std::uint64_t carry_before_ms) noexcept;

/*
{
  "責務": { "is_deadline_overrun": "実際に使った時間が決定期限を超えたかを判定する" },
  "処理": ["期限が無い（unbounded）時は超過しない", "使用時間が期限を超えたら true（期限ちょうどは超過しない）"],
  "引数": { "allocation": "この手の配分", "used_ms": "実際に使った時間（ミリ秒）" },
  "戻り値": "超過していれば true",
  "副作用": "なし"
}
*/
bool is_deadline_overrun(const MoveAllocation& allocation, std::uint64_t used_ms) noexcept;

/*
{
  "責務": { "to_move_budgets": "配分を探索・MC・exact の SearchBudget に変換する" },
  "処理": [
    "unbounded の時は3つとも無制限にする",
    "そうでなければ search_ms・mc_ms・exact_ms を max_time_ms に入れる"
  ],
  "引数": { "allocation": "この手の配分" },
  "戻り値": "3つの SearchBudget",
  "副作用": "なし"
}
*/
MoveBudgets to_move_budgets(const MoveAllocation& allocation) noexcept;

/*
{
  "責務": { "to_string": "段階を診断用の文字列へ変換する" },
  "戻り値": "opening / midgame / endgame",
  "副作用": "なし"
}
*/
std::string_view to_string(EmptyPhase phase) noexcept;

}  // namespace kadoka::othello
