#include <exception>
#include <iostream>
#include <vector>

#include "kadoka_othello/presentation.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// 受け取ったイベントを順番どおり記録するだけの送り先
class RecordingSink final : public PresentationSink {
public:
    void on_event(const PresentationEventRecord& event) override { events.push_back(event); }
    std::vector<PresentationEventRecord> events;
};

// おばけモードの設定を作る
PresentationSettings on_settings() {
    PresentationSettings settings;
    settings.obake_mode = true;
    return settings;
}

// 黒の合法手（初期配置の 4 手のうち 1 つ）を返す
Position first_legal(const Game& game) {
    return game.legal_moves().front();
}

// OFF の時は既定の名前も含めて解決しない（#130）
void test_resolver_is_empty_when_off() {
    const SettingsCharacterResolver resolver{PresentationSettings{}};
    KADOKA_REQUIRE(!resolver.resolve(Player::Black).has_value());
    KADOKA_REQUIRE(!resolver.resolve(Player::White).has_value());
}

// ON の時、黒と白はそれぞれ割り当てた名前を解決する（#130）
void test_resolver_maps_side_to_character() {
    const SettingsCharacterResolver resolver{on_settings()};
    KADOKA_REQUIRE(resolver.resolve(Player::Black) == std::optional<CharacterId>("kadoka"));
    KADOKA_REQUIRE(resolver.resolve(Player::White) == std::optional<CharacterId>("maru"));
}

// 名前が空なら ON でも演出しない（設定の欠けを既存の経路で補う）（#130）
void test_resolver_empty_name_falls_back() {
    PresentationSettings settings = on_settings();
    settings.white_character.clear();
    const SettingsCharacterResolver resolver{settings};
    KADOKA_REQUIRE(resolver.resolve(Player::Black).has_value());
    KADOKA_REQUIRE(!resolver.resolve(Player::White).has_value());
}

// OFF の時は演出イベントを送らず、盤面は Game::play と同じ結果になる（既存の経路・#130）
void test_off_path_matches_plain_play_without_events() {
    Game plain(8);
    Game routed(8);
    const SettingsCharacterResolver resolver{PresentationSettings{}};
    RecordingSink sink;
    PresentationDispatcher dispatcher(resolver, &sink);

    const Position move = first_legal(plain);
    KADOKA_REQUIRE(plain.play(move));
    KADOKA_REQUIRE(dispatcher.submit(routed, move));
    KADOKA_REQUIRE(sink.events.empty());
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            KADOKA_REQUIRE(plain.board().at(Position{row, col}) == routed.board().at(Position{row, col}));
        }
    }
    KADOKA_REQUIRE(plain.current_player() == routed.current_player());
}

// ON の時、決定イベントは盤面を変える前に、反映イベントは反映の後に送られる（#130）
void test_decide_then_apply_order_when_on() {
    Game game(8);
    const SettingsCharacterResolver resolver{on_settings()};
    RecordingSink sink;
    PresentationDispatcher dispatcher(resolver, &sink);

    const Position move = first_legal(game);
    const std::optional<MoveDecision> decision = dispatcher.decide(game, move);
    KADOKA_REQUIRE(decision.has_value());
    // 決定の時点で Board はまだ変わっていない
    KADOKA_REQUIRE(game.ply() == 0);
    KADOKA_REQUIRE(sink.events.size() == 1);
    KADOKA_REQUIRE(sink.events[0].type == PresentationEventType::MoveDecided);
    KADOKA_REQUIRE(sink.events[0].decision.actor_character == std::optional<CharacterId>("kadoka"));

    KADOKA_REQUIRE(dispatcher.apply(game, *decision));
    KADOKA_REQUIRE(game.ply() == 1);
    KADOKA_REQUIRE(sink.events.size() == 2);
    KADOKA_REQUIRE(sink.events[1].type == PresentationEventType::BoardApplied);
    KADOKA_REQUIRE(sink.events[1].decision.move.position == move);
}

// 白の着手は白の名前で演出される（#130）
void test_white_move_uses_white_character() {
    Game game(8);
    const SettingsCharacterResolver resolver{on_settings()};
    RecordingSink sink;
    PresentationDispatcher dispatcher(resolver, &sink);

    KADOKA_REQUIRE(dispatcher.submit(game, first_legal(game)));  // 黒
    KADOKA_REQUIRE(game.current_player() == Player::White);
    sink.events.clear();
    KADOKA_REQUIRE(dispatcher.submit(game, first_legal(game)));  // 白
    KADOKA_REQUIRE(!sink.events.empty());
    KADOKA_REQUIRE(sink.events.front().decision.actor_character == std::optional<CharacterId>("maru"));
}

// 不正な着手は決定にならず、盤面もイベントも変わらない（Game が合法性の権限）（#130）
void test_illegal_move_changes_nothing() {
    Game game(8);
    const SettingsCharacterResolver resolver{on_settings()};
    RecordingSink sink;
    PresentationDispatcher dispatcher(resolver, &sink);

    KADOKA_REQUIRE(!dispatcher.decide(game, Position{0, 0}).has_value());
    KADOKA_REQUIRE(!dispatcher.submit(game, Position{0, 0}));
    KADOKA_REQUIRE(game.ply() == 0);
    KADOKA_REQUIRE(sink.events.empty());
}

// 決定と現在の盤面が合わない時は反映しない（二重適用の防止）（#130）
void test_apply_rejects_stale_decision() {
    Game game(8);
    const SettingsCharacterResolver resolver{on_settings()};
    PresentationDispatcher dispatcher(resolver, nullptr);

    const std::optional<MoveDecision> decision = dispatcher.decide(game, first_legal(game));
    KADOKA_REQUIRE(decision.has_value());
    KADOKA_REQUIRE(dispatcher.apply(game, *decision));
    // 同じ決定を2回反映しても、2回目は手数が合わないので何もしない
    KADOKA_REQUIRE(!dispatcher.apply(game, *decision));
    KADOKA_REQUIRE(game.ply() == 1);
}

}  // namespace

int main() {
    try {
        test_resolver_is_empty_when_off();
        test_resolver_maps_side_to_character();
        test_resolver_empty_name_falls_back();
        test_off_path_matches_plain_play_without_events();
        test_decide_then_apply_order_when_on();
        test_white_move_uses_white_character();
        test_illegal_move_changes_nothing();
        test_apply_rejects_stale_decision();
        std::cout << "presentation tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
