#include <cstdint>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/canonical_family.hpp"
#include "kadoka_othello/opening_book.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/seed_context.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::opening;

namespace {

// 標準の開始局面（8x8）
Board start_board() {
    Board board(8);
    board.reset();
    return board;
}

// 盤面を対称変換で写した盤面を作る（手の合法性は対称に保たれる）
Board rotated_board(const Board& board, BoardSymmetry symmetry) {
    // Board(n) は開始局面を置くため、先に全マスを空にしてから写す
    Board result(board.size());
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) result.set(Position{row, col}, Cell::Empty);
    }
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Position from{row, col};
            const Cell cell = board.at(from);
            if (cell == Cell::Empty) continue;
            result.set(map_position_under_symmetry(symmetry, from, board.size()), cell);
        }
    }
    return result;
}

// 元の盤面の手（元の座標）を、正準形の座標の候補にして entry を作る
BookEntry make_entry(const Board& board, Player side,
                     const std::vector<std::pair<Position, double>>& raw_moves) {
    const PositionIdentity identity = make_position_identity(board, side, RulesetIdentity{});
    const CanonicalPositionIdentity canon = canonicalize_position_identity(identity);
    BookEntry entry;
    entry.canonical = canon.canonical;
    for (const auto& [move, weight] : raw_moves) {
        BookCandidate candidate;
        candidate.move = map_move_to_canonical(canon.transform_from_raw, move, board.size());
        candidate.weight = weight;
        entry.candidates.push_back(candidate);
    }
    return entry;
}

// 開始局面の黒の4手（元の座標）。重みは既定で 1
std::vector<std::pair<Position, double>> start_moves() {
    return {{Position{2, 3}, 1.0}, {Position{3, 2}, 1.0}, {Position{4, 5}, 1.0}, {Position{5, 4}, 1.0}};
}

// 呼び出し回数と既定の手を記録する、midgame の代わりの評価器
class StubFallback final : public IAIEngine {
public:
    StubFallback(Position move, std::shared_ptr<int> calls) : move_(move), calls_(std::move(calls)) {}

    [[nodiscard]] std::string id() const override { return "test.stub_midgame"; }

    [[nodiscard]] AIOutput think(const AIInput&) override {
        ++*calls_;
        return AIOutput(move_);
    }

    [[nodiscard]] AIInspection inspect(const AIInput&) override {
        ++*calls_;
        AIInspection inspection;
        inspection.output = AIOutput(move_);
        inspection.diagnostics.push_back(AIDiagnostic{"fallback", "stub"});
        return inspection;
    }

private:
    Position move_;
    std::shared_ptr<int> calls_;
};

// 診断の値を key で探す。無ければ空文字
std::string diagnostic_value(const AIInspection& inspection, const std::string& key) {
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return "";
}

// 例外が投げられることを確認する
void require_throws(const std::function<void()>& action) {
    bool threw = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 手を1つ打った後の盤面（白番）。開始局面から別の局面を作る
Board after_black_move(Position move) {
    Board board = start_board();
    KADOKA_REQUIRE(rules::apply_move(board, move, Player::Black));
    return board;
}

// 候補の重みや位置の検査に使う、標準的な定石の表（開始局面のみ）
OpeningBook start_only_book(std::vector<std::pair<Position, double>> moves) {
    std::vector<BookEntry> entries{make_entry(start_board(), Player::Black, moves)};
    return OpeningBook::from_entries(8, RulesetIdentity{}, std::move(entries));
}

// 開始局面だけを持つ定石（重み 1 の4手）
OpeningBook default_start_book() {
    return start_only_book(start_moves());
}

// 対称変換された開始局面で引くと、正準形の経由で hit になり、手は元の座標で合法になる
void test_symmetry_equivalent_position_hits() {
    const OpeningBook book = default_start_book();
    const Board rotated = rotated_board(start_board(), BoardSymmetry::Rotate90);
    const BookLookup lookup = lookup_book(book, rotated, Player::Black, RulesetIdentity{});
    KADOKA_REQUIRE(lookup.kind == BookLookupKind::Hit);
    KADOKA_REQUIRE(lookup.entry_candidate_count == 4);
    KADOKA_REQUIRE(lookup.invalid_candidate_count == 0);
    KADOKA_REQUIRE(lookup.candidates.size() == 4);
    for (const BookCandidate& candidate : lookup.candidates) {
        // 逆変換で戻した手は、回転した盤面で合法でなければならない
        KADOKA_REQUIRE(rules::is_legal_move(rotated, candidate.move, Player::Black));
    }
}

// 元の盤面と同じ局面の手が、対称変換の逆で元の座標に戻ることを確認する
void test_inverse_transformed_move_is_legal_and_original() {
    const OpeningBook book = default_start_book();
    const Board raw = start_board();
    const BookLookup direct = lookup_book(book, raw, Player::Black, RulesetIdentity{});
    KADOKA_REQUIRE(direct.kind == BookLookupKind::Hit);

    const Board rotated = rotated_board(raw, BoardSymmetry::Transpose);
    const BookLookup via_transform = lookup_book(book, rotated, Player::Black, RulesetIdentity{});
    KADOKA_REQUIRE(via_transform.kind == BookLookupKind::Hit);
    // 転置後の盤面で合法な手は、転置の写像で直接の手に一致する
    for (const BookCandidate& candidate : via_transform.candidates) {
        const Position back = map_position_under_symmetry(
            BoardSymmetry::Transpose, candidate.move, raw.size());
        bool found = false;
        for (const BookCandidate& original : direct.candidates) {
            if (original.move == back) found = true;
        }
        KADOKA_REQUIRE(found);
    }
}

// 定石にない局面は miss（異常ではない）になる
void test_unknown_position_is_miss() {
    const OpeningBook book = default_start_book();
    const Board board = after_black_move(Position{2, 3});
    const BookLookup lookup = lookup_book(book, board, Player::White, RulesetIdentity{});
    KADOKA_REQUIRE(lookup.kind == BookLookupKind::Miss);
    KADOKA_REQUIRE(lookup.candidates.empty());
}

// 重みが最大の手を deterministic に選び、同点は手の位置が小さい方を選ぶ
void test_deterministic_selection_and_tie_ordering() {
    const std::vector<BookCandidate> heavy{
        BookCandidate{Position{4, 5}, 3.0, std::nullopt, false, false},
        BookCandidate{Position{2, 3}, 1.0, std::nullopt, false, false},
    };
    const BookCandidate picked = select_book_candidate(heavy, SelectionMode::Deterministic, std::nullopt);
    KADOKA_REQUIRE(picked.move == (Position{4, 5}));


    // 同点は入力の順序に依らず、行・列の小さい手（2,3）を選ぶ
    const std::vector<BookCandidate> tie_a{
        BookCandidate{Position{4, 5}, 1.0, std::nullopt, false, false},
        BookCandidate{Position{2, 3}, 1.0, std::nullopt, false, false},
    };
    const std::vector<BookCandidate> tie_b{tie_a[1], tie_a[0]};
    KADOKA_REQUIRE(select_book_candidate(tie_a, SelectionMode::Deterministic, std::nullopt).move ==
                   (Position{2, 3}));
    KADOKA_REQUIRE(select_book_candidate(tie_b, SelectionMode::Deterministic, std::nullopt).move ==
                   (Position{2, 3}));
}

// 同じ seed なら同じ手（replay）、複数の seed では両方の候補が選ばれる（weighted）
void test_weighted_selection_replays_and_uses_all_candidates() {
    const std::vector<BookCandidate> candidates{
        BookCandidate{Position{2, 3}, 1.0, std::nullopt, false, false},
        BookCandidate{Position{4, 5}, 1.0, std::nullopt, false, false},
    };
    bool saw_first = false;
    bool saw_second = false;
    for (std::uint64_t root = 1; root <= 200; ++root) {
        SeedContext seed;
        seed.root_seed = root;
        seed.game_id = "game-a";
        seed.ply = 0;
        seed.component_id = "kadoka.opening_book.test";
        seed.purpose = std::string(kSeedPurposeOpeningChoice);
        const Position first = select_book_candidate(candidates, SelectionMode::Weighted, seed).move;
        const Position second = select_book_candidate(candidates, SelectionMode::Weighted, seed).move;
        KADOKA_REQUIRE(first == second);
        if (first == (Position{2, 3})) saw_first = true;
        if (first == (Position{4, 5})) saw_second = true;
    }
    KADOKA_REQUIRE(saw_first && saw_second);

    // weighted は seed が無いと選べない（乱数の出所を黙って決めない）
    require_throws([&] { static_cast<void>(select_book_candidate(candidates, SelectionMode::Weighted, std::nullopt)); });
}

// 重みが大きい手を deterministic に選ぶ AI の入口。2手の entry で重み 3 の手が選ばれる
void test_book_hit_selects_highest_weight_move() {
    const OpeningBook book = start_only_book({{Position{2, 3}, 1.0}, {Position{4, 5}, 3.0}});
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 8, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{0, 0}, calls));
    const Board board = start_board();
    const CoreStateView view{&board, Player::Black, {}, RulesetIdentity{}};
    const AIOutput output = ai.think(view);
    KADOKA_REQUIRE(ai_output_selected_move(output) == (Position{4, 5}));
    KADOKA_REQUIRE(*calls == 0);
}

// miss は fallback へ handoff する。異常ではなく、inspect では hit=false になる
void test_miss_hands_off_to_fallback() {
    const OpeningBook book = default_start_book();
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 8, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));
    const Board board = after_black_move(Position{2, 3});
    const CoreStateView view{&board, Player::White, {}, RulesetIdentity{}};
    const AIInspection inspection = ai.inspect(view);
    KADOKA_REQUIRE(ai_output_selected_move(inspection.output) == (Position{5, 2}));
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.hit") == "false");
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.exit_reason") == "miss");
    KADOKA_REQUIRE(diagnostic_value(inspection, "fallback") == "stub");
    KADOKA_REQUIRE(*calls == 1);
}

// 一度 miss した対局は、定石にある局面に戻っても midgame に固定される（sticky）。start_game で解除される
void test_sticky_book_off_and_reset_by_start_game() {
    const OpeningBook book = default_start_book();
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 8, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));

    const Board miss_board = after_black_move(Position{2, 3});
    const CoreStateView miss_view{&miss_board, Player::White, {}, RulesetIdentity{}};
    static_cast<void>(ai.think(miss_view));

    const Board start = start_board();
    const CoreStateView start_view{&start, Player::Black, {}, RulesetIdentity{}};
    const AIInspection sticky = ai.inspect(start_view);
    KADOKA_REQUIRE(diagnostic_value(sticky, "book.exit_reason") == "sticky_book_off");
    KADOKA_REQUIRE(ai_output_selected_move(sticky.output) == (Position{5, 2}));

    // 新しい対局では定石を使える
    MatchAIContext context;
    context.game_id = "game-2";
    context.seed = 7;
    ai.start_game(context);
    const AIInspection fresh = ai.inspect(start_view);
    KADOKA_REQUIRE(diagnostic_value(fresh, "book.exit_reason") == "in_book");
}

// reenter_book を許可した研究 profile では、定石に戻った局面を再び使う
void test_optional_reentry_profile_uses_book_again() {
    const OpeningBook book = default_start_book();
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 8, true, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));
    const Board miss_board = after_black_move(Position{2, 3});
    const CoreStateView miss_view{&miss_board, Player::White, {}, RulesetIdentity{}};
    static_cast<void>(ai.think(miss_view));

    const Board start = start_board();
    const CoreStateView start_view{&start, Player::Black, {}, RulesetIdentity{}};
    const AIInspection reentered = ai.inspect(start_view);
    KADOKA_REQUIRE(diagnostic_value(reentered, "book.exit_reason") == "in_book");
    KADOKA_REQUIRE(diagnostic_value(reentered, "book.reentry_policy") == "reenter");
    // 研究 profile は設定の fingerprint が標準と変わる
    KADOKA_REQUIRE(opening_config_fingerprint(OpeningBookConfig{true, 8, true, SelectionMode::Deterministic}) !=
                   opening_config_fingerprint(OpeningBookConfig{true, 8, false, SelectionMode::Deterministic}));
}

// 手数の上限を超えると、定石の entry があっても使わない
void test_phase_upper_bound_stops_book() {
    const Board after = after_black_move(Position{2, 3});
    std::vector<BookEntry> entries{
        make_entry(start_board(), Player::Black, start_moves()),
        make_entry(after, Player::White, {{Position{2, 2}, 1.0}}),
    };
    const OpeningBook book = OpeningBook::from_entries(8, RulesetIdentity{}, std::move(entries));
    auto calls = std::make_shared<int>(0);
    // 上限 0 なので、手数 1 の局面（定石にある）は使わない
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 0, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));
    const CoreStateView view{&after, Player::White, {}, RulesetIdentity{}};
    const AIInspection inspection = ai.inspect(view);
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.exit_reason") == "phase_end");
    KADOKA_REQUIRE(*calls == 1);
}

// 定石が無効（disabled）なら、定石を引かずに fallback を使う
void test_disabled_profile_uses_fallback() {
    const OpeningBook book = default_start_book();
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{false, 8, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));
    const Board start = start_board();
    const CoreStateView view{&start, Player::Black, {}, RulesetIdentity{}};
    const AIInspection inspection = ai.inspect(view);
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.exit_reason") == "book_disabled");
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.enabled") == "false");
    KADOKA_REQUIRE(*calls == 1);
}

// 合法手が1つだけなら定石を引かずにその手を返し、fallback は呼ばない
void test_one_legal_move_skips_lookup() {
    // 白 (0,1) を黒 (0,2) が挟める。黒の合法手は (0,0) だけ
    // Board(8) は開始局面を置くため、先に全マスを空にする
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) board.set(Position{row, col}, Cell::Empty);
    }
    board.set(Position{0, 1}, Cell::White);
    board.set(Position{0, 2}, Cell::Black);
    KADOKA_REQUIRE(rules::legal_moves(board, Player::Black).size() == 1);

    const OpeningBook book = default_start_book();
    auto calls = std::make_shared<int>(0);
    OpeningBookAI ai("test.book", book, OpeningBookConfig{true, 8, false, SelectionMode::Deterministic},
                     std::make_unique<StubFallback>(Position{5, 2}, calls));
    const CoreStateView view{&board, Player::Black, {}, RulesetIdentity{}};
    const AIInspection inspection = ai.inspect(view);
    KADOKA_REQUIRE(ai_output_selected_move(inspection.output) == (Position{0, 0}));
    KADOKA_REQUIRE(diagnostic_value(inspection, "book.exit_reason") == "single_legal_move");
    KADOKA_REQUIRE(*calls == 0);
}

// 不正な entry は読み込み時に拒否する（fail closed）
void test_invalid_entries_are_rejected() {
    // 非合法な候補（開始局面の (0,0)）
    require_throws([] {
        static_cast<void>(OpeningBook::from_entries(
            8, RulesetIdentity{}, {make_entry(start_board(), Player::Black, {{Position{0, 0}, 1.0}})}));
    });

    // 候補が空
    require_throws([] {
        BookEntry entry = make_entry(start_board(), Player::Black, start_moves());
        entry.candidates.clear();
        static_cast<void>(OpeningBook::from_entries(8, RulesetIdentity{}, {entry}));
    });

    // 重みが 0 以下、または有限でない
    require_throws([] {
        static_cast<void>(OpeningBook::from_entries(
            8, RulesetIdentity{}, {make_entry(start_board(), Player::Black, {{Position{2, 3}, 0.0}})}));
    });

    // 同じ正準形の entry が2つ
    require_throws([] {
        const BookEntry entry = make_entry(start_board(), Player::Black, start_moves());
        static_cast<void>(OpeningBook::from_entries(8, RulesetIdentity{}, {entry, entry}));
    });

    // 正準形でない局面（対称変換で別の書式になる）
    require_throws([] {
        const BookEntry canonical = make_entry(start_board(), Player::Black, start_moves());
        const PositionIdentity canonical_identity = canonical.canonical;
        PositionIdentity raw;
        bool found = false;
        for (BoardSymmetry symmetry : {BoardSymmetry::Rotate90, BoardSymmetry::Transpose,
                                       BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
                                       BoardSymmetry::Rotate180, BoardSymmetry::Rotate270,
                                       BoardSymmetry::AntiTranspose}) {
            raw = apply_symmetry(canonical_identity, symmetry);
            if (raw.board != canonical_identity.board) {
                found = true;
                break;
            }
        }
        KADOKA_REQUIRE(found);
        BookEntry broken{raw, canonical.candidates};
        static_cast<void>(OpeningBook::from_entries(8, RulesetIdentity{}, {broken}));
    });

    // 8x8 以外の盤面は対象外
    require_throws([] { static_cast<void>(OpeningBook::from_entries(6, RulesetIdentity{}, {})); });
}

// 表の fingerprint は内容で決まり、重みが変わると変わる
void test_book_fingerprint_follows_content() {
    const OpeningBook a = start_only_book({{Position{2, 3}, 1.0}, {Position{4, 5}, 2.0}});
    const OpeningBook same = start_only_book({{Position{2, 3}, 1.0}, {Position{4, 5}, 2.0}});
    const OpeningBook changed = start_only_book({{Position{2, 3}, 1.0}, {Position{4, 5}, 3.0}});
    KADOKA_REQUIRE(a.fingerprint() == same.fingerprint());
    KADOKA_REQUIRE(a.fingerprint() != changed.fingerprint());
    KADOKA_REQUIRE(a.fingerprint().rfind("fnv1a64:", 0) == 0);
}

// fallback が無い AI は作らない（ランダム手へ逃げないため）
void test_fallback_is_required() {
    require_throws([] {
        OpeningBookAI ai("test.book", default_start_book(),
                         OpeningBookConfig{true, 8, false, SelectionMode::Deterministic}, nullptr);
    });
}

}  // namespace

int main() {
    try {
        test_symmetry_equivalent_position_hits();
        test_inverse_transformed_move_is_legal_and_original();
        test_unknown_position_is_miss();
        test_deterministic_selection_and_tie_ordering();
        test_weighted_selection_replays_and_uses_all_candidates();
        test_book_hit_selects_highest_weight_move();
        test_miss_hands_off_to_fallback();
        test_sticky_book_off_and_reset_by_start_game();
        test_optional_reentry_profile_uses_book_again();
        test_phase_upper_bound_stops_book();
        test_disabled_profile_uses_fallback();
        test_one_legal_move_skips_lookup();
        test_invalid_entries_are_rejected();
        test_book_fingerprint_follows_content();
        test_fallback_is_required();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "opening book tests: OK\n";
    return 0;
}
