#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/presentation.hpp"
#include "kadoka_othello/turn_state.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::presentation;

namespace {

// 操作の主体。人間の入力と AI の決定は、同じ演出の経路へ入る（#135）
enum class Controller { Human, Ai };

// 受け取った演出イベントを順番どおりに記録する送り先
class RecordingSink final : public PresentationSink {
public:
    void on_event(const PresentationEventRecord& event) override { events.push_back(event); }
    std::vector<PresentationEventRecord> events;
};

// 1 試合の記録。盤面の推移と、演出・状態機械・AI 呼び出しの計数を持つ（#135）
struct MatchRecord {
    std::vector<std::string> board_trace;
    std::vector<Position> moves;
    std::vector<std::size_t> move_plies;
    std::vector<PresentationEventRecord> events;
    std::size_t passes{0};
    std::size_t ai_thinks{0};
    std::size_t illegal_probes{0};
    std::size_t max_flips{0};
    std::size_t rejected_inputs{0};
    bool finished{false};
};

/*
{
  "責務": { "board_text": "盤面のセルを1文字ずつ並べた文字列にする（盤面の一致を比べるため）" },
  "引数": { "board": "盤面" },
  "戻り値": { "string": "行優先のセル列（. ・ B ・ W）" },
  "副作用": "なし"
}
*/
std::string board_text(const Board& board) {
    std::string text;
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Cell cell = board.at({row, col});
            text.push_back(cell == Cell::Empty ? '.' : (cell == Cell::Black ? 'B' : 'W'));
        }
    }
    return text;
}

/*
{
  "責務": { "pick_move": "合法手の中から決まった規則で1手を選ぶ（人間の入力とAIの決定の両方に使う）" },
  "処理": ["手数と salt から添字を決め、合法手の一覧から選ぶ。同じ入力なら必ず同じ手になる"],
  "引数": {
    "game": "局面（合法手がある前提）",
    "salt": "対局ごとに変える定数"
  },
  "戻り値": { "Position": "選んだ合法手" },
  "副作用": "なし",
  "補足": "乱数を使わず、テストを決定的にする（#135・flaky にしない）"
}
*/
Position pick_move(const Game& game, std::size_t salt) {
    const std::vector<Position> legal = game.legal_moves();
    return legal[(game.ply() * 7 + salt * 3) % legal.size()];
}

/*
{
  "責務": { "find_illegal_square": "現在の手番で打てない（合法でない）マスを1つ探す。人間の誤入力の再現に使う" },
  "引数": { "game": "局面" },
  "戻り値": { "optional<Position>": "見つかった不正なマス。無ければ空" },
  "副作用": "なし"
}
*/
std::optional<Position> find_illegal_square(const Game& game) {
    const std::vector<Position> legal = game.legal_moves();
    const std::size_t size = game.board().size();
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const Position candidate{row, col};
            if (std::find(legal.begin(), legal.end(), candidate) == legal.end()) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

/*
{
  "責務": { "advance_until": "状態機械を指定の段階まで進める。進めなければ失敗として止める" },
  "処理": ["advance を繰り返し、目的の段階になったら止める。進めなくなったら要求を失敗させる"],
  "引数": {
    "machine": "状態機械",
    "target": "目的の段階"
  },
  "副作用": "状態機械の段階を進める"
}
*/
void advance_until(TurnStateMachine& machine, TurnState target) {
    while (machine.state() != target) {
        KADOKA_REQUIRE(machine.advance());
    }
}

/*
{
  "責務": { "run_match": "1 試合を、人間・AI の種類と演出の ON/OFF で最後まで進め、記録を返す（#135 の E2E）" },
  "処理": [
    "手番ごとに、AI は Idle の時だけ思考する（演出中・終局後は呼ばない）",
    "人間の入力は、不正なマスを先に送って拒否されることを確かめてから、正しい手を送る",
    "パスは演出を通さず、Core の pass だけで進める",
    "着手は decide・状態機械の段階・apply の順に進め、演出中の再入力と二重適用を拒否されることを確かめる",
    "終局は GameFinished で止まることを確かめる"
  ],
  "引数": {
    "black": "黒の操作の主体",
    "white": "白の操作の主体",
    "obake_on": "おばけモードを ON にするか",
    "salt": "手の選び方を変える定数"
  },
  "戻り値": { "MatchRecord": "試合の記録" },
  "例外": "前提が崩れた時は KADOKA_REQUIRE が runtime_error を投げる",
  "副作用": "テスト内で作った Game・状態機械・送り先だけを使う"
}
*/
MatchRecord run_match(Controller black, Controller white, bool obake_on, std::size_t salt) {
    PresentationSettings settings;
    settings.obake_mode = obake_on;
    const SettingsCharacterResolver resolver{settings};
    RecordingSink sink;
    PresentationDispatcher dispatcher(resolver, &sink);

    Game game(8);
    TurnStateMachine machine;
    MatchRecord record;
    record.board_trace.push_back(board_text(game.board()));

    while (game.status() == GameStatus::Playing) {
        const Player side = game.current_player();
        const Controller who = side == Player::Black ? black : white;

        // AI の思考は、前の手が終わって Idle になってから始める（#135: AI 思考開始タイミング）
        KADOKA_REQUIRE(machine.accepts_input());
        if (who == Controller::Ai) {
            ++record.ai_thinks;
        }

        if (game.can_pass()) {
            // パスは着手の演出を通さない。盤面は Core の pass だけで変わる
            KADOKA_REQUIRE(machine.begin_move(true, true));
            KADOKA_REQUIRE(machine.state() == TurnState::ApplyingBoard);
            KADOKA_REQUIRE(machine.request_apply());
            KADOKA_REQUIRE(game.pass());
            ++record.passes;
            KADOKA_REQUIRE(machine.finish_turn(false) == false);
            advance_until(machine, TurnState::TurnComplete);
            KADOKA_REQUIRE(machine.finish_turn(game.status() == GameStatus::Finished));
            record.board_trace.push_back(board_text(game.board()));
            continue;
        }

        // 人間は、打てないマスを先に送っても演出が始まらないことを確かめる
        if (who == Controller::Human) {
            const std::optional<Position> illegal = find_illegal_square(game);
            KADOKA_REQUIRE(illegal.has_value());
            KADOKA_REQUIRE(!dispatcher.decide(game, *illegal).has_value());
            KADOKA_REQUIRE(machine.accepts_input());
            ++record.illegal_probes;
        }

        const Position chosen = pick_move(game, salt);
        const bool has_character = resolver.resolve(side).has_value();
        const std::size_t ply_before = game.ply();
        const std::size_t before_count = game.board().count(side == Player::Black ? Cell::Black : Cell::White);

        const std::optional<MoveDecision> decision = dispatcher.decide(game, chosen);
        KADOKA_REQUIRE(decision.has_value());
        KADOKA_REQUIRE(machine.begin_move(has_character, false));

        // 演出の途中で別の着手が来ても受け付けない（二重着手の検出）
        KADOKA_REQUIRE(!machine.accepts_input());
        KADOKA_REQUIRE(!machine.begin_move(has_character, false));
        KADOKA_REQUIRE(machine.rejected_inputs() >= 1);

        advance_until(machine, TurnState::ApplyingBoard);
        KADOKA_REQUIRE(machine.request_apply());
        KADOKA_REQUIRE(!machine.request_apply());
        KADOKA_REQUIRE(dispatcher.apply(game, *decision));
        // 同じ決定の二重適用は、盤面が変わっているので拒否される
        KADOKA_REQUIRE(!dispatcher.apply(game, *decision));

        advance_until(machine, TurnState::TurnComplete);
        const bool finished = game.status() == GameStatus::Finished;
        KADOKA_REQUIRE(machine.finish_turn(finished));

        record.moves.push_back(chosen);
        record.move_plies.push_back(ply_before);
        const std::size_t after_count = game.board().count(side == Player::Black ? Cell::Black : Cell::White);
        // 反転数は、置いた石を除いて自分の石が増えた分
        record.max_flips = std::max(record.max_flips, after_count - before_count - 1);
        record.board_trace.push_back(board_text(game.board()));
    }

    record.finished = game.status() == GameStatus::Finished;
    KADOKA_REQUIRE(record.finished);
    // 最終手のあとは GameFinished で止まり、次の手番を始めない
    KADOKA_REQUIRE(!machine.accepts_input());
    KADOKA_REQUIRE(machine.state() == TurnState::GameFinished);
    record.rejected_inputs = machine.rejected_inputs();
    record.events = sink.events;
    return record;
}

/*
{
  "責務": { "test_e2e_matrix_keeps_core_result_and_event_order": "人間・AI の組み合わせ、黒白、パス、最終手、複数反転を含む試合で、ON と OFF の Core 結果が一致し、演出の順序が正しいことを確かめる（#135）" },
  "処理": [
    "4 通りの操作の組み合わせ（人間対人間・人間対AI・AI対人間・AI対AI）と、salt を変えた試合を通す",
    "同じ組み合わせで ON と OFF を比べ、盤面の推移と手の列が一致することを確かめる",
    "ON では着手ごとに MoveDecided → BoardApplied の順、OFF では演出のイベントが 0 件",
    "全体として、パス・最終手・複数反転を含む試合が少なくとも1つあることを確かめる"
  ],
  "副作用": "なし（テスト内で閉じる）"
}
*/
void test_e2e_matrix_keeps_core_result_and_event_order() {
    const std::vector<std::pair<Controller, Controller>> pairings{
        {Controller::Human, Controller::Human},
        {Controller::Human, Controller::Ai},
        {Controller::Ai, Controller::Human},
        {Controller::Ai, Controller::Ai},
    };

    bool saw_pass = false;
    bool saw_multi_flip = false;
    std::size_t matches = 0;
    for (const auto& [black, white] : pairings) {
        for (std::size_t salt = 0; salt < 8; ++salt) {
            const MatchRecord on = run_match(black, white, true, salt);
            const MatchRecord off = run_match(black, white, false, salt);
            ++matches;

            // Core の結果は、おばけモードの ON/OFF で一致する（盤面の推移・手の列・終局）
            KADOKA_REQUIRE(on.board_trace == off.board_trace);
            KADOKA_REQUIRE(on.moves.size() == off.moves.size());
            KADOKA_REQUIRE(on.passes == off.passes);
            KADOKA_REQUIRE(on.finished && off.finished);

            // OFF は演出のイベントを1件も送らない（既存の経路）
            KADOKA_REQUIRE(off.events.empty());

            // ON は着手ごとに、決定 → 反映の順で、同じ手数・同じ手を送る
            KADOKA_REQUIRE(on.events.size() == on.moves.size() * 2);
            for (std::size_t i = 0; i < on.moves.size(); ++i) {
                const PresentationEventRecord& decided = on.events[i * 2];
                const PresentationEventRecord& applied = on.events[i * 2 + 1];
                KADOKA_REQUIRE(decided.type == PresentationEventType::MoveDecided);
                KADOKA_REQUIRE(applied.type == PresentationEventType::BoardApplied);
                KADOKA_REQUIRE(decided.decision.ply == on.move_plies[i]);
                KADOKA_REQUIRE(applied.decision.ply == on.move_plies[i]);
                KADOKA_REQUIRE(decided.decision.move.position == on.moves[i]);
                // 黒は kadoka、白は maru で演出する（#127 の割り当て）
                const bool black_turn = decided.decision.move.player == Player::Black;
                KADOKA_REQUIRE(decided.decision.actor_character ==
                    std::optional<CharacterId>(black_turn ? "kadoka" : "maru"));
            }

            // 人間の誤入力は、どの試合でも演出を始めずに拒否される
            KADOKA_REQUIRE((black == Controller::Human || white == Controller::Human) ? on.illegal_probes > 0 : on.illegal_probes == 0);
            KADOKA_REQUIRE(on.ai_thinks > 0 || (black == Controller::Human && white == Controller::Human));

            saw_pass = saw_pass || on.passes > 0;
            saw_multi_flip = saw_multi_flip || on.max_flips >= 2;
        }
    }
    KADOKA_REQUIRE(matches == 32);
    KADOKA_REQUIRE(saw_pass);
    KADOKA_REQUIRE(saw_multi_flip);
}

/*
{
  "責務": { "test_pass_and_final_move_are_deterministic": "同じ入力の試合は、何度回しても同じ盤面の推移と演出のイベントになる（flaky にしないための確認・#135）" },
  "処理": ["同じ組み合わせと salt で2回ずつ試合を回し、盤面の推移・イベント・計数が一致することを確かめる"],
  "副作用": "なし"
}
*/
void test_same_inputs_replay_the_same_match() {
    const MatchRecord first = run_match(Controller::Ai, Controller::Human, true, 3);
    const MatchRecord second = run_match(Controller::Ai, Controller::Human, true, 3);
    KADOKA_REQUIRE(first.board_trace == second.board_trace);
    KADOKA_REQUIRE(first.moves == second.moves);
    KADOKA_REQUIRE(first.events.size() == second.events.size());
    KADOKA_REQUIRE(first.ai_thinks == second.ai_thinks);
    KADOKA_REQUIRE(first.illegal_probes == second.illegal_probes);
}

}  // namespace

int main() {
    test_e2e_matrix_keeps_core_result_and_event_order();
    test_same_inputs_replay_the_same_match();
    return 0;
}
