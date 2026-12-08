#include "kadoka_othello/slime_experience.hpp"

#include <stdexcept>
#include <string>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/rules.hpp"

namespace kadoka::othello::slime {
namespace {

/*
{
  "責務": { "add_experience": "局面と指し手の組を、繰り返し回数だけ記憶表へ入れる" },
  "処理": [
    "最初の挿入で配置結果を数える",
    "2回目以降は同じ組を挿入し、再経験として数える"
  ],
  "引数": {
    "store": "記憶表",
    "payload": "局面と指し手の組",
    "options": "由来と繰り返し回数",
    "summary": "内訳の書き込み先"
  },
  "副作用": { "store": "記憶が増える、または再経験される", "summary": "件数が増える" }
}
*/
void add_experience(
    SlimeMemoryStore& store,
    const MemoryPayload& payload,
    const ExperienceImportOptions& options,
    ExperienceImportSummary& summary) {
    summary.moves++;
    for (std::size_t exposure = 0; exposure < options.repeat_exposure; ++exposure) {
        const InsertResult result = store.insert(payload, options.source);
        switch (result.status) {
            case InsertStatus::Inserted:
                summary.inserted++;
                break;
            case InsertStatus::Refreshed:
                summary.refreshed++;
                break;
            case InsertStatus::NoPlacement:
                summary.unplaced++;
                break;
        }
    }
}

}  // namespace

ExperienceImportSummary import_game_record(
    SlimeMemoryStore& store,
    const GameRecord& record,
    const ExperienceImportOptions& options) {
    if (options.repeat_exposure == 0) {
        throw std::invalid_argument("slime experience: 繰り返し回数は1以上にする");
    }
    if (!validate_game_record(record)) {
        throw std::invalid_argument("slime experience: 棋譜の検証に失敗");
    }
    if (record.board_states.empty()) {
        throw std::invalid_argument("slime experience: 先頭の盤面が無い");
    }

    // 先頭の盤面から、手順どおりに再生する
    const CoreState& first = record.board_states.front().state;
    Board board = board_from_core_state(first);
    Player side = first.side_to_move;
    const RulesetIdentity ruleset = first.rules;

    ExperienceImportSummary summary;
    summary.games = 1;
    for (const GameAuxRecord& event : record.aux_events) {
        // 手順に関係するのは指し手とパスだけ。指し手は Recorder の accepted_move と外部取り込みの move の両方を読む
        const bool is_move = is_move_event_type(event.event_type);
        const bool is_pass = event.event_type == "pass";
        if (!is_move && !is_pass) {
            continue;
        }
        // 行為者が書かれていれば、再生中の手番と一致しなければならない
        const Player actor = event.actor.value_or(side);
        if (actor != side) {
            throw std::invalid_argument("slime experience: 行為者が手番と一致しない");
        }

        if (is_pass) {
            // パスは打てる手が無い時だけ正しい。経験にはしない
            if (rules::has_legal_move(board, side)) {
                throw std::invalid_argument("slime experience: 打てる手があるのにパスされている");
            }
            summary.passes++;
            side = opponent(side);
            continue;
        }

        if (!event.action || event.action->type != GameAuxActionType::Move || !event.action->move) {
            throw std::invalid_argument("slime experience: 指し手の事象に座標が無い");
        }
        const Position position = *event.action->move;
        if (!rules::is_legal_move(board, position, side)) {
            throw std::invalid_argument("slime experience: 非合法手の棋譜");
        }

        // 打つ前の局面と、その時の指し手を経験にする
        MemoryPayload payload;
        payload.position = make_position_identity(board, side, ruleset);
        payload.move = Move{side, position};
        add_experience(store, payload, options, summary);

        rules::apply_move(board, position, side);
        side = opponent(side);
    }
    return summary;
}

ExperienceImportSummary import_game_records(
    SlimeMemoryStore& store,
    const std::vector<GameRecord>& records,
    const ExperienceImportOptions& options) {
    ExperienceImportSummary total;
    for (const GameRecord& record : records) {
        const ExperienceImportSummary part = import_game_record(store, record, options);
        total.games += part.games;
        total.moves += part.moves;
        total.passes += part.passes;
        total.inserted += part.inserted;
        total.refreshed += part.refreshed;
        total.unplaced += part.unplaced;
    }
    return total;
}

}  // namespace kadoka::othello::slime
