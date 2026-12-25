#include "kadoka_othello/time_allocation.hpp"

#include <algorithm>
#include <stdexcept>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {

namespace {

// 壁時計を使う時の決定期限の上限（1 時間）。計算の桁あふれを避けるための安全な上限
constexpr std::uint64_t kMaxHardMs = 3600000;

// 序盤の配分（百分率）。探索 30%・MC 70%
constexpr std::uint64_t kOpeningSearchPercent = 30;
// 中盤・終盤の配分（百分率）。探索 50%・MC 50%
constexpr std::uint64_t kMidSearchPercent = 50;

/*
{
  "責務": { "is_id_char": "時間 profile の識別子に使える文字かを判定する" },
  "引数": { "c": "判定する文字" },
  "戻り値": "英数字・_・- なら true",
  "副作用": "なし"
}
*/
bool is_id_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

/*
{
  "責務": { "saturating_add": "桁あふれさせずに足す" },
  "引数": { "a": "左辺", "b": "右辺" },
  "戻り値": "a + b。上限を超える時は上限",
  "副作用": "なし"
}
*/
std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) noexcept {
    const std::uint64_t max = ~static_cast<std::uint64_t>(0);
    return a > max - b ? max : a + b;
}

}  // namespace

std::vector<TimeProfile> builtin_time_profiles() {
    // 同梱の profile は決定的な値だけを持つ。実時間の計測は行わない
    TimeProfile fast;
    fast.id = "fast";
    fast.nominal_ms = 300;
    fast.hard_ms = 500;
    fast.carry_cap_ms = 0;
    fast.opening_use_permille = 1000;
    fast.endgame_reserve_ms = 100;

    TimeProfile five_sec;
    five_sec.id = "5sec";
    five_sec.nominal_ms = 4000;
    five_sec.hard_ms = 5000;
    five_sec.carry_cap_ms = 1000;
    five_sec.opening_use_permille = 500;
    five_sec.endgame_reserve_ms = 1500;

    TimeProfile offline;
    offline.id = "strongest_offline";
    offline.nominal_ms = 0;
    offline.hard_ms = 0;
    offline.carry_cap_ms = 0;
    offline.opening_use_permille = 1000;
    offline.endgame_reserve_ms = 0;

    return {fast, five_sec, offline};
}

std::optional<TimeProfile> find_builtin_time_profile(std::string_view id) {
    for (const TimeProfile& profile : builtin_time_profiles()) {
        if (profile.id == id) return profile;
    }
    return std::nullopt;
}

void validate_time_profile(const TimeProfile& profile) {
    if (profile.id.empty()) {
        throw std::invalid_argument("time profile の id が空です");
    }
    for (const char c : profile.id) {
        if (!is_id_char(c)) {
            throw std::invalid_argument("time profile の id に使えない文字があります: " + profile.id);
        }
    }
    if (profile.opening_use_permille < 1 || profile.opening_use_permille > 1000) {
        throw std::invalid_argument("time profile の opening_use_permille は 1 ～ 1000 です");
    }
    if (profile.hard_ms == 0) {
        // offline: 壁時計を使わない。他の時間の項目は 0 でなければならない
        if (profile.nominal_ms != 0 || profile.carry_cap_ms != 0 || profile.endgame_reserve_ms != 0) {
            throw std::invalid_argument("offline の time profile は時間の項目を 0 にしてください");
        }
        return;
    }
    if (profile.hard_ms > kMaxHardMs) {
        throw std::invalid_argument("time profile の hard_ms が上限（1 時間）を超えています");
    }
    if (profile.nominal_ms < 1 || profile.nominal_ms > profile.hard_ms) {
        throw std::invalid_argument("time profile は 1 <= nominal_ms <= hard_ms を満たしてください");
    }
    if (profile.carry_cap_ms > profile.nominal_ms) {
        throw std::invalid_argument("time profile の carry_cap_ms は nominal_ms 以下にしてください");
    }
    if (profile.endgame_reserve_ms > profile.hard_ms) {
        throw std::invalid_argument("time profile の endgame_reserve_ms は hard_ms 以下にしてください");
    }
}

std::string time_profile_fingerprint(const TimeProfile& profile) {
    validate_time_profile(profile);
    // 項目の順番は固定。段階の境界の定数も入れて、振る舞いが変わったら fingerprint も変わるようにする
    std::string canonical = "kadoka.time_profile.v1";
    canonical += "|id=" + profile.id;
    canonical += "|nominal_ms=" + std::to_string(profile.nominal_ms);
    canonical += "|hard_ms=" + std::to_string(profile.hard_ms);
    canonical += "|carry_cap_ms=" + std::to_string(profile.carry_cap_ms);
    canonical += "|opening_use_permille=" + std::to_string(profile.opening_use_permille);
    canonical += "|endgame_reserve_ms=" + std::to_string(profile.endgame_reserve_ms);
    canonical += "|opening_min_empties=" + std::to_string(kOpeningMinEmpties);
    canonical += "|endgame_max_empties=" + std::to_string(kEndgameMaxEmpties);
    return fingerprint_bytes(canonical);
}

MoveAllocation allocate_move_budget(const TimeProfile& profile, std::size_t empties, std::uint64_t carry_ms) {
    validate_time_profile(profile);
    if (empties > 60) {
        throw std::invalid_argument("空きマス数は 60 以下でなければなりません");
    }

    MoveAllocation allocation;
    if (empties >= kOpeningMinEmpties) {
        allocation.phase = EmptyPhase::Opening;
    } else if (empties <= kEndgameMaxEmpties) {
        allocation.phase = EmptyPhase::Endgame;
    } else {
        allocation.phase = EmptyPhase::Midgame;
    }

    // offline は壁時計を使わず、配分は空のまま返す
    if (profile.hard_ms == 0) {
        allocation.unbounded = true;
        return allocation;
    }

    // 期限を決める。序盤は節約のため nominal より短くし、中盤・終盤は持ち越しを足す（hard で頭打ち）
    std::uint64_t deadline = 0;
    if (allocation.phase == EmptyPhase::Opening) {
        deadline = profile.nominal_ms * profile.opening_use_permille / 1000;
    } else {
        const std::uint64_t carry_usable = std::min(carry_ms, profile.carry_cap_ms);
        deadline = std::min(profile.hard_ms, saturating_add(profile.nominal_ms, carry_usable));
        if (deadline > profile.nominal_ms) {
            allocation.carry_used_ms = deadline - profile.nominal_ms;
        }
    }
    allocation.deadline_ms = deadline;

    // 期限を探索・MC・exact に割る。合計は必ず期限と一致させる
    std::uint64_t rest = deadline;
    if (allocation.phase == EmptyPhase::Endgame) {
        allocation.exact_ms = std::min(profile.endgame_reserve_ms, deadline);
        rest = deadline - allocation.exact_ms;
    }
    const std::uint64_t search_percent =
        allocation.phase == EmptyPhase::Opening ? kOpeningSearchPercent : kMidSearchPercent;
    allocation.search_ms = rest * search_percent / 100;
    allocation.mc_ms = rest - allocation.search_ms;
    return allocation;
}

std::uint64_t next_carry_ms(
    const TimeProfile& profile,
    const MoveAllocation& allocation,
    std::uint64_t used_ms,
    std::uint64_t carry_before_ms) noexcept {
    // offline は持ち越しを使わない
    if (allocation.unbounded || profile.hard_ms == 0) return 0;

    // 持ち越しから使った分を引く（allocate_move_budget は carry_before_ms を超えない量しか使わない）
    const std::uint64_t leftover =
        carry_before_ms > allocation.carry_used_ms ? carry_before_ms - allocation.carry_used_ms : 0;
    // nominal より早く終わった分を節約として足す
    const std::uint64_t saved = used_ms < profile.nominal_ms ? profile.nominal_ms - used_ms : 0;
    return std::min(saturating_add(leftover, saved), profile.carry_cap_ms);
}

bool is_deadline_overrun(const MoveAllocation& allocation, std::uint64_t used_ms) noexcept {
    if (allocation.unbounded || !allocation.deadline_ms.has_value()) return false;
    return used_ms > *allocation.deadline_ms;
}

MoveBudgets to_move_budgets(const MoveAllocation& allocation) noexcept {
    MoveBudgets budgets;
    if (allocation.unbounded) return budgets;
    budgets.search.max_time_ms = allocation.search_ms;
    budgets.mc.max_time_ms = allocation.mc_ms;
    budgets.exact.max_time_ms = allocation.exact_ms;
    return budgets;
}

std::string_view to_string(EmptyPhase phase) noexcept {
    switch (phase) {
        case EmptyPhase::Opening: return "opening";
        case EmptyPhase::Midgame: return "midgame";
        case EmptyPhase::Endgame: return "endgame";
    }
    return "unknown";
}

}  // namespace kadoka::othello
