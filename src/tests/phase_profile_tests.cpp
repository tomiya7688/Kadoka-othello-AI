#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/phase_profile.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::phase;

namespace {

// 標準の開始局面（8x8）
Board start_board() {
    Board board(8);
    board.reset();
    return board;
}

// 手数と定石の状態から入力を作る（空きマス数は 60 - 手数）
PhaseInput input_with_ply(std::size_t ply, bool book_hit, bool already_book_off = false,
                          bool book_enabled = true) {
    PhaseInput input;
    input.ply = ply;
    input.empty_count = kMaxPly - ply;
    input.book_enabled = book_enabled;
    input.book_hit = book_hit;
    input.already_book_off = already_book_off;
    return input;
}

// 空きマス数から入力を作る（定石は miss、対局中の状態）
PhaseInput input_with_empties(std::size_t empties) {
    return input_with_ply(kMaxPly - empties, false);
}

// blend の値が有限・0 以上 1 以下・合計 1.0 であることを確かめる
void expect_valid_blend(const PhaseBlend& blend) {
    const std::vector<double> weights{blend.opening_weight, blend.midgame_weight, blend.parity_weight,
                                      blend.late_weight};
    double sum = 0.0;
    for (const double w : weights) {
        KADOKA_REQUIRE(std::isfinite(w));
        KADOKA_REQUIRE(w >= 0.0 && w <= 1.0);
        sum += w;
    }
    KADOKA_REQUIRE(std::fabs(sum - 1.0) < 1e-12);
}

// 関数が std::invalid_argument を投げることを確かめる
void require_throws(const std::function<void()>& action) {
    bool threw = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 定石の hit で、手数が opening_max_ply の -1 / 0 / +1 の時の OPENING の境界を確かめる
void test_opening_max_ply_boundary() {
    PhaseProfileConfig config;
    config.opening_max_ply = 12;

    const PhaseDecision before = detect_phase(input_with_ply(11, true), config);
    const PhaseDecision at = detect_phase(input_with_ply(12, true), config);
    const PhaseDecision after = detect_phase(input_with_ply(13, true), config);
    KADOKA_REQUIRE(before.primary == LogicalPhase::Opening);
    KADOKA_REQUIRE(at.primary == LogicalPhase::Opening);
    KADOKA_REQUIRE(after.primary == LogicalPhase::Midgame);
    KADOKA_REQUIRE(after.reason == PhaseReason::OpeningPlyExceeded);
    KADOKA_REQUIRE(after.book_state == BookState::Hit);
    expect_valid_blend(after.blend);

    // 上限 0 は開始局面だけを OPENING にする
    config.opening_max_ply = 0;
    KADOKA_REQUIRE(detect_phase(input_with_ply(0, true), config).primary == LogicalPhase::Opening);
    KADOKA_REQUIRE(detect_phase(input_with_ply(1, true), config).primary == LogicalPhase::Midgame);
}

// 定石の状態（hit・miss・disabled・already off）ごとの phase と理由を確かめる
void test_book_states_drive_opening_and_handoff() {
    const PhaseProfileConfig config;

    // 最初の miss は book-off として midgame へ渡す
    const PhaseDecision miss = detect_phase(input_with_ply(0, false), config);
    KADOKA_REQUIRE(miss.book_state == BookState::Miss);
    KADOKA_REQUIRE(miss.primary == LogicalPhase::Midgame);
    KADOKA_REQUIRE(miss.reason == PhaseReason::BookMiss);
    KADOKA_REQUIRE(miss.blend.midgame_weight == 1.0);

    // 定石を使わない profile は、hit があっても OPENING にしない
    const PhaseDecision disabled = detect_phase(input_with_ply(0, true, false, false), config);
    KADOKA_REQUIRE(disabled.book_state == BookState::Disabled);
    KADOKA_REQUIRE(disabled.primary == LogicalPhase::Midgame);
    KADOKA_REQUIRE(disabled.reason == PhaseReason::BookDisabled);

    // 既に外れた対局は、標準の profile では hit があっても midgame のまま
    const PhaseDecision off = detect_phase(input_with_ply(0, true, true), config);
    KADOKA_REQUIRE(off.book_state == BookState::AlreadyOff);
    KADOKA_REQUIRE(off.primary == LogicalPhase::Midgame);
    KADOKA_REQUIRE(off.reason == PhaseReason::BookAlreadyOff);

    // 研究 profile の re-entry は、既に外れた対局でも hit と手数で OPENING に戻れる
    PhaseProfileConfig reentry = config;
    reentry.book_reentry = true;
    const PhaseDecision back = detect_phase(input_with_ply(0, true, true), reentry);
    KADOKA_REQUIRE(back.book_state == BookState::Hit);
    KADOKA_REQUIRE(back.primary == LogicalPhase::Opening);
    KADOKA_REQUIRE(back.reason == PhaseReason::BookReentryInOpeningRange);

    // 定石を使わない profile は、最初から midgame の評価器を使える（OPENING にならない）
    KADOKA_REQUIRE(detect_phase(input_with_ply(0, true, false, false), reentry).primary == LogicalPhase::Midgame);
}

// parity の ramp は start（18）で 0、full（14）で 1 になり、その間は単調に増える
void test_parity_ramp_boundaries() {
    const PhaseProfileConfig config;
    std::vector<double> parity;
    for (std::size_t empties = 18; empties >= 14; --empties) {
        const PhaseBlend blend = detect_phase(input_with_empties(empties), config).blend;
        expect_valid_blend(blend);
        parity.push_back(blend.parity_weight);
    }
    KADOKA_REQUIRE(parity.front() == 0.0);  // 18 空き（start）
    KADOKA_REQUIRE(parity.back() == 1.0);   // 14 空き（full）
    for (std::size_t i = 1; i < parity.size(); ++i) {
        KADOKA_REQUIRE(parity[i] >= parity[i - 1]);
    }
    KADOKA_REQUIRE(detect_phase(input_with_empties(19), config).blend.parity_weight == 0.0);
    KADOKA_REQUIRE(detect_phase(input_with_empties(13), config).blend.parity_weight == 1.0);
}

// late の ramp は start（10）で 0、full（6）で 1 になる
void test_late_ramp_boundaries() {
    const PhaseProfileConfig config;
    KADOKA_REQUIRE(detect_phase(input_with_empties(11), config).blend.late_weight == 0.0);
    KADOKA_REQUIRE(detect_phase(input_with_empties(10), config).blend.late_weight == 0.0);
    KADOKA_REQUIRE(detect_phase(input_with_empties(6), config).blend.late_weight == 1.0);
    KADOKA_REQUIRE(detect_phase(input_with_empties(5), config).blend.late_weight == 1.0);

    double previous = 0.0;
    for (std::size_t empties = 10; empties >= 6; --empties) {
        const PhaseDecision decision = detect_phase(input_with_empties(empties), config);
        KADOKA_REQUIRE(decision.blend.late_weight >= previous);
        previous = decision.blend.late_weight;
    }
    const PhaseDecision middle = detect_phase(input_with_empties(8), config);
    KADOKA_REQUIRE(middle.blend.late_weight > 0.0 && middle.blend.late_weight < 1.0);
}

// parity と late が同時に立つ区間（8 空き）は、合計 1.0 を保ったまま late を優先する
void test_parity_and_late_overlap_keeps_sum() {
    const PhaseProfileConfig config;
    const PhaseDecision decision = detect_phase(input_with_empties(8), config);
    expect_valid_blend(decision.blend);
    KADOKA_REQUIRE(decision.blend.late_weight > 0.0);
    KADOKA_REQUIRE(decision.blend.parity_weight > 0.0);
    KADOKA_REQUIRE(decision.blend.midgame_weight == 0.0);
    KADOKA_REQUIRE(decision.primary == LogicalPhase::Late);
}

// 60 空き（開始局面）と 1 空き（最後の 1 手）の境界
void test_one_empty_and_sixty_empty() {
    const PhaseProfileConfig config;

    const PhaseDecision start = detect_phase(input_with_empties(60), config);
    KADOKA_REQUIRE(start.ply == 0);
    KADOKA_REQUIRE(start.primary == LogicalPhase::Midgame);
    KADOKA_REQUIRE(start.blend.midgame_weight == 1.0);

    const PhaseDecision start_with_book = detect_phase(input_with_ply(0, true), config);
    KADOKA_REQUIRE(start_with_book.primary == LogicalPhase::Opening);

    const PhaseDecision last = detect_phase(input_with_empties(1), config);
    KADOKA_REQUIRE(last.primary == LogicalPhase::Late);
    KADOKA_REQUIRE(last.blend.late_weight == 1.0);
    KADOKA_REQUIRE(last.blend.parity_weight == 0.0);
    KADOKA_REQUIRE(last.blend.midgame_weight == 0.0);
}

// 全ての手数と定石の状態で、blend が有限・範囲内・合計 1.0 になる（2 つの補間曲線で確かめる）
void test_blend_sum_and_finite_over_all_inputs() {
    PhaseProfileConfig linear;
    linear.transition_curve = TransitionCurve::Linear;
    for (const PhaseProfileConfig& config : {PhaseProfileConfig{}, linear}) {
        for (std::size_t ply = 0; ply <= kMaxPly; ++ply) {
            for (int mask = 0; mask < 8; ++mask) {
                const PhaseInput input = input_with_ply(ply, (mask & 1) != 0, (mask & 2) != 0, (mask & 4) == 0);
                expect_valid_blend(detect_phase(input, config).blend);
            }
        }
    }
}

// 同じ入力・設定は何度呼んでも同じ結果になる（RNG を使わない）
void test_same_input_gives_same_result() {
    const PhaseProfileConfig config;
    const PhaseInput input = input_with_empties(15);
    const PhaseDecision first = detect_phase(input, config);
    for (int i = 0; i < 100; ++i) {
        const PhaseDecision again = detect_phase(input, config);
        KADOKA_REQUIRE(again.primary == first.primary);
        KADOKA_REQUIRE(again.blend.parity_weight == first.blend.parity_weight);
        KADOKA_REQUIRE(again.blend.late_weight == first.blend.late_weight);
        KADOKA_REQUIRE(again.blend.midgame_weight == first.blend.midgame_weight);
        KADOKA_REQUIRE(again.reason == first.reason);
    }
}

// 補間曲線の違いは中間の weight に出る（linear は直線、smoothstep は両端が緩やか）
void test_transition_curves_differ_in_the_middle() {
    PhaseProfileConfig linear;
    linear.transition_curve = TransitionCurve::Linear;
    PhaseProfileConfig smooth;
    smooth.transition_curve = TransitionCurve::Smoothstep;

    // 17 空きは parity の ramp の 1/4 の位置にある
    const double linear_weight = detect_phase(input_with_empties(17), linear).blend.parity_weight;
    const double smooth_weight = detect_phase(input_with_empties(17), smooth).blend.parity_weight;
    KADOKA_REQUIRE(std::fabs(linear_weight - 0.25) < 1e-12);
    KADOKA_REQUIRE(std::fabs(smooth_weight - 0.15625) < 1e-12);
}

// 不正な閾値・識別子・入力は拒否する（閾値の順序違い、範囲外、空の識別子、矛盾する手数と空きマス）
void test_invalid_config_and_input_are_rejected() {
    PhaseProfileConfig parity_order;
    parity_order.parity_full_empties = 18;  // start と同じ値は ramp の幅が 0 になるので拒否
    require_throws([&] { static_cast<void>(detect_phase(input_with_empties(16), parity_order)); });

    PhaseProfileConfig late_order;
    late_order.late_full_empties = 10;
    require_throws([&] { validate_phase_profile(late_order); });

    PhaseProfileConfig out_of_range;
    out_of_range.parity_start_empties = 61;
    require_throws([&] { validate_phase_profile(out_of_range); });

    PhaseProfileConfig opening_range;
    opening_range.opening_max_ply = 61;
    require_throws([&] { validate_phase_profile(opening_range); });

    PhaseProfileConfig empty_id;
    empty_id.profile_id = "";
    require_throws([&] { validate_phase_profile(empty_id); });

    PhaseProfileConfig bad_id;
    bad_id.profile_id = "dan|like";
    require_throws([&] { validate_phase_profile(bad_id); });

    PhaseProfileConfig zero_version;
    zero_version.thresholds_version = 0;
    require_throws([&] { validate_phase_profile(zero_version); });

    PhaseInput mismatch = input_with_empties(10);
    mismatch.ply = 1;  // ply + empty_count が 60 にならない
    require_throws([&] { static_cast<void>(detect_phase(mismatch, PhaseProfileConfig{})); });
}

// 盤面からの入力は、開始局面で手数 0・空き 60 になり、8x8 以外は拒否する
void test_phase_input_from_board() {
    const PhaseInput input = phase_input_from_board(start_board(), true, true, false);
    KADOKA_REQUIRE(input.ply == 0);
    KADOKA_REQUIRE(input.empty_count == 60);
    KADOKA_REQUIRE(input.book_hit);
    KADOKA_REQUIRE(!input.already_book_off);

    require_throws([] {
        Board board(6);
        static_cast<void>(phase_input_from_board(board, true, false, false));
    });
}

// 設定は canonical の文字列に変換して戻せる。fingerprint は設定の内容で決まる
void test_config_round_trip_and_fingerprint() {
    PhaseProfileConfig config;
    config.profile_id = "dan_like_low";
    config.profile_version = 2;
    config.opening_max_ply = 9;
    config.book_reentry = true;
    config.parity_start_empties = 17;
    config.parity_full_empties = 15;
    config.late_start_empties = 9;
    config.late_full_empties = 7;
    config.transition_curve = TransitionCurve::Linear;
    config.transition_curve_version = 3;
    config.thresholds_version = 4;

    const std::string text = canonical_phase_profile(config);
    KADOKA_REQUIRE(parse_phase_profile(text) == config);
    KADOKA_REQUIRE(parse_phase_profile(canonical_phase_profile(PhaseProfileConfig{})) == PhaseProfileConfig{});

    const std::string fingerprint = phase_profile_fingerprint(config);
    KADOKA_REQUIRE(fingerprint.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(fingerprint == phase_profile_fingerprint(parse_phase_profile(text)));
    PhaseProfileConfig changed = config;
    changed.parity_full_empties = 14;
    KADOKA_REQUIRE(fingerprint != phase_profile_fingerprint(changed));
}

// 欠けた項目・順序違い・未知の曲線・符号付きの数は拒否する
void test_malformed_config_text_is_rejected() {
    const std::string good = canonical_phase_profile(PhaseProfileConfig{});
    // 項目を1つ抜いた文字列
    const std::size_t cut = good.find("|opening_max_ply=");
    require_throws([&] { static_cast<void>(parse_phase_profile(good.substr(0, cut) + good.substr(good.find('|', cut + 1)))); });
    // 先頭の2項目の順序を入れ替えた文字列
    std::string swapped = good;
    swapped.replace(swapped.find("profile_version=1|opening_max_ply=12"), 36, "opening_max_ply=12|profile_version=1");
    require_throws([&] { static_cast<void>(parse_phase_profile(swapped)); });
    // 未知の曲線
    std::string unknown_curve = good;
    unknown_curve.replace(unknown_curve.find("smoothstep"), 10, "cubic");
    require_throws([&] { static_cast<void>(parse_phase_profile(unknown_curve)); });
    // 符号付きの数
    std::string signed_number = good;
    signed_number.replace(signed_number.find("opening_max_ply=12"), 18, "opening_max_ply=-1");
    require_throws([&] { static_cast<void>(parse_phase_profile(signed_number)); });
    // 書式の版が違う
    require_throws([&] { static_cast<void>(parse_phase_profile("kadoka.phase_profile.v9" + good.substr(good.find('|')))); });
}

// 同梱の profile は dan_like_standard の1つで、検索できる
void test_builtin_profile_lookup() {
    const std::vector<PhaseProfileConfig> profiles = builtin_phase_profiles();
    KADOKA_REQUIRE(profiles.size() == 1);
    KADOKA_REQUIRE(profiles.front().profile_id == "dan_like_standard");
    KADOKA_REQUIRE(profiles.front() == PhaseProfileConfig{});
    for (const PhaseProfileConfig& profile : profiles) validate_phase_profile(profile);

    const std::optional<PhaseProfileConfig> found = find_builtin_phase_profile("dan_like_standard");
    KADOKA_REQUIRE(found.has_value());
    KADOKA_REQUIRE(!find_builtin_phase_profile("dan_like_high").has_value());
}

// 診断は phase.* の全項目を、決めた順序で出す
void test_diagnostics_have_all_phase_keys() {
    const PhaseDecision decision = detect_phase(input_with_ply(0, true), PhaseProfileConfig{});
    const std::vector<AIDiagnostic> diagnostics = phase_diagnostics(decision);
    const std::vector<std::string> keys{
        "phase.primary",
        "phase.blend.opening",
        "phase.blend.midgame",
        "phase.blend.parity",
        "phase.blend.late",
        "phase.ply",
        "phase.empty_count",
        "phase.book_state",
        "phase.thresholds_version",
        "phase.reason",
    };
    KADOKA_REQUIRE(diagnostics.size() == keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
        KADOKA_REQUIRE(diagnostics[i].key == keys[i]);
    }
    KADOKA_REQUIRE(diagnostics[0].value == "OPENING");
    KADOKA_REQUIRE(diagnostics[1].value == "1.000000");
    KADOKA_REQUIRE(diagnostics[5].value == "0");
    KADOKA_REQUIRE(diagnostics[6].value == "60");
    KADOKA_REQUIRE(diagnostics[7].value == "hit");
    KADOKA_REQUIRE(diagnostics[8].value == "thresholds.v1");
    KADOKA_REQUIRE(diagnostics[9].value == "book_hit_in_opening_range");
}

}  // namespace

int main() {
    try {
        test_opening_max_ply_boundary();
        test_book_states_drive_opening_and_handoff();
        test_parity_ramp_boundaries();
        test_late_ramp_boundaries();
        test_parity_and_late_overlap_keeps_sum();
        test_one_empty_and_sixty_empty();
        test_blend_sum_and_finite_over_all_inputs();
        test_same_input_gives_same_result();
        test_transition_curves_differ_in_the_middle();
        test_invalid_config_and_input_are_rejected();
        test_phase_input_from_board();
        test_config_round_trip_and_fingerprint();
        test_malformed_config_text_is_rejected();
        test_builtin_profile_lookup();
        test_diagnostics_have_all_phase_keys();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "phase profile tests: OK\n";
    return 0;
}
