#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <stdexcept>
#include <iostream>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/slime_curriculum.hpp"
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

/*
{
  "責務": { "make_random_game": "合法手を乱数で選んで1局を作る棋譜のテスト用ヘルパー" },
  "処理": ["初期局面から、打てる手を乱数で選んで進める", "打てない時はパスの事象を入れる"],
  "引数": {
    "board_size": "盤の一辺",
    "seed": "乱数の種",
    "max_moves": "指し手の上限",
    "game_id": "棋譜の識別子"
  },
  "戻り値": { "GameRecord": "通常の棋譜" }
}
*/
GameRecord make_random_game(std::size_t board_size, std::uint64_t seed, std::size_t max_moves, const std::string& game_id) {
    Board board(board_size);
    const std::size_t mid = board_size / 2;
    board.set(Position{mid - 1, mid - 1}, Cell::White);
    board.set(Position{mid, mid}, Cell::White);
    board.set(Position{mid - 1, mid}, Cell::Black);
    board.set(Position{mid, mid - 1}, Cell::Black);
    Player side = Player::Black;

    CoreStateView view;
    view.board = &board;
    view.side_to_move = side;
    GameRecord record;
    record.game_id = game_id;
    // 局面は初期局面と、指し手・pass の後ごとに書く（Recorder と同じ。ply は 0 から連続する）
    const auto append_state = [&](std::size_t at_ply) {
        CoreStateView current;
        current.board = &board;
        current.side_to_move = side;
        BoardStateRecord snapshot;
        snapshot.game_id = game_id;
        snapshot.ply = at_ply;
        snapshot.state = make_core_state(current);
        record.board_states.push_back(snapshot);
    };
    append_state(0);

    std::uint64_t state = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    std::size_t ply = 0;
    while (ply < max_moves) {
        const auto moves = legal_moves(board, side);
        GameAuxRecord event;
        event.game_id = game_id;
        event.event_index = record.aux_events.size();
        event.actor = side;
        if (moves.empty()) {
            if (!has_legal_move(board, opponent(side))) {
                break;
            }
            // 事象の ply は、その pass を行った後の手数（Recorder と同じ）
            ++ply;
            event.ply = ply;
            event.event_type = "pass";
            GameAuxAction action;
            action.type = GameAuxActionType::Pass;
            event.action = action;
            record.aux_events.push_back(event);
            side = opponent(side);
            append_state(ply);
            continue;
        }
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        const Position chosen = moves[static_cast<std::size_t>((state >> 33) % moves.size())];
        // 事象の ply は、その指した後の手数（Recorder と同じ）
        ++ply;
        event.ply = ply;
        event.event_type = "move";
        GameAuxAction action;
        action.type = GameAuxActionType::Move;
        action.move = chosen;
        event.action = action;
        record.aux_events.push_back(event);
        apply_move(board, chosen, side);
        side = opponent(side);
        append_state(ply);
    }
    return record;
}

/*
{
  "責務": { "same_cells": "2つの盤面の全セルが一致するか調べる" },
  "引数": { "a": "盤面", "b": "盤面" },
  "戻り値": { "bool": "寸法と全セルが一致すれば true" }
}
*/
bool same_cells(const Board& a, const Board& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t row = 0; row < a.size(); ++row) {
        for (std::size_t col = 0; col < a.size(); ++col) {
            if (a.at(Position{row, col}) != b.at(Position{row, col})) {
                return false;
            }
        }
    }
    return true;
}

// 対称変換は、盤面と指し手へ同じ写像を当てる。変換後の棋譜の各着手は、元の着手の写像になる
void test_symmetry_group_and_positions() {
    const Position p{1, 2};
    for (SymmetryKind kind : kAllSymmetries) {
        const Position once = transform_position(p, 6, kind);
        KADOKA_REQUIRE(once.row < 6 && once.col < 6);
    }
    KADOKA_REQUIRE(transform_position(p, 6, SymmetryKind::Rot90).row == 2);
    KADOKA_REQUIRE(transform_position(p, 6, SymmetryKind::Rot90).col == 4);
    // 90度を4回回すと元に戻る
    Position q = p;
    for (int i = 0; i < 4; ++i) {
        q = transform_position(q, 6, SymmetryKind::Rot90);
    }
    KADOKA_REQUIRE(q == p);
    // 水平反転は2回で戻る
    KADOKA_REQUIRE(transform_position(transform_position(p, 6, SymmetryKind::FlipHorizontal), 6, SymmetryKind::FlipHorizontal) == p);
    KADOKA_REQUIRE(symmetry_set(1).size() == 1);
    KADOKA_REQUIRE(symmetry_set(2).size() == 2);
    KADOKA_REQUIRE(symmetry_set(4).size() == 4);
    KADOKA_REQUIRE(symmetry_set(8).size() == 8);
    bool rejected = false;
    try {
        (void)symmetry_set(3);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 全ての対称変換で、棋譜は検証に通り、各着手は変換前の着手の写像で、盤面も写像どおりになる
void test_transformed_records_are_legal_and_mapped() {
    for (std::size_t board_size : {6u, 8u}) {
        const GameRecord record = make_random_game(board_size, 7 + board_size, 60, "g-sym");
        const std::vector<ReplayedMove> original = replay_record_moves(record);
        KADOKA_REQUIRE(!original.empty());
        for (SymmetryKind kind : kAllSymmetries) {
            const GameRecord transformed = transform_game_record(record, kind);
            KADOKA_REQUIRE(validate_game_record(transformed));
            const std::vector<ReplayedMove> moved = replay_record_moves(transformed);
            KADOKA_REQUIRE(moved.size() == original.size());
            for (std::size_t i = 0; i < original.size(); ++i) {
                KADOKA_REQUIRE(moved[i].move == transform_position(original[i].move, board_size, kind));
                KADOKA_REQUIRE(moved[i].side == original[i].side);
                // 変換後の盤面は、元の盤面を写したもの
                for (std::size_t row = 0; row < board_size; ++row) {
                    for (std::size_t col = 0; col < board_size; ++col) {
                        const Position to = transform_position(Position{row, col}, board_size, kind);
                        KADOKA_REQUIRE(moved[i].board.at(to) == original[i].board.at(Position{row, col}));
                    }
                }
            }
        }
    }
}

// パスを含む棋譜: 変換後も pass の事象はパスのまま（座標を持たない）、件数と検証は変わらず、全変換で合法に再生できる
void test_pass_records_transform_with_passes_kept() {
    GameRecord record;
    bool found = false;
    for (std::uint64_t seed = 1; seed < 500 && !found; ++seed) {
        record = make_random_game(6, seed, 60, "g-pass");
        found = std::any_of(record.aux_events.begin(), record.aux_events.end(),
                            [](const GameAuxRecord& event) { return event.event_type == "pass"; });
    }
    KADOKA_REQUIRE(found);
    const std::size_t original_moves = replay_record_moves(record).size();
    for (SymmetryKind kind : kAllSymmetries) {
        const GameRecord transformed = transform_game_record(record, kind);
        KADOKA_REQUIRE(validate_game_record(transformed));
        KADOKA_REQUIRE(transformed.aux_events.size() == record.aux_events.size());
        for (std::size_t i = 0; i < record.aux_events.size(); ++i) {
            const GameAuxRecord& before = record.aux_events[i];
            const GameAuxRecord& after = transformed.aux_events[i];
            KADOKA_REQUIRE(after.event_type == before.event_type);
            KADOKA_REQUIRE(after.actor == before.actor);
            if (before.event_type == "pass") {
                KADOKA_REQUIRE(after.action && after.action->type == GameAuxActionType::Pass);
                KADOKA_REQUIRE(!after.action->move);
            }
        }
        KADOKA_REQUIRE(replay_record_moves(transformed).size() == original_moves);
    }
    // 対称変換後の棋譜（パスを含む）は、通常の棋譜と同じ経路で記憶へ投入でき、着手数は倍率ぶん増える
    const std::vector<GameRecord> pool = augment_game_record(record, 8);
    CurriculumRecipe recipe;
    recipe.mode = CurriculumMode::Once;
    const ReplaySchedule schedule = build_replay_schedule(pool, recipe);
    SlimeMemoryStore store(4096, 11);
    const ExperienceImportSummary summary = feed_replay_schedule(store, pool, schedule, ExperienceSource::Teacher);
    KADOKA_REQUIRE(summary.moves == 8 * original_moves);
    std::string reason;
    KADOKA_REQUIRE(store.check_invariants(&reason));
}

// 倍率ごとの件数と、恒等変換は元と同じ棋譜になる
void test_augmentation_counts_and_identity() {
    const GameRecord record = make_random_game(8, 42, 40, "g-aug");
    KADOKA_REQUIRE(augment_game_record(record, 1).size() == 1);
    KADOKA_REQUIRE(augment_game_record(record, 2).size() == 2);
    KADOKA_REQUIRE(augment_game_record(record, 4).size() == 4);
    const auto eight = augment_game_record(record, 8);
    KADOKA_REQUIRE(eight.size() == 8);
    const GameRecord identity = transform_game_record(record, SymmetryKind::Identity);
    KADOKA_REQUIRE(identity.aux_events.size() == record.aux_events.size());
    for (std::size_t i = 0; i < record.aux_events.size(); ++i) {
        KADOKA_REQUIRE(identity.aux_events[i].action->move == record.aux_events[i].action->move);
    }
}

// 同一局面の監査: 同じ棋譜を2回入れると件数が2倍になり、矛盾する局面は0件
void test_same_position_audit_counts() {
    const GameRecord record = make_random_game(6, 5, 30, "g-audit");
    const SamePositionAudit once = audit_same_position_moves({record});
    const SamePositionAudit twice = audit_same_position_moves({record, record});
    KADOKA_REQUIRE(once.move_counts.size() == twice.move_counts.size());
    for (const auto& [position, moves] : once.move_counts) {
        for (const auto& [move, count] : moves) {
            KADOKA_REQUIRE(twice.move_counts.at(position).at(move) == 2 * count);
        }
    }
    KADOKA_REQUIRE(once.conflicting_positions == 0);
    // 対称変換した棋譜は別の局面を作るので、矛盾しない局面が増えても件数の合計は変わらない
    const GameRecord rotated = transform_game_record(record, SymmetryKind::Rot90);
    const SamePositionAudit mixed = audit_same_position_moves({record, rotated});
    std::size_t total = 0;
    for (const auto& [position, moves] : mixed.move_counts) {
        for (const auto& [move, count] : moves) {
            total += count;
        }
    }
    KADOKA_REQUIRE(total == 2 * replay_record_moves(record).size());
}

// 教師選別: 盤の寸法と重大悪手で除外し、残りは通常の棋譜だけになる
void test_teacher_selection_separates_size_and_blunders() {
    std::vector<TeacherCandidate> pool;
    for (std::size_t i = 0; i < 6; ++i) {
        TeacherCandidate candidate;
        candidate.record = make_random_game(i % 2 == 0 ? 6 : 8, 100 + i, 20, "g-" + std::to_string(i));
        candidate.provenance.source = "league";
        candidate.provenance.model = "kadoka";
        candidate.provenance.version = "1";
        candidate.provenance.game_id = candidate.record.game_id;
        candidate.board_size = i % 2 == 0 ? 6 : 8;
        candidate.has_severe_blunder = (i == 4);
        pool.push_back(candidate);
    }
    TeacherSelectOptions options;
    options.board_size = 6;
    const TeacherSelection selection = select_teacher_games(pool, options);
    KADOKA_REQUIRE(selection.rejected_size == 3);
    KADOKA_REQUIRE(selection.rejected_blunder == 1);
    KADOKA_REQUIRE(selection.accepted.size() == 2);
    const std::vector<GameRecord> plain = plain_records(selection);
    KADOKA_REQUIRE(plain.size() == 2);
    KADOKA_REQUIRE(plain[0].game_id == "g-0");
    // 出所（provenance）は選別の後も選別結果の側に残る
    KADOKA_REQUIRE(selection.accepted[0].provenance.source == "league");
    KADOKA_REQUIRE(selection.accepted[0].provenance.game_id == "g-0");
    // 盤を区別しない指定なら、重大悪手の除外だけ効く
    TeacherSelectOptions any;
    const TeacherSelection all = select_teacher_games(pool, any);
    KADOKA_REQUIRE(all.accepted.size() == 5);
    KADOKA_REQUIRE(all.rejected_size == 0);
}

// #141: 10x10 の教師棋譜も 6x6 / 8x8 と分離される（寸法ごとに別々に取り出せる）
void test_teacher_selection_separates_10x10() {
    std::vector<TeacherCandidate> pool;
    for (std::size_t i = 0; i < 3; ++i) {
        TeacherCandidate candidate;
        const std::size_t size = (i == 0) ? 6 : (i == 1 ? 8 : 10);
        candidate.record = make_random_game(size, 300 + i, 30, "t-" + std::to_string(i));
        candidate.provenance.source = "champion";
        candidate.provenance.game_id = candidate.record.game_id;
        candidate.board_size = size;
        pool.push_back(candidate);
    }
    TeacherSelectOptions ten;
    ten.board_size = 10;
    const TeacherSelection only10 = select_teacher_games(pool, ten);
    KADOKA_REQUIRE(only10.accepted.size() == 1);
    KADOKA_REQUIRE(only10.rejected_size == 2);
    KADOKA_REQUIRE(only10.accepted[0].board_size == 10);
    KADOKA_REQUIRE(plain_records(only10)[0].game_id == "t-2");
}

// 反復カリキュラム: 遭遇頻度に応じて反復し、同じ seed なら同じ順序になる
void test_curriculum_schedule_is_reproducible_and_bounded() {
    std::vector<GameRecord> pool;
    pool.push_back(make_random_game(6, 1, 30, "a"));
    pool.push_back(make_random_game(6, 1, 30, "a-copy"));  // 同じ着手が出る: 頻出
    pool.push_back(make_random_game(6, 77, 30, "rare"));

    CurriculumRecipe recipe;
    recipe.mode = CurriculumMode::FrequencyReplay;
    recipe.max_replay = 3;
    recipe.seed = 9;
    const ReplaySchedule first = build_replay_schedule(pool, recipe);
    const ReplaySchedule second = build_replay_schedule(pool, recipe);
    KADOKA_REQUIRE(first.items.size() == second.items.size());
    for (std::size_t i = 0; i < first.items.size(); ++i) {
        KADOKA_REQUIRE(first.items[i].record_index == second.items[i].record_index);
        KADOKA_REQUIRE(first.items[i].round == second.items[i].round);
    }
    // 頻出の棋譜は反復が多く、上限を超えない
    std::size_t frequent_count = 0;
    std::size_t rare_count = 0;
    for (const ReplayItem& item : first.items) {
        KADOKA_REQUIRE(item.round <= recipe.max_replay);
        if (item.record_index < 2) {
            frequent_count++;
        } else {
            rare_count++;
        }
    }
    KADOKA_REQUIRE(frequent_count > rare_count);
    KADOKA_REQUIRE(first.total_records_fed == first.items.size());
    KADOKA_REQUIRE(first.scores.size() == pool.size());

    // Once は各棋譜を1回ずつ、入力の順に投入する（比較の基準）
    CurriculumRecipe once;
    once.mode = CurriculumMode::Once;
    const ReplaySchedule plain = build_replay_schedule(pool, once);
    KADOKA_REQUIRE(plain.items.size() == pool.size());
    for (std::size_t i = 0; i < pool.size(); ++i) {
        KADOKA_REQUIRE(plain.items[i].record_index == i);
        KADOKA_REQUIRE(!plain.items[i].final_phase);
    }
}

// 最終フェーズ: 頻出を仕上げ直す方式と、頻度の低い棋譜を少量残す方式が動く
void test_final_polish_phases() {
    std::vector<GameRecord> pool;
    pool.push_back(make_random_game(6, 1, 30, "a"));
    pool.push_back(make_random_game(6, 1, 30, "a-copy"));
    pool.push_back(make_random_game(6, 33, 30, "b"));
    pool.push_back(make_random_game(6, 34, 30, "c"));

    CurriculumRecipe polish;
    polish.mode = CurriculumMode::FrequencyWithFinalPolish;
    polish.final_polish_threshold = 1.5;
    const ReplaySchedule polished = build_replay_schedule(pool, polish);
    bool has_final = false;
    for (const ReplayItem& item : polished.items) {
        if (item.final_phase) {
            has_final = true;
            KADOKA_REQUIRE(polished.scores[item.record_index] >= polish.final_polish_threshold);
        }
    }
    KADOKA_REQUIRE(has_final);

    CurriculumRecipe rare = polish;
    rare.mode = CurriculumMode::RareMixed;
    const ReplaySchedule mixed = build_replay_schedule(pool, rare);
    for (const ReplayItem& item : mixed.items) {
        if (item.final_phase) {
            KADOKA_REQUIRE(mixed.scores[item.record_index] < rare.final_polish_threshold);
        }
    }
}

// 投入: 反復は同じ記憶の再経験になり、記憶表の不変条件が保たれる
void test_feed_replays_into_store_and_refreshes() {
    std::vector<GameRecord> pool;
    pool.push_back(make_random_game(8, 3, 20, "a"));
    CurriculumRecipe recipe;
    recipe.mode = CurriculumMode::Once;
    ReplaySchedule schedule = build_replay_schedule(pool, recipe);
    // 同じ棋譜を2回投入する
    schedule.items.push_back(schedule.items.front());

    SlimeMemoryStore store(512, 11);
    const ExperienceImportSummary summary = feed_replay_schedule(store, pool, schedule, ExperienceSource::Teacher);
    KADOKA_REQUIRE(summary.moves == 2 * replay_record_moves(pool[0]).size());
    KADOKA_REQUIRE(summary.refreshed > 0);
    std::string reason;
    KADOKA_REQUIRE(store.check_invariants(&reason));

    ReplaySchedule bad = schedule;
    bad.items.push_back(ReplayItem{5, false, 1});
    bool rejected = false;
    try {
        (void)feed_replay_schedule(store, pool, bad, ExperienceSource::Teacher);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// 混合: 教師のみは教師率 1、自己出力を混ぜると率が下がり、仕上げは教師で終わる
void test_mix_schedule_shares_and_final_refresh() {
    MixRecipe teacher_only;
    teacher_only.generations = 3;
    teacher_only.teacher_per_generation = 4;
    const auto only = build_mix_schedule(5, 0, teacher_only);
    KADOKA_REQUIRE(only.size() == 12);
    KADOKA_REQUIRE(mix_teacher_share(only) == 1.0);

    MixRecipe mixed = teacher_only;
    mixed.self_per_generation = 4;
    const auto half = build_mix_schedule(5, 5, mixed);
    KADOKA_REQUIRE(mix_teacher_share(half) > 0.45 && mix_teacher_share(half) < 0.55);
    KADOKA_REQUIRE(build_mix_schedule(5, 5, mixed).size() == half.size());
    for (std::size_t i = 0; i < half.size(); ++i) {
        const MixItem again = build_mix_schedule(5, 5, mixed)[i];
        KADOKA_REQUIRE(again.from_self == half[i].from_self && again.record_index == half[i].record_index);
    }

    MixRecipe refresh = mixed;
    refresh.final_teacher_refresh = true;
    const auto refreshed = build_mix_schedule(5, 5, refresh);
    KADOKA_REQUIRE(refreshed.size() == half.size() + refresh.teacher_per_generation);
    KADOKA_REQUIRE(!refreshed.back().from_self);
    KADOKA_REQUIRE(refreshed.back().generation == refresh.generations);

    bool rejected = false;
    try {
        (void)build_mix_schedule(0, 0, teacher_only);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// #145: 同一局面に2つの着手の記憶がある時、想起は「最初に届く（想起時間が最短の）候補」になる。
// 教師の着手を繰り返し経験させた場合と1回だけの場合で、教師の着手が先に届く割合を測る（結果は出力する）
void test_first_arrival_prefers_shortest_path() {
    Board board(8);
    board.set(Position{3, 3}, Cell::White);
    board.set(Position{4, 4}, Cell::White);
    board.set(Position{3, 4}, Cell::Black);
    board.set(Position{4, 3}, Cell::Black);
    const auto moves = legal_moves(board, Player::Black);
    KADOKA_REQUIRE(moves.size() >= 2);
    const Position teacher_move = moves[0];
    const Position self_move = moves[1];
    const PositionIdentity position = make_position_identity(board, Player::Black, RulesetIdentity{});
    const std::vector<Move> legal{Move{Player::Black, teacher_move}, Move{Player::Black, self_move}};
    const MemoryPayload teacher_payload{position, Move{Player::Black, teacher_move}};
    const MemoryPayload self_payload{position, Move{Player::Black, self_move}};

    std::size_t teacher_first_once = 0;
    std::size_t teacher_first_repeated = 0;
    constexpr std::size_t kTrials = 200;
    for (std::uint64_t seed = 1; seed <= kTrials; ++seed) {
        for (int repeat_count : {1, 3}) {
            SlimeMemoryStore store(256, seed);
            store.insert(self_payload, ExperienceSource::Self);
            for (int k = 0; k < repeat_count; ++k) {
                store.insert(teacher_payload, ExperienceSource::Teacher);
            }
            // 想起時間が最短の候補を、走査の結果から独立に求めて照合する
            const RecallScan scan = scan_recall_candidates(store, position, legal, RecallTiming{});
            KADOKA_REQUIRE(!scan.candidates.empty());
            std::uint64_t best = scan.candidates.front().arrival_ticks;
            for (const RecallCandidate& candidate : scan.candidates) {
                best = std::min(best, candidate.arrival_ticks);
            }
            VirtualClock clock;
            const LookupResult result = lookup_position(store, position, legal, RecallTiming{}, clock);
            KADOKA_REQUIRE(result.arrival_ticks == best);
            KADOKA_REQUIRE(result.move.has_value());
            if (result.move->position == teacher_move) {
                (repeat_count == 1 ? teacher_first_once : teacher_first_repeated)++;
            }
        }
    }
    std::cout << "first-arrival teacher rate once=" << teacher_first_once
              << " repeated(3)=" << teacher_first_repeated << " of " << kTrials << "\n";
}

// #145: 同一の位置・指し手の記憶を2回入れても、記憶は1件のまま（再経験）
void test_same_move_is_refreshed_not_duplicated() {
    Board board(8);
    const PositionIdentity position = make_position_identity(board, Player::Black, RulesetIdentity{});
    SlimeMemoryStore store(64, 4);
    MemoryPayload payload{position, Move{Player::Black, Position{2, 3}}};
    store.insert(payload, ExperienceSource::Teacher);
    store.insert(payload, ExperienceSource::Teacher);
    KADOKA_REQUIRE(store.memory_count() == 1);
}

}  // namespace

int main() {
    try {
        test_symmetry_group_and_positions();
        test_transformed_records_are_legal_and_mapped();
        test_pass_records_transform_with_passes_kept();
        test_augmentation_counts_and_identity();
        test_same_position_audit_counts();
        test_teacher_selection_separates_size_and_blunders();
        test_teacher_selection_separates_10x10();
        test_curriculum_schedule_is_reproducible_and_bounded();
        test_final_polish_phases();
        test_feed_replays_into_store_and_refreshes();
        test_mix_schedule_shares_and_final_refresh();
        test_first_arrival_prefers_shortest_path();
        test_same_move_is_refreshed_not_duplicated();
    } catch (const std::exception& error) {
        std::cerr << "slime_curriculum_tests failed: " << error.what() << "\n";
        return 1;
    }
    std::cout << "slime_curriculum_tests passed\n";
    return 0;
}
