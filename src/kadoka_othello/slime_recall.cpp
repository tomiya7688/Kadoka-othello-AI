#include "kadoka_othello/slime_recall.hpp"

#include <algorithm>

#include "kadoka_othello/position_identity.hpp"

namespace kadoka::othello::slime {
namespace {

/*
{
  "責務": { "is_legal_move_in": "指し手が合法手の一覧に含まれるかを調べる" },
  "引数": {
    "legal_moves": "今の局面の合法手",
    "move": "調べる指し手"
  },
  "戻り値": { "bool": "座標が一致する合法手があれば true" }
}
*/
bool is_legal_move_in(const std::vector<Move>& legal_moves, const Move& move) {
    return std::any_of(legal_moves.begin(), legal_moves.end(), [&move](const Move& legal) {
        return legal.player == move.player && legal.position == move.position;
    });
}

}  // namespace

std::uint64_t recall_delay_ticks(const RecallTiming& timing, std::size_t path_length) {
    return timing.base_delay_ticks + static_cast<std::uint64_t>(path_length) * timing.signal_delay_ticks;
}

std::uint64_t VirtualClock::now() const noexcept {
    return now_;
}

void VirtualClock::advance(std::uint64_t ticks) noexcept {
    now_ += ticks;
}

RecallScan scan_recall_candidates(
    const SlimeMemoryStore& store,
    const PositionIdentity& query,
    const std::vector<Move>& legal_moves,
    const RecallTiming& timing) {
    RecallScan scan;
    const std::string query_text = serialize_position_identity(query);

    // 記憶表は識別子順なので、候補も同じ順になる
    for (const auto& [id, memory] : store.memories()) {
        if (serialize_position_identity(memory.payload.position) != query_text) {
            continue;
        }
        // 合法手ガード: 記憶されていても、今の合法手に無い指し手は想起しない
        if (!is_legal_move_in(legal_moves, memory.payload.move)) {
            scan.illegal_skipped++;
            continue;
        }
        RecallCandidate candidate;
        candidate.memory_id = id;
        candidate.move = memory.payload.move;
        candidate.arrival_ticks = recall_delay_ticks(timing, memory.path.size());
        scan.candidates.push_back(candidate);
    }
    return scan;
}

std::optional<Move> choose_weak_fallback(
    const std::vector<Move>& legal_moves,
    SlimeRng& rng) {
    if (legal_moves.empty()) {
        return std::nullopt;
    }
    // 弱いフォールバックは合法手から一様に選ぶ（強さは期待しない）
    const std::size_t index = static_cast<std::size_t>(rng() % legal_moves.size());
    return legal_moves[index];
}

LookupResult lookup_position(
    SlimeMemoryStore& store,
    const PositionIdentity& query,
    const std::vector<Move>& legal_moves,
    const RecallTiming& timing,
    VirtualClock& clock) {
    LookupResult result;
    const RecallScan scan = scan_recall_candidates(store, query, legal_moves, timing);
    result.illegal_skipped = scan.illegal_skipped;

    if (scan.candidates.empty()) {
        // 記憶が無い: 弱いフォールバック
        result.outcome = RecallOutcome::Miss;
        result.move = choose_weak_fallback(legal_moves, store.rng());
        result.fallback_used = result.move.has_value();
        store.record_recall(RecallOutcome::Miss, 0);
        return result;
    }

    // 最初に届く候補（想起時間が最小、同時刻は識別子が小さい方）を選ぶ
    const RecallCandidate* first = &scan.candidates.front();
    for (const RecallCandidate& candidate : scan.candidates) {
        if (candidate.arrival_ticks < first->arrival_ticks) {
            first = &candidate;
        }
    }
    result.memory_id = first->memory_id;
    result.arrival_ticks = first->arrival_ticks;

    if (first->arrival_ticks > timing.thinking_deadline_ticks) {
        // 記憶はあるが期限内に届かない: 思考は期限まで使い、記憶は残す
        clock.advance(timing.thinking_deadline_ticks);
        result.outcome = RecallOutcome::RememberedNotRecalled;
        result.move = choose_weak_fallback(legal_moves, store.rng());
        result.fallback_used = result.move.has_value();
        store.record_recall(RecallOutcome::RememberedNotRecalled, 0);
        return result;
    }

    // 期限内に届いた: 想起時間まで時計を進めて、記憶された手を返す
    clock.advance(first->arrival_ticks);
    result.outcome = RecallOutcome::Hit;
    result.move = first->move;
    store.record_recall(RecallOutcome::Hit, first->arrival_ticks);
    return result;
}

}  // namespace kadoka::othello::slime
