#include "kadoka_othello/custom_opening_book.hpp"

#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/rules.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::custom_book;

namespace {

// 関数が指定の例外を投げることを確かめる
template <typename Ex, typename Fn>
void expect_throw(Fn fn) {
    bool thrown = false;
    try {
        fn();
    } catch (const Ex&) {
        thrown = true;
    }
    KADOKA_REQUIRE(thrown);
}

RulesetIdentity standard_rules() {
    return RulesetIdentity{GameVariant::Standard, 1};
}

// 盤面の文字列（. B W、行優先）から盤面を作る
Board board_from_string(std::size_t n, const std::string& text) {
    Board board(n);
    for (std::size_t r = 0; r < n; ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            const char ch = text[r * n + c];
            const Cell cell = ch == 'B' ? Cell::Black : (ch == 'W' ? Cell::White : Cell::Empty);
            board.set(Position{r, c}, cell);
        }
    }
    return board;
}

// 盤面を文字列にする
std::string board_to_string(const Board& board) {
    std::string text;
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            const Cell cell = board.at(Position{r, c});
            text += cell == Cell::Black ? 'B' : (cell == Cell::White ? 'W' : '.');
        }
    }
    return text;
}

// 標準の初期局面（中央 4 マス）
Board initial_board(std::size_t n) {
    Board board(n);
    const std::size_t h = n / 2;
    board.set(Position{h - 1, h - 1}, Cell::White);
    board.set(Position{h - 1, h}, Cell::Black);
    board.set(Position{h, h - 1}, Cell::Black);
    board.set(Position{h, h}, Cell::White);
    return board;
}

// 非対称な局面（対称変換で同じ盤面にならない）。8x8 で黒番
Board asymmetric_board() {
    Board board = initial_board(8);
    // 左上寄りに石を足し、盤面の対称性を崩す
    board.set(Position{1, 2}, Cell::Black);
    board.set(Position{2, 1}, Cell::White);
    board.set(Position{0, 3}, Cell::Black);
    board.set(Position{3, 0}, Cell::White);
    return board;
}

// 初期局面を正準形にした entry を含む 8x8 の book の見出し
RuntimeBookHeader header_for(std::vector<std::size_t> sizes = {8}) {
    RuntimeBookHeader h;
    h.book_id = "test_book";
    h.generation = 1;
    h.code_version = "test";
    h.rules = standard_rules();
    h.board_sizes = std::move(sizes);
    return h;
}

// 正準形の entry（初期局面、黒番の合法手のうち最初の手）
SourceEntry canonical_initial_entry(std::size_t n) {
    const Board board = initial_board(n);
    const auto moves = rules::legal_moves(board, Player::Black);
    KADOKA_REQUIRE(!moves.empty());
    const CanonicalPositionIdentity canon = canonicalize_position_identity(
        make_position_identity(board, Player::Black, standard_rules()));
    // 正準形の盤面に合う手を、正準形の盤面で求める
    const Board canonical_board = board_from_string(n, canon.canonical.board);
    const auto canonical_moves = rules::legal_moves(canonical_board, Player::Black);
    KADOKA_REQUIRE(!canonical_moves.empty());
    SourceEntry e;
    e.entry_id = "entry_initial";
    e.position = canon.canonical;
    e.fixed_move = canonical_moves.front();
    e.origin = EntryOrigin::SeedLocked;
    e.lineage_ids = {"opening_a", "opening_b"};
    e.trust_level = TrustLevel::Manual;
    e.created_generation = 1;
    return e;
}

// round-trip: compile → serialize → parse → serialize で同じ文字列と同じ checksum になる
void test_round_trip_is_stable() {
    const SourceEntry e = canonical_initial_entry(8);
    const RuntimeBook book = compile_runtime_book(header_for(), {e});
    const std::string text = serialize_runtime_book(book);
    const RuntimeBook parsed = parse_runtime_book(text);
    KADOKA_REQUIRE(parsed.content_checksum == book.content_checksum);
    KADOKA_REQUIRE(serialize_runtime_book(parsed) == text);
    KADOKA_REQUIRE(parsed.entries.size() == 1);
    KADOKA_REQUIRE(parsed.header.source_checksum == book.header.source_checksum);
    KADOKA_REQUIRE(text.find("\"format\":\"kadoka.custom_opening_book.v1\"") != std::string::npos);
}

// 同じ内容は再 build しても同じ checksum になる（版ではなく内容で同一性を決める）
void test_same_content_gives_same_checksum() {
    const SourceEntry e = canonical_initial_entry(8);
    const RuntimeBook a = compile_runtime_book(header_for(), {e});
    const RuntimeBook b = compile_runtime_book(header_for(), {e});
    KADOKA_REQUIRE(a.content_checksum == b.content_checksum);
    KADOKA_REQUIRE(serialize_runtime_book(a) == serialize_runtime_book(b));
}

// 合法でない固定手は compile で拒否する
void test_illegal_entry_is_rejected() {
    SourceEntry e = canonical_initial_entry(8);
    e.fixed_move = Position{0, 0};  // 初期局面の隅は合法でない
    expect_throw<std::invalid_argument>([&] { (void)(compile_runtime_book(header_for(), {e})); });
}

// 盤外の固定手は拒否する
void test_out_of_bounds_move_is_rejected() {
    SourceEntry e = canonical_initial_entry(8);
    e.fixed_move = Position{8, 0};
    expect_throw<std::invalid_argument>([&] { (void)(compile_runtime_book(header_for(), {e})); });
}

// 正準形でない局面（対称変換で別の形になる盤面）は拒否する
void test_non_canonical_position_is_rejected() {
    const CanonicalPositionIdentity canon = canonicalize_position_identity(
        make_position_identity(asymmetric_board(), Player::Black, standard_rules()));
    // 正準形を回転・反転して、正準形とは別の盤面にする
    PositionIdentity non = apply_symmetry(canon.canonical, BoardSymmetry::Rotate90);
    KADOKA_REQUIRE(canonicalize_position_identity(non).canonical.board != non.board);
    const Board non_board = board_from_string(8, non.board);
    const auto moves = rules::legal_moves(non_board, Player::Black);
    KADOKA_REQUIRE(!moves.empty());
    SourceEntry e;
    e.entry_id = "non_canonical";
    e.position = non;
    e.fixed_move = moves.front();
    expect_throw<std::invalid_argument>([&] { (void)compile_runtime_book(header_for(), {e}); });
}

// 同じ局面キーの entry（seed と promoted の衝突を含む）は拒否する
void test_duplicate_key_is_rejected() {
    const SourceEntry a = canonical_initial_entry(8);
    SourceEntry b = a;
    b.entry_id = "entry_other";
    b.origin = EntryOrigin::Promoted;
    expect_throw<std::invalid_argument>([&] { (void)(compile_runtime_book(header_for(), {a, b})); });
}

// entry の盤面サイズが book の対象外なら拒否する
void test_board_size_outside_book_is_rejected() {
    const SourceEntry e = canonical_initial_entry(8);
    expect_throw<std::invalid_argument>([&] { (void)(compile_runtime_book(header_for({6, 10}), {e})); });
}

// 手番を書き換えた JSON（board/side mismatch）は局面キーの不一致で拒否する
void test_board_side_mismatch_is_rejected() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    std::string text = serialize_runtime_book(book);
    const std::string from = "\"side\":\"B\"";
    const auto pos = text.find(from);
    KADOKA_REQUIRE(pos != std::string::npos);
    text.replace(pos, from.size(), "\"side\":\"W\"");
    expect_throw<std::invalid_argument>([&] { (void)(parse_runtime_book(text)); });
}

// 未知の format（版違い）は拒否する
void test_unknown_format_version_is_rejected() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    std::string text = serialize_runtime_book(book);
    const std::string from = "kadoka.custom_opening_book.v1";
    text.replace(text.find(from), from.size(), "kadoka.custom_opening_book.v9");
    expect_throw<std::invalid_argument>([&] { (void)(parse_runtime_book(text)); });
}

// 本文を改ざんすると content_checksum が一致せず拒否する
void test_tampered_content_is_rejected() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    std::string text = serialize_runtime_book(book);
    const std::string from = "entry_initial";
    text.replace(text.find(from), from.size(), "entry_tampered");
    expect_throw<std::invalid_argument>([&] { (void)(parse_runtime_book(text)); });
}

// 壊れた JSON と余分な文字は拒否する（strict parse）
void test_malformed_json_is_rejected() {
    expect_throw<std::invalid_argument>([&] { (void)(parse_runtime_book("{\"format\":")); });
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    expect_throw<std::invalid_argument>([&] { (void)(parse_runtime_book(serialize_runtime_book(book) + "x")); });
}

// 対称変換の逆変換が正しい（マスの写像が元に戻る）
void test_inverse_symmetry_maps_back() {
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity, BoardSymmetry::Rotate90, BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270, BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (std::size_t n : {6, 8, 10}) {
        for (BoardSymmetry t : all) {
            for (std::size_t r = 0; r < n; ++r) {
                for (std::size_t c = 0; c < n; ++c) {
                    const Position p{r, c};
                    const Position q = map_position_under_symmetry(t, p, n);
                    const Position back = map_position_under_symmetry(inverse_symmetry(t), q, n);
                    KADOKA_REQUIRE(back.row == p.row && back.col == p.col);
                }
            }
        }
    }
}

// 対称変換した盤面で引くと hit になり、手は元の盤面の合法手へ戻る（8 通り・6/8/10）
void test_lookup_hits_under_all_symmetries() {
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity, BoardSymmetry::Rotate90, BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270, BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (std::size_t n : {6, 8, 10}) {
        // 初期局面は対称なので、正準形の手が複数の変換で当たる。どの変換でも合法手で返すことを確かめる
        const SourceEntry e = canonical_initial_entry(n);
        const RuntimeBook book = compile_runtime_book(header_for({n}), {e});
        for (BoardSymmetry t : all) {
            const PositionIdentity raw_identity = apply_symmetry(e.position, t);
            const Board raw = board_from_string(n, raw_identity.board);
            const CustomLookupResult result = lookup_runtime_book(book, raw, Player::Black, standard_rules());
            KADOKA_REQUIRE(result.kind == CustomLookupKind::Hit);
            KADOKA_REQUIRE(result.entry_id == "entry_initial");
            KADOKA_REQUIRE(rules::is_legal_move(raw, result.move, Player::Black));
            KADOKA_REQUIRE(result.lineage_ids.size() == 2);
        }
    }
}

// 非対称な局面では、変換で写した固定手が正確に戻る（deterministic fixture）
void test_lookup_maps_move_exactly_for_asymmetric_position() {
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity, BoardSymmetry::Rotate90, BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270, BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    const Board base = asymmetric_board();
    const CanonicalPositionIdentity base_canon = canonicalize_position_identity(
        make_position_identity(base, Player::Black, standard_rules()));
    const Board canon_board = board_from_string(8, base_canon.canonical.board);
    const auto canon_moves = rules::legal_moves(canon_board, Player::Black);
    KADOKA_REQUIRE(!canon_moves.empty());
    SourceEntry e;
    e.entry_id = "asym";
    e.position = base_canon.canonical;
    e.fixed_move = canon_moves.back();
    e.origin = EntryOrigin::Promoted;
    e.trust_level = TrustLevel::Searched;
    e.created_generation = 2;
    const RuntimeBook book = compile_runtime_book(header_for(), {e});

    for (BoardSymmetry t : all) {
        const PositionIdentity raw_identity = apply_symmetry(base_canon.canonical, t);
        const Board raw = board_from_string(8, raw_identity.board);
        const CustomLookupResult result = lookup_runtime_book(book, raw, Player::Black, standard_rules());
        KADOKA_REQUIRE(result.kind == CustomLookupKind::Hit);
        // 正準形から raw へ写した手と一致する（非対称なので変換は一意）
        const Position expected = map_position_under_symmetry(t, e.fixed_move, 8);
        KADOKA_REQUIRE(result.move.row == expected.row && result.move.col == expected.col);
    }
}

// 局面が無い時は miss、手番が違う時も miss（手番は局面キーの一部）
void test_lookup_miss_on_unknown_position_or_side() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    const Board board = initial_board(8);
    const CustomLookupResult white = lookup_runtime_book(book, board, Player::White, standard_rules());
    KADOKA_REQUIRE(white.kind == CustomLookupKind::Miss);
    const CustomLookupResult other = lookup_runtime_book(book, asymmetric_board(), Player::Black, standard_rules());
    KADOKA_REQUIRE(other.kind == CustomLookupKind::Miss);
}

// 規則が違う時は同じ盤面でも miss（規則は局面キーの一部）
void test_lookup_miss_on_different_rules() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    const CustomLookupResult r = lookup_runtime_book(book, initial_board(8), Player::Black,
                                                     RulesetIdentity{GameVariant::Standard, 2});
    KADOKA_REQUIRE(r.kind == CustomLookupKind::Miss);
}

// lookup は book を変えない（seed route の entry は書き換えられない）
void test_lookup_does_not_mutate_book() {
    const RuntimeBook book = compile_runtime_book(header_for(), {canonical_initial_entry(8)});
    const std::string before = serialize_runtime_book(book);
    for (int i = 0; i < 3; ++i) {
        (void)lookup_runtime_book(book, initial_board(8), Player::Black, standard_rules());
    }
    KADOKA_REQUIRE(serialize_runtime_book(book) == before);
}

// 6x6 と 10x10 の book も作れ、同じ規則で往復できる
void test_small_and_large_boards_round_trip() {
    for (std::size_t n : {6, 10}) {
        const RuntimeBook book = compile_runtime_book(header_for({n}), {canonical_initial_entry(n)});
        const RuntimeBook parsed = parse_runtime_book(serialize_runtime_book(book));
        KADOKA_REQUIRE(parsed.content_checksum == book.content_checksum);
    }
}

// 呼ばれた回数を数える合成の fallback（通常推論の代わり）
class CountingFallback final : public IAIEngine {
public:
    // 返す手と、呼ばれた回数の参照
    CountingFallback(Position move, int* calls) : move_(move), calls_(calls) {}

    std::string id() const override { return "counting_fallback"; }

    AIOutput think(const AIInput&) override {
        ++*calls_;
        return AIOutput(move_);
    }

private:
    Position move_;
    int* calls_;
};

// 合成の入力（盤面・手番・規則）
AIInput make_input(const Board& board, Player side) {
    AIInput input;
    input.board = &board;
    input.side_to_move = side;
    input.rules = standard_rules();
    return input;
}

// 盤面の対称変換（元の盤面を t で写す）
Board transformed_board(const Board& board, BoardSymmetry t) {
    const PositionIdentity id = apply_symmetry(make_position_identity(board, Player::Black, standard_rules()), t);
    return board_from_string(board.size(), id.board);
}

// hit の時は登録手を返し、fallback を呼ばない。対称形でも同じ（6・8・10）
void test_ai_hit_returns_fixed_move_without_fallback() {
    const BoardSymmetry all[] = {
        BoardSymmetry::Identity, BoardSymmetry::Rotate90, BoardSymmetry::Rotate180,
        BoardSymmetry::Rotate270, BoardSymmetry::FlipHorizontal, BoardSymmetry::FlipVertical,
        BoardSymmetry::Transpose, BoardSymmetry::AntiTranspose,
    };
    for (std::size_t n : {6, 8, 10}) {
        const SourceEntry e = canonical_initial_entry(n);
        const RuntimeBook book = compile_runtime_book(header_for({n}), {e});
        for (BoardSymmetry t : all) {
            const Board raw = transformed_board(initial_board(n), t);
            int calls = 0;
            CustomOpeningBookAI ai("custom_test", book,
                                   std::make_unique<CountingFallback>(Position{0, 0}, &calls));
            const AIInput input = make_input(raw, Player::Black);
            const AIOutput first = ai.think(input);
            const AIOutput second = ai.think(input);
            KADOKA_REQUIRE(calls == 0);
            KADOKA_REQUIRE(first.decision.kind == AIDecisionKind::Move);
            KADOKA_REQUIRE(ai_output_selected_move(first) == ai_output_selected_move(second));
            const auto moved = ai_output_selected_move(first);
            KADOKA_REQUIRE(moved.has_value());
            KADOKA_REQUIRE(rules::is_legal_move(raw, *moved, Player::Black));
        }
    }
}

// miss・side_to_move 違い・規則違いは fallback に渡る。fallback の手がそのまま返る
void test_ai_miss_falls_back() {
    const SourceEntry e = canonical_initial_entry(8);
    const RuntimeBook book = compile_runtime_book(header_for({8}), {e});
    const Position fallback_move{2, 3};

    // 手番だけ違う同一盤面は miss（混同しない）
    int calls = 0;
    CustomOpeningBookAI ai("custom_test", book, std::make_unique<CountingFallback>(fallback_move, &calls));
    const Board board = initial_board(8);
    const AIOutput out = ai.think(make_input(board, Player::White));
    KADOKA_REQUIRE(calls == 1);
    KADOKA_REQUIRE(ai_output_selected_move(out) == fallback_move);

    // 盤面が登録外（非対称局面）も miss
    calls = 0;
    CustomOpeningBookAI ai2("custom_test", book, std::make_unique<CountingFallback>(fallback_move, &calls));
    const Board other = asymmetric_board();
    const AIOutput out2 = ai2.think(make_input(other, Player::Black));
    KADOKA_REQUIRE(calls == 1);
    KADOKA_REQUIRE(ai_output_selected_move(out2) == fallback_move);
}

// 非合法 entry（盤面が変わって固定手が非合法）は illegal として fallback へ回る
void test_ai_illegal_entry_falls_back() {
    // 初期局面の正準形に、その局面で非合法な手（盤外でない角の偽の手）を入れる
    const RuntimeBook book = compile_runtime_book(header_for({8}), {canonical_initial_entry(8)});
    RuntimeBook broken = book;
    // 盤面の手番は同じで、固定手だけを非合法な手へ差し替える（検査を回避した合成の book）
    for (auto& kv : broken.entries) {
        kv.second.fixed_move = Position{0, 0};
    }
    int calls = 0;
    CustomOpeningBookAI ai("custom_test", broken, std::make_unique<CountingFallback>(Position{2, 3}, &calls));
    const AIInspection inspection = ai.inspect(make_input(initial_board(8), Player::Black));
    KADOKA_REQUIRE(calls == 1);
    bool saw_illegal = false;
    for (const auto& d : inspection.diagnostics) {
        if (d.key == "custom_book.reason" && d.value == "illegal") saw_illegal = true;
    }
    KADOKA_REQUIRE(saw_illegal);
}

// 盤面が無い入力・対応外の盤面は例外にせず fallback（盤面が無い時は Error）
void test_ai_unsupported_board_size_falls_back() {
    const RuntimeBook book = compile_runtime_book(header_for({8}), {canonical_initial_entry(8)});
    int calls = 0;
    CustomOpeningBookAI ai("custom_test", book, std::make_unique<CountingFallback>(Position{2, 3}, &calls));
    // Board は偶数の辺だけ作れる。4 は Board では作れるが book の対応外
    const Board board(4);
    const AIOutput out = ai.think(make_input(board, Player::Black));
    KADOKA_REQUIRE(calls == 1);
    KADOKA_REQUIRE(ai_output_selected_move(out) == (Position{2, 3}));

    AIInput no_board;
    no_board.side_to_move = Player::Black;
    const AIOutput err = ai.think(no_board);
    KADOKA_REQUIRE(err.decision.kind == AIDecisionKind::Error);
}

// fallback が null の時は作らない
void test_ai_rejects_null_fallback() {
    const RuntimeBook book = compile_runtime_book(header_for({8}), {canonical_initial_entry(8)});
    expect_throw<std::invalid_argument>([&] {
        CustomOpeningBookAI ai("custom_test", book, nullptr);
    });
}

// 版の表示は book_id・generation・checksum を含み、固定した版と違えば拒否する
void test_version_label_and_pin() {
    const RuntimeBook book = compile_runtime_book(header_for({8}), {canonical_initial_entry(8)});
    const std::string label = book_version_label(book);
    KADOKA_REQUIRE(label.find("test_book@g1#sha256:") == 0);
    KADOKA_REQUIRE(label.find(book.content_checksum) != std::string::npos);

    require_pinned_version(book, book.content_checksum);
    expect_throw<std::invalid_argument>([&] {
        require_pinned_version(book, "sha256:0000000000000000000000000000000000000000000000000000000000000000");
    });
}

}  // namespace

int main() {
    try {
        test_ai_hit_returns_fixed_move_without_fallback();
        test_ai_miss_falls_back();
        test_ai_illegal_entry_falls_back();
        test_ai_unsupported_board_size_falls_back();
        test_ai_rejects_null_fallback();
        test_version_label_and_pin();
        test_round_trip_is_stable();
        test_same_content_gives_same_checksum();
        test_illegal_entry_is_rejected();
        test_out_of_bounds_move_is_rejected();
        test_non_canonical_position_is_rejected();
        test_duplicate_key_is_rejected();
        test_board_size_outside_book_is_rejected();
        test_board_side_mismatch_is_rejected();
        test_unknown_format_version_is_rejected();
        test_tampered_content_is_rejected();
        test_malformed_json_is_rejected();
        test_inverse_symmetry_maps_back();
        test_lookup_hits_under_all_symmetries();
        test_lookup_maps_move_exactly_for_asymmetric_position();
        test_lookup_miss_on_unknown_position_or_side();
        test_lookup_miss_on_different_rules();
        test_lookup_does_not_mutate_book();
        test_small_and_large_boards_round_trip();
    } catch (const std::exception& ex) {
        std::cerr << "custom_opening_book_tests failed: " << ex.what() << '\n';
        return 1;
    }
    std::cout << "custom_opening_book_tests passed\n";
    return 0;
}
