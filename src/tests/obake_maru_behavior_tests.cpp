#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/obake_maru.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

// inspect の診断から key の値を読む。無ければ空文字
std::string diagnostic_value(const AIInspection& inspection, const std::string& key) {
    for (const AIDiagnostic& diagnostic : inspection.diagnostics) {
        if (diagnostic.key == key) return diagnostic.value;
    }
    return {};
}

// 同じ盤面に対して think を繰り返し、選ばれた手の列を返す
std::vector<Position> trace_on_same_board(ObakeMaruAI& engine, const Board& board, std::size_t calls) {
    std::vector<Position> moves;
    for (std::size_t i = 0; i < calls; ++i) {
        const AIOutput output = engine.think(AIInput{&board, Player::Black, {}});
        const auto selected = ai_output_selected_move(output);
        KADOKA_REQUIRE(selected.has_value());
        moves.push_back(*selected);
    }
    return moves;
}

// 固定 seed の trace は、同じ seed なら完全に一致し、別の seed なら一致しない（fixed-seed replay）
void test_fixed_seed_trace_replays() {
    const Board board(8);
    ObakeMaruAI first(77);
    ObakeMaruAI second(77);
    ObakeMaruAI other(78);

    const std::vector<Position> a = trace_on_same_board(first, board, 40);
    const std::vector<Position> b = trace_on_same_board(second, board, 40);
    const std::vector<Position> c = trace_on_same_board(other, board, 40);

    KADOKA_REQUIRE(a.size() == b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        KADOKA_REQUIRE(a[i] == b[i]);
    }
    bool differs = false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (!(a[i] == c[i])) differs = true;
    }
    KADOKA_REQUIRE(differs);
}

// 高いランダム性: 初期局面で繰り返し選ぶと、多くの異なるマスが選ばれる
void test_high_randomness_spreads_choices() {
    const Board board(8);
    ObakeMaruAI engine(2026);
    std::set<std::pair<std::size_t, std::size_t>> distinct;
    for (const Position move : trace_on_same_board(engine, board, 300)) {
        distinct.insert({move.row, move.col});
    }
    // 8x8 の初期局面には空きマスが 60 あるので、十分に広がることを確かめる
    KADOKA_REQUIRE(distinct.size() >= 20);
}

// 直前の手と同じ盤面が再び来たら reject と推定し、直前の 1 マスだけを避ける（reject memory）
void test_immediate_reject_is_inferred_and_penalized() {
    const Board board(8);
    constexpr std::size_t kSeeds = 1500;

    std::size_t retried_same = 0;
    std::size_t fresh_same = 0;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
        // 直前の手 m を決め、同じ盤面で 2 回目を選ぶ
        ObakeMaruAI engine(seed);
        const Position first = *ai_output_selected_move(
            engine.think(AIInput{&board, Player::Black, {}}));

        const AIInspection second = engine.inspect(AIInput{&board, Player::Black, {}});
        KADOKA_REQUIRE(diagnostic_value(second, "last_rejected") == "true");
        if (*ai_output_selected_move(second.output) == first) ++retried_same;

        // 同じ盤面を初めて見る別 seed の engine が m を選ぶ率（基準）
        ObakeMaruAI fresh(seed + 1000000);
        if (*ai_output_selected_move(fresh.think(AIInput{&board, Player::Black, {}})) == first) {
            ++fresh_same;
        }
    }
    // 直前の 1 マスは強く避けられるので、同じ手を選ぶ率は基準より明らかに低い
    KADOKA_REQUIRE(retried_same * 4 < fresh_same);
}

// 別の盤面に進めば古い失敗は忘れ、reject と推定しない（短期 memory）
void test_memory_is_forgotten_after_board_changes() {
    Board board(8);
    ObakeMaruAI engine(5);
    (void)engine.think(AIInput{&board, Player::Black, {}});

    Board next = board;
    next.set(Position{2, 3}, Cell::Black);
    const AIInspection after = engine.inspect(AIInput{&next, Player::White, {}});
    KADOKA_REQUIRE(diagnostic_value(after, "last_rejected") == "false");
}

// 合法手を知らない Maru でも、illegal retry を重ねれば最後の手は必ず合法になり、局は終わる
void test_final_output_is_legal_after_retries() {
    Game game(8);
    ObakeMaruAI engine(99);
    std::size_t guard = 0;

    while (game.status() == GameStatus::Playing && guard < 10000) {
        ++guard;
        if (game.legal_moves().empty()) {
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        // Game が拒否した手は illegal retry とし、同じ盤面で次の候補を求める
        bool played = false;
        for (std::size_t attempt = 0; attempt < 500 && !played; ++attempt) {
            const AIOutput output = engine.think(AIInput{&game.board(), game.current_player(), {}});
            const auto selected = ai_output_selected_move(output);
            KADOKA_REQUIRE(selected.has_value());
            played = game.play(*selected);
        }
        KADOKA_REQUIRE(played);
    }
    KADOKA_REQUIRE(game.status() == GameStatus::Finished);
}

}  // namespace

int main() {
    try {
        test_fixed_seed_trace_replays();
        test_high_randomness_spreads_choices();
        test_immediate_reject_is_inferred_and_penalized();
        test_memory_is_forgotten_after_board_changes();
        test_final_output_is_legal_after_retries();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "obake maru behavior tests passed\n";
    return 0;
}
