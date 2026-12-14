#include "kadoka_othello/phase_profile.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/opening_book.hpp"

namespace kadoka::othello::phase {

// 最大の手数は、8x8 で石数の初期値を除いた数と一致している必要がある
static_assert(kMaxPly == opening::kOpeningBookBoardSize * opening::kOpeningBookBoardSize - opening::kInitialDiscCount,
              "kMaxPly は 8x8 の盤面の空きマスの最大数と一致させる");

namespace {

// canonical 文字列の先頭（書式の版）
constexpr std::string_view kCanonicalPrefix = "kadoka.phase_profile.v1";

// 版や閾値を読む時の上限。これを超える値は書式の誤りとして拒否する
constexpr std::uint64_t kParseLimit = 1000000000ULL;

/*
{
  "責務": {
    "is_safe_profile_id": "profile_id として使える文字列か（空でなく、英数字と _ . - だけか）を調べる"
  },
  "引数": {
    "id": "調べる識別子"
  },
  "戻り値": {
    "bool": "使えれば true"
  },
  "副作用": "なし"
}
*/
bool is_safe_profile_id(std::string_view id) {
    if (id.empty()) return false;
    for (const char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

/*
{
  "責務": {
    "curve_name": "補間曲線の canonical 上の名前を返す"
  },
  "引数": {
    "curve": "補間曲線"
  },
  "戻り値": {
    "string_view": "linear または smoothstep"
  },
  "副作用": "なし"
}
*/
std::string_view curve_name(TransitionCurve curve) {
    return curve == TransitionCurve::Linear ? "linear" : "smoothstep";
}

// 空きマス数に対する ramp の値（0 ～ 1）。start 以上で 0、full 以下で 1、間は曲線で補間する
/*
{
  "責務": {
    "ramp": "空きマス数に対する ramp の値（0 ～ 1）を返す。start 以上で 0、full 以下で 1、間は曲線で補間する"
  },
  "引数": {
    "empties": "空きマス数",
    "start": "ramp の開始の空きマス数",
    "full": "ramp が 1 になる空きマス数",
    "curve": "補間曲線"
  },
  "戻り値": {
    "double": "0 以上 1 以下の weight"
  },
  "副作用": "なし",
  "補足": [
    "呼び出し側で full < start を確認済みとする"
  ]
}
*/
double ramp(std::size_t empties, std::size_t start, std::size_t full, TransitionCurve curve) {
    if (empties >= start) return 0.0;
    if (empties <= full) return 1.0;
    const double x = static_cast<double>(start - empties) / static_cast<double>(start - full);
    if (curve == TransitionCurve::Linear) return x;
    // smoothstep: 両端で傾きが 0 になり、閾値の境界で weight が滑らかに変わる
    return x * x * (3.0 - 2.0 * x);
}

/*
{
  "責務": {
    "parse_number": "数字だけの文字列を上限付きの整数にする"
  },
  "引数": {
    "text": "読む文字列"
  },
  "戻り値": {
    "uint64_t": "読んだ整数"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "空、数字以外を含む、上限を超える時"
  }
}
*/
std::uint64_t parse_number(std::string_view text) {
    if (text.empty()) throw std::invalid_argument("phase profile: empty number");
    std::uint64_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') throw std::invalid_argument("phase profile: invalid number");
        value = value * 10 + static_cast<std::uint64_t>(c - '0');
        if (value > kParseLimit) throw std::invalid_argument("phase profile: number out of range");
    }
    return value;
}

/*
{
  "責務": {
    "parse_bool": "\"0\" または \"1\" の文字列を真偽値にする"
  },
  "引数": {
    "text": "読む文字列"
  },
  "戻り値": {
    "bool": "読んだ真偽値"
  },
  "副作用": "なし",
  "エラー": {
    "std::invalid_argument": "0 でも 1 でもない時"
  }
}
*/
bool parse_bool(std::string_view text) {
    if (text == "0") return false;
    if (text == "1") return true;
    throw std::invalid_argument("phase profile: invalid boolean");
}

/*
{
  "責務": {
    "split": "文字列を区切り文字で分ける。空の項目も残す"
  },
  "引数": {
    "text": "分ける文字列",
    "separator": "区切り文字"
  },
  "戻り値": {
    "vector<string_view>": "分けた項目"
  },
  "副作用": "なし"
}
*/
std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = text.find(separator, start);
        if (pos == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

/*
{
  "責務": {
    "primary_name": "LogicalPhase の診断上の名前を返す"
  },
  "引数": {
    "phase": "論理 phase"
  },
  "戻り値": {
    "string_view": "OPENING・MIDGAME・PARITY・LATE のどれか"
  },
  "副作用": "なし"
}
*/
std::string_view primary_name(LogicalPhase phase) {
    switch (phase) {
        case LogicalPhase::Opening: return "OPENING";
        case LogicalPhase::Midgame: return "MIDGAME";
        case LogicalPhase::Parity: return "PARITY";
        case LogicalPhase::Late: return "LATE";
    }
    return "MIDGAME";
}

/*
{
  "責務": {
    "book_state_name": "BookState の診断上の名前を返す"
  },
  "引数": {
    "state": "定石の状態"
  },
  "戻り値": {
    "string_view": "disabled・hit・miss・already_off のどれか"
  },
  "副作用": "なし"
}
*/
std::string_view book_state_name(BookState state) {
    switch (state) {
        case BookState::Disabled: return "disabled";
        case BookState::Hit: return "hit";
        case BookState::Miss: return "miss";
        case BookState::AlreadyOff: return "already_off";
    }
    return "disabled";
}

/*
{
  "責務": {
    "reason_name": "PhaseReason の診断上の名前を返す"
  },
  "引数": {
    "reason": "判定の理由"
  },
  "戻り値": {
    "string_view": "理由の名前"
  },
  "副作用": "なし"
}
*/
std::string_view reason_name(PhaseReason reason) {
    switch (reason) {
        case PhaseReason::BookHitInOpeningRange: return "book_hit_in_opening_range";
        case PhaseReason::BookReentryInOpeningRange: return "book_reentry_in_opening_range";
        case PhaseReason::BookDisabled: return "book_disabled";
        case PhaseReason::BookAlreadyOff: return "book_already_off";
        case PhaseReason::BookMiss: return "book_miss";
        case PhaseReason::OpeningPlyExceeded: return "opening_ply_exceeded";
        case PhaseReason::ParityRamp: return "parity_ramp";
        case PhaseReason::LateRamp: return "late_ramp";
    }
    return "book_miss";
}

/*
{
  "責務": {
    "format_weight": "blend の値を診断用の固定書式（小数点以下 6 桁）にする"
  },
  "引数": {
    "value": "weight の値"
  },
  "戻り値": {
    "string": "6 桁の小数の文字列"
  },
  "副作用": "なし"
}
*/
std::string format_weight(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.6f", value);
    return std::string(buffer);
}

}  // namespace

std::vector<PhaseProfileConfig> builtin_phase_profiles() {
    // 最初は dan_like_standard の1つだけ。low / high は、ここに行を足すだけで作れる
    std::vector<PhaseProfileConfig> profiles;
    profiles.push_back(PhaseProfileConfig{});
    return profiles;
}

std::optional<PhaseProfileConfig> find_builtin_phase_profile(std::string_view profile_id) {
    for (const PhaseProfileConfig& profile : builtin_phase_profiles()) {
        if (profile.profile_id == profile_id) return profile;
    }
    return std::nullopt;
}

void validate_phase_profile(const PhaseProfileConfig& config) {
    if (!is_safe_profile_id(config.profile_id)) {
        throw std::invalid_argument("phase profile id must be non-empty and use only [A-Za-z0-9_.-]");
    }
    if (config.profile_version == 0 || config.transition_curve_version == 0 || config.thresholds_version == 0) {
        throw std::invalid_argument("phase profile versions must be 1 or more");
    }
    if (config.opening_max_ply > kMaxPly || config.parity_start_empties > kMaxPly ||
        config.parity_full_empties > kMaxPly || config.late_start_empties > kMaxPly ||
        config.late_full_empties > kMaxPly) {
        throw std::invalid_argument("phase profile thresholds must be within 0..60");
    }
    // full は start より小さくないと ramp の幅が 0 になり、境界で値が飛ぶ
    if (config.parity_full_empties >= config.parity_start_empties) {
        throw std::invalid_argument("parity_full_empties must be smaller than parity_start_empties");
    }
    if (config.late_full_empties >= config.late_start_empties) {
        throw std::invalid_argument("late_full_empties must be smaller than late_start_empties");
    }
}

PhaseDecision detect_phase(const PhaseInput& input, const PhaseProfileConfig& config) {
    validate_phase_profile(config);
    if (input.empty_count > kMaxPly || input.ply > kMaxPly || input.ply + input.empty_count != kMaxPly) {
        throw std::invalid_argument("phase input: ply and empty_count must sum to 60");
    }

    PhaseDecision decision;
    decision.ply = input.ply;
    decision.empty_count = input.empty_count;
    decision.thresholds_version = "thresholds.v" + std::to_string(config.thresholds_version);

    // 定石の状態。sticky の対局では、再入を許す profile だけ hit を見る
    if (!input.book_enabled) {
        decision.book_state = BookState::Disabled;
    } else if (input.already_book_off && !config.book_reentry) {
        decision.book_state = BookState::AlreadyOff;
    } else if (input.book_hit) {
        decision.book_state = BookState::Hit;
    } else {
        decision.book_state = BookState::Miss;
    }

    // OPENING は定石が hit し、手数が上限以下の時だけ。定石の経路は評価 weight と別なので、ほかの weight は 0
    const bool in_opening_range = input.ply <= config.opening_max_ply;
    if (decision.book_state == BookState::Hit && in_opening_range) {
        decision.primary = LogicalPhase::Opening;
        decision.blend = PhaseBlend{1.0, 0.0, 0.0, 0.0};
        decision.reason = input.already_book_off ? PhaseReason::BookReentryInOpeningRange
                                                 : PhaseReason::BookHitInOpeningRange;
        return decision;
    }

    // 終盤の ramp が先に立つ。parity は残りの割合を分け合い、合計を常に 1.0 にする
    const double parity_alpha =
        ramp(input.empty_count, config.parity_start_empties, config.parity_full_empties, config.transition_curve);
    const double late_alpha =
        ramp(input.empty_count, config.late_start_empties, config.late_full_empties, config.transition_curve);
    decision.blend.opening_weight = 0.0;
    decision.blend.late_weight = late_alpha;
    decision.blend.parity_weight = (1.0 - late_alpha) * parity_alpha;
    decision.blend.midgame_weight = (1.0 - late_alpha) * (1.0 - parity_alpha);

    // 代表の phase は最大の weight。同点は Late、Parity、Midgame の順に優先する
    const PhaseBlend& blend = decision.blend;
    if (blend.late_weight >= blend.parity_weight && blend.late_weight >= blend.midgame_weight) {
        decision.primary = LogicalPhase::Late;
        decision.reason = PhaseReason::LateRamp;
    } else if (blend.parity_weight >= blend.midgame_weight) {
        decision.primary = LogicalPhase::Parity;
        decision.reason = PhaseReason::ParityRamp;
    } else {
        decision.primary = LogicalPhase::Midgame;
        switch (decision.book_state) {
            case BookState::Disabled: decision.reason = PhaseReason::BookDisabled; break;
            case BookState::AlreadyOff: decision.reason = PhaseReason::BookAlreadyOff; break;
            case BookState::Miss: decision.reason = PhaseReason::BookMiss; break;
            case BookState::Hit: decision.reason = PhaseReason::OpeningPlyExceeded; break;
        }
    }
    return decision;
}

PhaseInput phase_input_from_board(const Board& board, bool book_enabled, bool book_hit, bool already_book_off) {
    if (board.size() != opening::kOpeningBookBoardSize) {
        throw std::invalid_argument("phase detector supports only the 8x8 board");
    }
    const std::size_t total = board.size() * board.size();
    const std::size_t empties = board.count(Cell::Empty);
    const std::size_t stones = total - empties;
    if (stones < opening::kInitialDiscCount) {
        throw std::invalid_argument("phase input requires at least the initial disc count");
    }

    PhaseInput input;
    input.ply = stones - opening::kInitialDiscCount;
    input.empty_count = empties;
    input.book_enabled = book_enabled;
    input.book_hit = book_hit;
    input.already_book_off = already_book_off;
    return input;
}

std::vector<AIDiagnostic> phase_diagnostics(const PhaseDecision& decision) {
    const PhaseBlend& blend = decision.blend;
    return {
        AIDiagnostic{"phase.primary", std::string(primary_name(decision.primary))},
        AIDiagnostic{"phase.blend.opening", format_weight(blend.opening_weight)},
        AIDiagnostic{"phase.blend.midgame", format_weight(blend.midgame_weight)},
        AIDiagnostic{"phase.blend.parity", format_weight(blend.parity_weight)},
        AIDiagnostic{"phase.blend.late", format_weight(blend.late_weight)},
        AIDiagnostic{"phase.ply", std::to_string(decision.ply)},
        AIDiagnostic{"phase.empty_count", std::to_string(decision.empty_count)},
        AIDiagnostic{"phase.book_state", std::string(book_state_name(decision.book_state))},
        AIDiagnostic{"phase.thresholds_version", decision.thresholds_version},
        AIDiagnostic{"phase.reason", std::string(reason_name(decision.reason))},
    };
}

std::string canonical_phase_profile(const PhaseProfileConfig& config) {
    std::string text(kCanonicalPrefix);
    text += "|profile_id=" + config.profile_id;
    text += "|profile_version=" + std::to_string(config.profile_version);
    text += "|opening_max_ply=" + std::to_string(config.opening_max_ply);
    text += std::string("|book_reentry=") + (config.book_reentry ? "1" : "0");
    text += "|parity_start_empties=" + std::to_string(config.parity_start_empties);
    text += "|parity_full_empties=" + std::to_string(config.parity_full_empties);
    text += "|late_start_empties=" + std::to_string(config.late_start_empties);
    text += "|late_full_empties=" + std::to_string(config.late_full_empties);
    text += "|transition_curve=" + std::string(curve_name(config.transition_curve));
    text += "|transition_curve_version=" + std::to_string(config.transition_curve_version);
    text += "|thresholds_version=" + std::to_string(config.thresholds_version);
    return text;
}

PhaseProfileConfig parse_phase_profile(std::string_view text) {
    const std::vector<std::string_view> parts = split(text, '|');
    // 並びは canonical_phase_profile と同じ。欠け・順序違い・余分な項目は拒否する
    constexpr std::array<std::string_view, 11> keys{
        "profile_id",
        "profile_version",
        "opening_max_ply",
        "book_reentry",
        "parity_start_empties",
        "parity_full_empties",
        "late_start_empties",
        "late_full_empties",
        "transition_curve",
        "transition_curve_version",
        "thresholds_version",
    };
    if (parts.size() != keys.size() + 1 || parts[0] != kCanonicalPrefix) {
        throw std::invalid_argument("phase profile text has an unknown format or item count");
    }

    std::array<std::string_view, 11> values{};
    for (std::size_t i = 0; i < keys.size(); ++i) {
        const std::string_view part = parts[i + 1];
        const std::size_t eq = part.find('=');
        if (eq == std::string_view::npos || part.substr(0, eq) != keys[i]) {
            throw std::invalid_argument("phase profile item is missing or out of order");
        }
        values[i] = part.substr(eq + 1);
    }

    PhaseProfileConfig config;
    config.profile_id = std::string(values[0]);
    config.profile_version = static_cast<std::uint32_t>(parse_number(values[1]));
    config.opening_max_ply = static_cast<std::size_t>(parse_number(values[2]));
    config.book_reentry = parse_bool(values[3]);
    config.parity_start_empties = static_cast<std::size_t>(parse_number(values[4]));
    config.parity_full_empties = static_cast<std::size_t>(parse_number(values[5]));
    config.late_start_empties = static_cast<std::size_t>(parse_number(values[6]));
    config.late_full_empties = static_cast<std::size_t>(parse_number(values[7]));
    if (values[8] == "linear") {
        config.transition_curve = TransitionCurve::Linear;
    } else if (values[8] == "smoothstep") {
        config.transition_curve = TransitionCurve::Smoothstep;
    } else {
        throw std::invalid_argument("phase profile transition_curve is unknown");
    }
    config.transition_curve_version = static_cast<std::uint32_t>(parse_number(values[9]));
    config.thresholds_version = static_cast<std::uint32_t>(parse_number(values[10]));

    validate_phase_profile(config);
    return config;
}

std::string phase_profile_fingerprint(const PhaseProfileConfig& config) {
    return fingerprint_bytes(canonical_phase_profile(config));
}

}  // namespace kadoka::othello::phase
