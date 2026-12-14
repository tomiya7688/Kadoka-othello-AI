#include "kadoka_othello/slime_ai.hpp"

#include <stdexcept>
#include <vector>

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {

SlimeTurn slime_play_turn(
    slime::SlimeMemoryStore& store,
    const Board& board,
    Player side,
    RulesetIdentity rules,
    const slime::RecallTiming& timing) {
    // 合法手を集める。パスは呼び出し側で処理するので、ここでは手が必要
    const std::vector<Position> positions = rules::legal_moves(board, side);
    if (positions.empty()) {
        throw std::invalid_argument("SlimeAI requires at least one legal move");
    }
    std::vector<Move> legal_moves;
    legal_moves.reserve(positions.size());
    for (const Position position : positions) {
        legal_moves.push_back(Move{side, position});
    }

    const PositionIdentity identity = make_position_identity(board, side, rules);

    // 思考時間は仮想時計で数える。実時間を読まないので、同じ入力なら同じ結果になる
    slime::VirtualClock clock;
    SlimeTurn turn;
    turn.lookup = slime::lookup_position(store, identity, legal_moves, timing, clock);
    if (!turn.lookup.move.has_value()) {
        // 合法手があれば lookup_position は必ず指し手を返すので、ここは内部の不整合
        throw std::logic_error("slime lookup returned no move for legal positions");
    }
    turn.position = turn.lookup.move->position;

    // 想起した記憶の経路長は、挿入で張り直す前に読んでおく
    if (turn.lookup.memory_id != slime::kNoMemory) {
        const slime::SlimeMemory* recalled = store.find(turn.lookup.memory_id);
        if (recalled != nullptr) {
            turn.recalled_path_length = recalled->path.size();
        }
    }

    // 選んだ手を自己の経験として入れる。同じ局面と手が既にあれば再経験になる
    turn.learned = store.insert(
        slime::MemoryPayload{identity, Move{side, turn.position}},
        slime::ExperienceSource::Self);
    return turn;
}

SlimeAI::SlimeAI(std::size_t node_count, std::uint64_t seed, slime::RecallTiming timing)
    : store_(node_count, seed), timing_(timing) {}

std::string SlimeAI::id() const {
    return "kadoka.slime";
}

AIOutput SlimeAI::think(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("SlimeAI requires board input");
    }
    const SlimeTurn turn = slime_play_turn(
        store_, *input.board, input.side_to_move, input.rules, timing_);
    return AIOutput{turn.position};
}

const slime::SlimeMemoryStore& SlimeAI::store() const noexcept {
    return store_;
}

}  // namespace kadoka::othello
