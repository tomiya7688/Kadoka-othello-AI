#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/slime_experience.hpp"
#include "kadoka_othello/slime_memory.hpp"
#include "kadoka_othello/slime_recall.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::slime;
using kadoka::othello::rules::apply_move;
using kadoka::othello::rules::has_legal_move;
using kadoka::othello::rules::legal_moves;

namespace {

// 盤面の各マスを index の bit で決め、局面と指し手を一意にする（index が違えば必ず別の記憶）
MemoryPayload payload_for(std::uint32_t index) {
    Board board(8);
    for (std::size_t bit = 0; bit < 32; ++bit) {
        if (((index >> bit) & 1u) != 0) {
            board.set(Position{bit / 8, bit % 8}, Cell::Black);
        }
    }
    const Player side = (index % 2 == 0) ? Player::Black : Player::White;
    MemoryPayload payload;
    payload.position = make_position_identity(board, side, RulesetIdentity{});
    payload.move = Move{side, Position{(index >> 5) % 8, (index >> 8) % 8}};
    return payload;
}

// 同じ局面（index=0）に、指し手だけ違う記憶を作る
MemoryPayload same_position_payload(Position move_position, Player side) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    MemoryPayload payload;
    payload.position = make_position_identity(board, side, RulesetIdentity{});
    payload.move = Move{side, move_position};
    return payload;
}

// 乱数の状態を含む、読込用の最小の保存テキストを作る（記憶は memories_text で追加する）
std::string make_text(std::size_t node_count, const std::string& memories_text,
                      const std::string& next_id = "10") {
    std::ostringstream rng;
    rng << SlimeRng(7);
    std::ostringstream out;
    out << kSlimeMemoryFormatHeader << "\n";
    out << "node_count=" << node_count << " max_path_length=8 next_id=" << next_id << "\n";
    out << "rng " << rng.str() << "\n";
    out << "counters collisions=0 displacements=0 forgets=0 reexperiences=0 "
           "forgets_displacement_blocked=0 forgets_unplaceable=0\n";
    out << "recall hits=0 misses=0 timeouts=0 hit_ticks_total=0 hit_ticks_samples=0\n";
    out << memories_text;
    return out.str();
}

// 記憶1行を作る（経路は指定どおり）
std::string memory_line(int id, const std::string& move, const std::string& path,
                        const std::string& board = std::string(64, '.')) {
    std::ostringstream out;
    out << "memory id=" << id << " source=teacher exposure=1 variant=standard rules_version=1"
        << " board_size=8 side=B board=" << board << " move=" << move << " path=" << path << "\n";
    return out.str();
}

// 例外が invalid_argument かを返す
template <typename Callable>
bool throws_invalid_argument(const Callable& callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// ---- #300 魔素ノードの記憶表・容量・保存 ----

// 容量の不変条件: 使用中 + 空き = 総魔素量で、記憶が総魔素量を超えて持たれない
void test_capacity_invariant_under_stress() {
    SlimeMemoryStore store(24, 11);
    for (std::uint32_t index = 0; index < 2000; ++index) {
        store.insert(payload_for(index), ExperienceSource::Teacher);
        std::string reason;
        KADOKA_REQUIRE(store.check_invariants(&reason));
        KADOKA_REQUIRE(store.used_node_count() <= store.node_count());
        KADOKA_REQUIRE(store.used_node_count() + store.free_node_count() == store.node_count());
    }
}

// 保存と読込の往復で、経路・件数・累計・乱数の状態が一致する
void test_round_trip_preserves_paths() {
    SlimeMemoryStore store(40, 3);
    for (std::uint32_t index = 0; index < 60; ++index) {
        store.insert(payload_for(index), index % 2 == 0 ? ExperienceSource::Teacher : ExperienceSource::Self);
    }
    const std::string saved = store.serialize();
    const SlimeMemoryStore loaded = SlimeMemoryStore::deserialize(saved);
    KADOKA_REQUIRE(loaded.serialize() == saved);
    KADOKA_REQUIRE(loaded.memory_count() == store.memory_count());
    KADOKA_REQUIRE(loaded.used_node_count() == store.used_node_count());
    for (const auto& [id, memory] : store.memories()) {
        const SlimeMemory* restored = loaded.find(id);
        KADOKA_REQUIRE(restored != nullptr);
        KADOKA_REQUIRE(restored->path == memory.path);
        KADOKA_REQUIRE(restored->key == memory.key);
    }
}

// 読込後も乱数の状態が引き継がれ、同じ操作で同じ結果になる
void test_restored_store_continues_identically() {
    SlimeMemoryStore original(30, 5);
    for (std::uint32_t index = 0; index < 25; ++index) {
        original.insert(payload_for(index), ExperienceSource::Teacher);
    }
    SlimeMemoryStore restored = SlimeMemoryStore::deserialize(original.serialize());
    for (std::uint32_t index = 25; index < 80; ++index) {
        original.insert(payload_for(index), ExperienceSource::Teacher);
        restored.insert(payload_for(index), ExperienceSource::Teacher);
    }
    KADOKA_REQUIRE(original.serialize() == restored.serialize());
}

// 壊れた保存は読み込まず invalid_argument にする（corruption validation）
void test_corruption_is_rejected() {
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize("kadoka.slime_memory.v0\n");
    }));
    // 同じ魔素を2つの経路が使う
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:0,0", "2,3") + memory_line(2, "B:1,1", "3,4")));
    }));
    // 総魔素量を超える魔素番号
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:0,0", "2,9")));
    }));
    // 盤面に未知の文字
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:0,0", "2,3", std::string(63, '.') + "X")));
    }));
    // 指し手が盤の外
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:9,0", "2,3")));
    }));
    // 経路が空（空要素）
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:0,0", "2,,3")));
    }));
    // 採番より大きい識別子
    KADOKA_REQUIRE(throws_invalid_argument([] {
        (void)SlimeMemoryStore::deserialize(make_text(8, memory_line(50, "B:0,0", "2,3"), "10"));
    }));
    // 正しい入力は通る
    const SlimeMemoryStore ok = SlimeMemoryStore::deserialize(make_text(8, memory_line(1, "B:0,0", "2,3")));
    KADOKA_REQUIRE(ok.memory_count() == 1);
    KADOKA_REQUIRE(ok.used_node_count() == 2);
}

// 未知の由来や規則は保存を拒否する（版付きの入口で守る）
void test_unknown_source_is_rejected() {
    KADOKA_REQUIRE(throws_invalid_argument([] { (void)parse_experience_source("book"); }));
    KADOKA_REQUIRE(parse_experience_source("self") == ExperienceSource::Self);
}

// ---- #301 2〜3魔素の短経路の配置 ----

// 新規記憶は短い経路（2〜3魔素）で、空きが十分なら必ずその長さになる
void test_new_memories_are_shallow_and_capacity_respected() {
    SlimeMemoryStore store(200, 21);
    for (std::uint32_t index = 0; index < 50; ++index) {
        const InsertResult result = store.insert(payload_for(index), ExperienceSource::Teacher);
        KADOKA_REQUIRE(result.status == InsertStatus::Inserted);
        const SlimeMemory* memory = store.find(result.id);
        KADOKA_REQUIRE(memory != nullptr);
        KADOKA_REQUIRE(memory->path.size() >= kMinNewPathLength);
        KADOKA_REQUIRE(memory->path.size() <= kMaxNewPathLength);
    }
    KADOKA_REQUIRE(store.used_node_count() <= store.node_count());
    KADOKA_REQUIRE(store.check_invariants());
}

// 同じ seed なら、配置の結果は完全に同じになる（deterministic test seed）
void test_same_seed_same_layout() {
    SlimeMemoryStore a(32, 99);
    SlimeMemoryStore b(32, 99);
    for (std::uint32_t index = 0; index < 40; ++index) {
        a.insert(payload_for(index), ExperienceSource::Self);
        b.insert(payload_for(index), ExperienceSource::Self);
    }
    KADOKA_REQUIRE(a.serialize() == b.serialize());
}

// 衝突は観測できる（collision counter が増える）
void test_collisions_are_surfaced() {
    SlimeMemoryStore store(12, 4);
    for (std::uint32_t index = 0; index < 40; ++index) {
        store.insert(payload_for(index), ExperienceSource::Teacher);
    }
    KADOKA_REQUIRE(store.event_counters().collisions > 0);
}

// ---- #302 衝突時の押し出し ----

// 押し出しは既存記憶の経路を1魔素伸ばし、payload は変えず、経路は循環しない
void test_displacement_lengthens_old_paths_and_preserves_payload() {
    SlimeMemoryStore store(16, 8);
    std::vector<std::pair<MemoryId, std::string>> keys;
    // 1回の挿入で既存記憶の経路が1魔素伸びた回数を数える（押し出しの直接の証拠）
    std::size_t grown_by_one = 0;
    for (std::uint32_t index = 0; index < 10; ++index) {
        std::map<MemoryId, std::size_t> before;
        for (const auto& [id, memory] : store.memories()) {
            before[id] = memory.path.size();
        }
        const InsertResult result = store.insert(payload_for(index), ExperienceSource::Teacher);
        for (const auto& [id, length] : before) {
            const SlimeMemory* after = store.find(id);
            if (after != nullptr && after->path.size() == length + 1) {
                grown_by_one++;
            }
        }
        if (result.status == InsertStatus::Inserted) {
            keys.emplace_back(result.id, payload_key(payload_for(index)));
        }
    }
    KADOKA_REQUIRE(store.event_counters().displacements > 0);
    KADOKA_REQUIRE(grown_by_one > 0);
    std::string reason;
    KADOKA_REQUIRE(store.check_invariants(&reason));
    for (const auto& [id, key] : keys) {
        const SlimeMemory* memory = store.find(id);
        if (memory == nullptr) continue;
        KADOKA_REQUIRE(memory->key == key);
        KADOKA_REQUIRE(memory->payload.move.position.row < 8);
        KADOKA_REQUIRE(memory->path.size() <= store.max_path_length());
    }
}

// 押し出しで経路が長くなった記憶は、経路長が 3 を超えうる（繰り返し押し出し）
void test_repeated_displacement_grows_path() {
    SlimeMemoryStore store(40, 17, 6);
    const InsertResult first = store.insert(payload_for(1), ExperienceSource::Teacher);
    KADOKA_REQUIRE(first.status == InsertStatus::Inserted);
    for (std::uint32_t index = 2; index < 60; ++index) {
        store.insert(payload_for(index), ExperienceSource::Teacher);
    }
    const SlimeMemory* survivor = store.find(first.id);
    if (survivor != nullptr) {
        KADOKA_REQUIRE(survivor->path.size() >= kMinNewPathLength);
    }
    KADOKA_REQUIRE(store.event_counters().displacements > 0);
    KADOKA_REQUIRE(store.check_invariants());
}

// ---- #303 再経験 ----

// 同一記憶の再挿入は複製せず、件数は変わらず、長くなった経路は短く張り直される
void test_reexperience_keeps_count_and_shortens_path() {
    SlimeMemoryStore store(400, 2, 8);
    const InsertResult first = store.insert(payload_for(7), ExperienceSource::Teacher);
    KADOKA_REQUIRE(first.status == InsertStatus::Inserted);

    // 押し出しで長くなった状態を、保存テキストの経路を書き換えて再現する（記憶は1件だけなので衝突しない）
    std::string saved = store.serialize();
    const std::size_t path_pos = saved.find(" path=");
    KADOKA_REQUIRE(path_pos != std::string::npos);
    const std::size_t line_end = saved.find('\n', path_pos);
    saved.replace(path_pos, line_end - path_pos, " path=10,11,12,13,14,15");
    SlimeMemoryStore lengthened = SlimeMemoryStore::deserialize(saved);
    KADOKA_REQUIRE(lengthened.find(first.id)->path.size() == 6);

    const InsertResult again = lengthened.insert(payload_for(7), ExperienceSource::Self);
    KADOKA_REQUIRE(again.status == InsertStatus::Refreshed);
    KADOKA_REQUIRE(again.id == first.id);
    KADOKA_REQUIRE(lengthened.memory_count() == 1);
    const SlimeMemory* memory = lengthened.find(first.id);
    KADOKA_REQUIRE(memory != nullptr);
    KADOKA_REQUIRE(memory->exposure_count == 2);
    KADOKA_REQUIRE(memory->source == ExperienceSource::Teacher);
    KADOKA_REQUIRE(memory->path.size() >= kMinNewPathLength && memory->path.size() <= kMaxNewPathLength);
    KADOKA_REQUIRE(lengthened.event_counters().reexperiences == 1);
    KADOKA_REQUIRE(lengthened.used_node_count() == memory->path.size());
    KADOKA_REQUIRE(lengthened.check_invariants());
}

// ---- #304 忘却 ----

// 時間経過での削除は無い: 挿入せず操作もしなければ、記憶は消えない
void test_no_time_decay_deletion() {
    SlimeMemoryStore store(64, 1);
    store.insert(payload_for(3), ExperienceSource::Teacher);
    store.insert(payload_for(4), ExperienceSource::Teacher);
    const std::string before = store.serialize();
    KADOKA_REQUIRE(store.memory_count() == 2);
    KADOKA_REQUIRE(store.serialize() == before);
    KADOKA_REQUIRE(store.event_counters().forgets == 0);
}

// 忘却は衝突の押し出しができない時だけ起き、空きを回復する
void test_forgetting_only_under_collision_pressure() {
    SlimeMemoryStore roomy(400, 6);
    for (std::uint32_t index = 0; index < 20; ++index) {
        roomy.insert(payload_for(index), ExperienceSource::Teacher);
    }
    KADOKA_REQUIRE(roomy.event_counters().forgets == 0);

    SlimeMemoryStore tight(10, 6, 3);
    for (std::uint32_t index = 0; index < 200; ++index) {
        tight.insert(payload_for(index), ExperienceSource::Teacher);
        KADOKA_REQUIRE(tight.check_invariants());
    }
    const auto& events = tight.event_counters();
    KADOKA_REQUIRE(events.forgets > 0);
    KADOKA_REQUIRE(events.forgets == events.forgets_displacement_blocked + events.forgets_unplaceable);
    KADOKA_REQUIRE(tight.used_node_count() <= tight.node_count());
}

// 忘却で使っていた魔素が空きに戻る
void test_forget_reclaims_nodes() {
    SlimeMemoryStore store(20, 9);
    const InsertResult result = store.insert(payload_for(42), ExperienceSource::Teacher);
    KADOKA_REQUIRE(result.status == InsertStatus::Inserted);
    const std::size_t used = store.used_node_count();
    KADOKA_REQUIRE(store.forget(result.id, ForgetReason::DisplacementBlocked));
    KADOKA_REQUIRE(used > 0);
    KADOKA_REQUIRE(store.used_node_count() == 0);
    KADOKA_REQUIRE(store.free_node_count() == store.node_count());
    KADOKA_REQUIRE(store.memory_count() == 0);
    KADOKA_REQUIRE(!store.forget(result.id, ForgetReason::DisplacementBlocked));
    KADOKA_REQUIRE(store.check_invariants());
}

// ---- #305 想起時間と思考期限 ----

// 経路が長いほど想起は遅く、期限を超えると想起できない
void test_longer_path_recalls_slower_and_deadline_cuts_off() {
    const RecallTiming timing{2, 1, 16};
    KADOKA_REQUIRE(recall_delay_ticks(timing, 2) == 4);
    KADOKA_REQUIRE(recall_delay_ticks(timing, 3) == 5);
    KADOKA_REQUIRE(recall_delay_ticks(timing, 9) > recall_delay_ticks(timing, 2));

    // 経路長 2 と 5 の2件（同じ局面、別の指し手）
    const std::string position_board(64, '.');
    const std::string text = make_text(
        16,
        memory_line(1, "B:2,3", "0,1,2,3,4", position_board) +
            memory_line(2, "B:4,5", "6,7"));
    SlimeMemoryStore store = SlimeMemoryStore::deserialize(text);
    const PositionIdentity query = store.find(1)->payload.position;
    const std::vector<Move> legal{Move{Player::Black, Position{2, 3}}, Move{Player::Black, Position{4, 5}}};

    VirtualClock clock;
    const LookupResult fast = lookup_position(store, query, legal, timing, clock);
    KADOKA_REQUIRE(fast.outcome == RecallOutcome::Hit);
    KADOKA_REQUIRE(fast.move.has_value() && fast.move->position == (Position{4, 5}));
    KADOKA_REQUIRE(fast.arrival_ticks == 4);
    KADOKA_REQUIRE(clock.now() == 4);

    // 期限を 3 にすると、どちらも届かない（記憶は残る）
    const RecallTiming tight{2, 1, 3};
    VirtualClock clock2;
    const LookupResult late = lookup_position(store, query, legal, tight, clock2);
    KADOKA_REQUIRE(late.outcome == RecallOutcome::RememberedNotRecalled);
    KADOKA_REQUIRE(late.fallback_used);
    KADOKA_REQUIRE(clock2.now() == 3);
    KADOKA_REQUIRE(store.memory_count() == 2);
    KADOKA_REQUIRE(store.recall_counters().timeouts == 1);
    KADOKA_REQUIRE(store.recall_counters().hits == 1);
    KADOKA_REQUIRE(store.recall_counters().hit_ticks_total == 4);
}

// ---- #306 局面の想起・最初に届いた手・弱いフォールバック ----

// 未知の局面は Miss とし、合法手の中から弱いフォールバックを選ぶ（合法手だけ）
void test_unknown_position_falls_back_to_legal_move() {
    SlimeMemoryStore store(30, 12);
    store.insert(payload_for(5), ExperienceSource::Teacher);
    const Board board(8);
    const PositionIdentity query = make_position_identity(board, Player::Black, RulesetIdentity{});
    const std::vector<Move> legal{Move{Player::Black, Position{0, 1}}, Move{Player::Black, Position{1, 0}}};
    VirtualClock clock;
    const LookupResult result = lookup_position(store, query, legal, RecallTiming{}, clock);
    KADOKA_REQUIRE(result.outcome == RecallOutcome::Miss);
    KADOKA_REQUIRE(result.fallback_used);
    KADOKA_REQUIRE(result.move.has_value());
    bool is_legal = false;
    for (const Move& move : legal) {
        is_legal = is_legal || (move.position == result.move->position);
    }
    KADOKA_REQUIRE(is_legal);
}

// 合法手が無い局面では指し手を返さない
void test_no_legal_moves_returns_empty() {
    SlimeMemoryStore store(10, 1);
    VirtualClock clock;
    const PositionIdentity query = make_position_identity(Board(8), Player::Black, RulesetIdentity{});
    const LookupResult result = lookup_position(store, query, {}, RecallTiming{}, clock);
    KADOKA_REQUIRE(!result.move.has_value());
    KADOKA_REQUIRE(!result.fallback_used);
}

// 今の合法手に無い記憶の指し手は想起しない（合法手ガード）
void test_illegal_remembered_move_is_skipped() {
    SlimeMemoryStore store(30, 1);
    store.insert(same_position_payload(Position{2, 4}, Player::Black), ExperienceSource::Teacher);
    store.insert(same_position_payload(Position{4, 5}, Player::Black), ExperienceSource::Teacher);
    const PositionIdentity query = same_position_payload(Position{0, 0}, Player::Black).position;
    // 2,4 は今の合法手に無い
    const std::vector<Move> legal{Move{Player::Black, Position{4, 5}}, Move{Player::Black, Position{2, 3}}};
    VirtualClock clock;
    const LookupResult result = lookup_position(store, query, legal, RecallTiming{2, 1, 16}, clock);
    KADOKA_REQUIRE(result.outcome == RecallOutcome::Hit);
    KADOKA_REQUIRE(result.move.has_value() && result.move->position == (Position{4, 5}));
    KADOKA_REQUIRE(result.illegal_skipped == 1);
}

// 同じ seed と時計なら、フォールバックを含む想起の結果が再現する（fixed seed/clock replay）
void test_lookup_replays_with_fixed_seed_and_clock() {
    const Board board(8);
    const PositionIdentity query = make_position_identity(board, Player::Black, RulesetIdentity{});
    const std::vector<Move> legal{Move{Player::Black, Position{0, 1}}, Move{Player::Black, Position{1, 0}},
                                  Move{Player::Black, Position{2, 3}}};
    SlimeMemoryStore a(30, 77);
    SlimeMemoryStore b(30, 77);
    VirtualClock clock_a;
    VirtualClock clock_b;
    for (int step = 0; step < 20; ++step) {
        const LookupResult ra = lookup_position(a, query, legal, RecallTiming{}, clock_a);
        const LookupResult rb = lookup_position(b, query, legal, RecallTiming{}, clock_b);
        KADOKA_REQUIRE(ra.move.has_value() && rb.move.has_value());
        KADOKA_REQUIRE(ra.move->position == rb.move->position);
    }
    KADOKA_REQUIRE(clock_a.now() == clock_b.now());
}

// ---- #307 棋譜の経験取り込み ----

// 合法手を順に打って棋譜を作る（pass は打てる手が無い時だけ記録する）
GameRecord make_game(std::size_t max_moves) {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    Player side = Player::Black;
    GameRecord record;
    record.game_id = "g-test";
    // 局面は初期局面と、指し手・pass の後ごとに書く（Recorder と同じ。ply は 0 から連続する）
    const auto append_state = [&](std::size_t at_ply) {
        BoardStateRecord snapshot;
        snapshot.game_id = record.game_id;
        snapshot.ply = at_ply;
        snapshot.state = make_core_state(CoreStateView{&board, side, CoreTimeState{}, RulesetIdentity{}});
        record.board_states.push_back(snapshot);
    };
    append_state(0);

    std::size_t ply = 0;
    while (ply < max_moves) {
        const auto moves = legal_moves(board, side);
        GameAuxRecord event;
        event.game_id = record.game_id;
        event.event_index = record.aux_events.size();
        event.actor = side;
        if (moves.empty()) {
            const Player other = opponent(side);
            if (!has_legal_move(board, other)) break;
            // 事象の ply は、その pass を行った後の手数（Recorder と同じ）
            ++ply;
            event.ply = ply;
            event.event_type = "pass";
            GameAuxAction action;
            action.type = GameAuxActionType::Pass;
            event.action = action;
            record.aux_events.push_back(event);
            side = other;
            append_state(ply);
            continue;
        }
        // 事象の ply は、その指した後の手数（Recorder と同じ）
        ++ply;
        event.ply = ply;
        event.event_type = "move";
        GameAuxAction action;
        action.type = GameAuxActionType::Move;
        action.move = moves.front();
        event.action = action;
        record.aux_events.push_back(event);
        apply_move(board, moves.front(), side);
        side = opponent(side);
        append_state(ply);
    }
    return record;
}

// 1局の取り込み: 指し手の件数だけ経験になり、繰り返しは複製ではなく再経験になる
void test_import_game_and_repeat_exposure_refreshes() {
    const GameRecord record = make_game(12);
    SlimeMemoryStore store(400, 3);
    ExperienceImportOptions options;
    options.source = ExperienceSource::Teacher;
    options.repeat_exposure = 1;
    const ExperienceImportSummary once = import_game_record(store, record, options);
    KADOKA_REQUIRE(once.games == 1);
    KADOKA_REQUIRE(once.moves == record.aux_events.size() - once.passes);
    KADOKA_REQUIRE(once.inserted + once.refreshed == once.moves);
    KADOKA_REQUIRE(store.check_invariants());

    // 同じ棋譜を3回経験させても、件数は増えず、経験回数の合計が3倍になる
    SlimeMemoryStore repeated(400, 3);
    options.repeat_exposure = 3;
    const ExperienceImportSummary thrice = import_game_record(repeated, record, options);
    KADOKA_REQUIRE(thrice.moves == once.moves);
    KADOKA_REQUIRE(repeated.memory_count() <= thrice.moves);
    std::uint64_t exposures = 0;
    for (const auto& [id, memory] : repeated.memories()) {
        (void)id;
        exposures += memory.exposure_count;
    }
    KADOKA_REQUIRE(exposures == thrice.moves * 3);
}

// 自分の出力を再取り込みしても件数は増えず、由来は最初の経験のまま
void test_self_output_reimport_does_not_copy() {
    const GameRecord record = make_game(10);
    SlimeMemoryStore store(400, 8);
    ExperienceImportOptions teacher;
    teacher.source = ExperienceSource::Teacher;
    import_game_record(store, record, teacher);
    const std::size_t count = store.memory_count();

    ExperienceImportOptions self;
    self.source = ExperienceSource::Self;
    const ExperienceImportSummary again = import_game_record(store, record, self);
    KADOKA_REQUIRE(store.memory_count() == count);
    KADOKA_REQUIRE(again.inserted == 0);
    for (const auto& [id, memory] : store.memories()) {
        (void)id;
        KADOKA_REQUIRE(memory.source == ExperienceSource::Teacher);
        KADOKA_REQUIRE(memory.exposure_count == 2);
    }
}

// パス: 打てる手が無い時のパスは受け付け、経験にしない。打てるのにパスされていれば拒否する
void test_pass_semantics() {
    // 盤を全て白で埋めると、黒は空きマスが無いので打てる手が無い（正しいパス）
    Board board(8);
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t col = 0; col < 8; ++col) {
            board.set(Position{row, col}, Cell::White);
        }
    }
    CoreStateView view;
    view.board = &board;
    view.side_to_move = Player::Black;
    GameRecord record;
    record.game_id = "g-pass";
    BoardStateRecord start;
    start.game_id = record.game_id;
    start.ply = 0;
    start.state = make_core_state(view);
    record.board_states.push_back(start);
    // pass の後の局面（ply 1）も持つ。手番は白に替わる
    BoardStateRecord after_pass = start;
    after_pass.ply = 1;
    after_pass.state.side_to_move = Player::White;
    record.board_states.push_back(after_pass);
    GameAuxRecord pass;
    pass.game_id = record.game_id;
    pass.ply = 1;
    pass.event_index = 0;
    pass.event_type = "pass";
    pass.actor = Player::Black;
    GameAuxAction action;
    action.type = GameAuxActionType::Pass;
    pass.action = action;
    record.aux_events.push_back(pass);

    SlimeMemoryStore store(50, 2);
    ExperienceImportOptions options;
    const ExperienceImportSummary summary = import_game_record(store, record, options);
    KADOKA_REQUIRE(summary.passes == 1);
    KADOKA_REQUIRE(summary.moves == 0);
    KADOKA_REQUIRE(store.memory_count() == 0);

    // 初期局面（黒に手がある）でのパスは拒否する
    GameRecord bad = make_game(0);
    BoardStateRecord bad_after = bad.board_states.front();
    bad_after.ply = 1;
    bad.board_states.push_back(bad_after);
    GameAuxRecord wrong_pass = pass;
    wrong_pass.game_id = bad.game_id;
    wrong_pass.ply = 1;
    bad.aux_events.push_back(wrong_pass);
    KADOKA_REQUIRE(throws_invalid_argument([&bad, &store, &options] {
        import_game_record(store, bad, options);
    }));
}

// 非合法手の棋譜は取り込まない
void test_illegal_move_record_is_rejected() {
    GameRecord record = make_game(0);
    // 指し手の ply（1）と局面を揃え、拒否の理由を非合法な指し手だけにする
    BoardStateRecord after_move = record.board_states.front();
    after_move.ply = 1;
    record.board_states.push_back(after_move);
    GameAuxRecord event;
    event.game_id = record.game_id;
    event.ply = 1;
    event.event_index = 0;
    event.event_type = "move";
    event.actor = Player::Black;
    GameAuxAction action;
    action.type = GameAuxActionType::Move;
    action.move = Position{0, 0};
    event.action = action;
    record.aux_events.push_back(event);
    SlimeMemoryStore store(50, 2);
    KADOKA_REQUIRE(throws_invalid_argument([&record, &store] {
        import_game_record(store, record, ExperienceImportOptions{});
    }));
}

// Recorder が書いた accepted_move の棋譜も取り込みで指し手として数えられ、
// 旧い名前の move で書かれた同じ棋譜と同じ内訳になる（回帰: 指し手が黙って飛ばされていた）
void test_recorder_accepted_moves_enter_import_path() {
    Game game(8);
    GameRecordRecorder recorder(game, "01ARZ3NDEKTSV4RRFFQ69G5FAV");
    std::size_t played = 0;
    while (game.status() == GameStatus::Playing && played < 12) {
        const std::vector<Position> moves = legal_moves(game.board(), game.current_player());
        if (moves.empty()) break;
        KADOKA_REQUIRE(game.play(moves.front()));
        ++played;
    }
    KADOKA_REQUIRE(played > 0);

    const GameRecord& record = recorder.record();
    std::size_t accepted = 0;
    for (const GameAuxRecord& event : record.aux_events) {
        if (event.event_type == "accepted_move") ++accepted;
    }
    KADOKA_REQUIRE(accepted == played);

    ExperienceImportOptions options;
    options.source = ExperienceSource::Teacher;
    options.repeat_exposure = 1;
    SlimeMemoryStore store(400, 3);
    const ExperienceImportSummary summary = import_game_record(store, record, options);
    KADOKA_REQUIRE(summary.moves == played);
    KADOKA_REQUIRE(summary.inserted + summary.refreshed + summary.unplaced == played);

    // 旧い名前（move）で書かれた同じ棋譜も、同じ内訳で取り込める（読み込みの互換）
    GameRecord legacy = record;
    for (GameAuxRecord& event : legacy.aux_events) {
        if (event.event_type == "accepted_move") event.event_type = "move";
    }
    SlimeMemoryStore legacy_store(400, 3);
    const ExperienceImportSummary legacy_summary = import_game_record(legacy_store, legacy, options);
    KADOKA_REQUIRE(legacy_summary.moves == summary.moves);
    KADOKA_REQUIRE(legacy_summary.inserted == summary.inserted);

    // holdout の再生も、accepted_move を読み進めて最後まで再生する（以前は最初の手で打ち切っていた）。
    // 再生した各局面の ply は、Recorder が書いた BoardState の ply（指した後の手数）と一致する
    const std::vector<BoardStateRecord> states = holdout::replay_game_states(record);
    KADOKA_REQUIRE(states.size() == played + 1);
    for (std::size_t index = 0; index < states.size(); ++index) {
        KADOKA_REQUIRE(states[index].ply == record.board_states[index].ply);
        KADOKA_REQUIRE(states[index].state.cells == record.board_states[index].state.cells);
    }
    KADOKA_REQUIRE(states.back().state.side_to_move == record.board_states.back().state.side_to_move);
}

// ---- #308 メトリクス・inspect・保存 ----

// メトリクスは表の内容と一致し、inspect は状態を変えない
void test_metrics_are_consistent_and_inspect_is_pure() {
    SlimeMemoryStore store(30, 14, 5);
    for (std::uint32_t index = 0; index < 80; ++index) {
        store.insert(payload_for(index), ExperienceSource::Teacher);
    }
    VirtualClock clock;
    const PositionIdentity query = payload_for(0).position;
    (void)lookup_position(store, query, {Move{Player::Black, Position{0, 0}}}, RecallTiming{}, clock);

    const std::string before = store.serialize();
    const SlimeMemoryMetrics metrics = inspect_slime_memory(store);
    KADOKA_REQUIRE(store.serialize() == before);
    KADOKA_REQUIRE(metrics.node_count == 30);
    KADOKA_REQUIRE(metrics.used_mana + metrics.free_mana == 30);
    KADOKA_REQUIRE(metrics.memory_count == store.memory_count());
    std::size_t histogram_total = 0;
    std::size_t path_total = 0;
    for (const auto& [length, count] : metrics.path_length_histogram) {
        histogram_total += count;
        path_total += length * count;
    }
    KADOKA_REQUIRE(histogram_total == metrics.memory_count);
    KADOKA_REQUIRE(path_total == metrics.used_mana);
    KADOKA_REQUIRE(metrics.collisions == store.event_counters().collisions);
    KADOKA_REQUIRE(metrics.forgets == store.event_counters().forgets);
    KADOKA_REQUIRE(metrics.recall_misses + metrics.recall_hits + metrics.recall_timeouts == 1);
}

// ---- #309 有限記憶の回帰（容量・学習量・頻度） ----

// 学習量を増やしても記憶は無制限に増えず、総魔素量を超えない
void test_learning_volume_does_not_create_unlimited_memory() {
    SlimeMemoryStore store(64, 31);
    for (std::uint32_t index = 0; index < 5000; ++index) {
        store.insert(payload_for(index), ExperienceSource::Teacher);
    }
    KADOKA_REQUIRE(store.used_node_count() <= 64);
    KADOKA_REQUIRE(store.memory_count() <= 64);
    KADOKA_REQUIRE(store.check_invariants());
}

// 頻繁な記憶は短いまま、古い稀な記憶は押し出しで長くなる（両方を同じ seed で観測する）
void test_frequent_shallow_and_rare_slows() {
    SlimeMemoryStore store(96, 2024, 8);
    const InsertResult rare = store.insert(payload_for(900), ExperienceSource::Teacher);
    const InsertResult frequent = store.insert(payload_for(901), ExperienceSource::Teacher);
    KADOKA_REQUIRE(rare.status == InsertStatus::Inserted);
    KADOKA_REQUIRE(frequent.status == InsertStatus::Inserted);
    for (std::uint32_t index = 0; index < 120; ++index) {
        store.insert(payload_for(1000 + index), ExperienceSource::Teacher);
        // 頻繁な記憶は繰り返し経験させ、経路を張り直す
        if (index % 3 == 0) {
            store.insert(payload_for(901), ExperienceSource::Teacher);
        }
    }
    const SlimeMemory* frequent_memory = store.find(frequent.id);
    KADOKA_REQUIRE(frequent_memory != nullptr);
    KADOKA_REQUIRE(frequent_memory->path.size() <= kMaxNewPathLength);
    const SlimeMemory* rare_memory = store.find(rare.id);
    if (rare_memory != nullptr) {
        KADOKA_REQUIRE(rare_memory->path.size() >= frequent_memory->path.size());
    }
    KADOKA_REQUIRE(store.check_invariants());
}

// 有限容量の負荷試験: 多数の挿入と忘却の後も、全ての不変条件が保たれる
void test_finite_capacity_stress() {
    SlimeMemoryStore store(48, 555, 6);
    for (std::uint32_t index = 0; index < 4000; ++index) {
        store.insert(payload_for(index % 700), ExperienceSource::Self);
        if (index % 97 == 0) {
            const std::string saved = store.serialize();
            KADOKA_REQUIRE(SlimeMemoryStore::deserialize(saved).serialize() == saved);
        }
    }
    KADOKA_REQUIRE(store.check_invariants());
    KADOKA_REQUIRE(store.used_node_count() <= 48);
}

}  // namespace

int main() {
    try {
        test_capacity_invariant_under_stress();
        test_round_trip_preserves_paths();
        test_restored_store_continues_identically();
        test_corruption_is_rejected();
        test_unknown_source_is_rejected();
        test_new_memories_are_shallow_and_capacity_respected();
        test_same_seed_same_layout();
        test_collisions_are_surfaced();
        test_displacement_lengthens_old_paths_and_preserves_payload();
        test_repeated_displacement_grows_path();
        test_reexperience_keeps_count_and_shortens_path();
        test_no_time_decay_deletion();
        test_forgetting_only_under_collision_pressure();
        test_forget_reclaims_nodes();
        test_longer_path_recalls_slower_and_deadline_cuts_off();
        test_unknown_position_falls_back_to_legal_move();
        test_no_legal_moves_returns_empty();
        test_illegal_remembered_move_is_skipped();
        test_lookup_replays_with_fixed_seed_and_clock();
        test_import_game_and_repeat_exposure_refreshes();
        test_recorder_accepted_moves_enter_import_path();
        test_self_output_reimport_does_not_copy();
        test_pass_semantics();
        test_illegal_move_record_is_rejected();
        test_metrics_are_consistent_and_inspect_is_pure();
        test_learning_volume_does_not_create_unlimited_memory();
        test_frequent_shallow_and_rare_slows();
        test_finite_capacity_stress();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "slime memory tests passed\n";
    return 0;
}
