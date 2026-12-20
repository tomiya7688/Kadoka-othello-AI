#include <cstddef>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/game_record.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

bool has_board_state_at_ply(const GameRecord& record, std::size_t ply) {
    for (const auto& state : record.board_states) {
        if (state.ply == ply && state.game_id == record.game_id) return true;
    }
    return false;
}

void test_ulid_shape() {
    const std::string id = generate_game_ulid();
    KADOKA_REQUIRE(id.size() == 26);
    const std::string alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    for (const char ch : id) {
        KADOKA_REQUIRE(alphabet.find(ch) != std::string::npos);
    }
    KADOKA_REQUIRE(alphabet.find(id.front()) < 8);
}

void test_record_events_and_round_trip() {
    Game game(4);
    const std::string game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    GameRecordRecorder recorder(game, game_id);

    KADOKA_REQUIRE(recorder.record().board_states.size() == 1);
    KADOKA_REQUIRE(recorder.record().board_states.front().ply == 0);

    const std::string initial_cells =
        board_state_record_to_json(recorder.record().board_states.front());

    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(game.ply() == 0);
    KADOKA_REQUIRE(recorder.record().board_states.size() == 1);
    // 1回の違法な着手は1件の記録だけにする（#151）
    KADOKA_REQUIRE(recorder.record().aux_events.size() == 1);
    KADOKA_REQUIRE(recorder.record().aux_events[0].event_type == "illegal_move");
    KADOKA_REQUIRE(recorder.record().aux_events[0].ply == 0);
    KADOKA_REQUIRE(recorder.record().aux_events[0].event_index == 0);

    const std::vector<Position> sequence{
        {0, 1}, {0, 0}, {1, 0}, {0, 2},
        {0, 3}, {2, 0}, {3, 0}, {2, 3},
    };
    for (const Position move : sequence) {
        KADOKA_REQUIRE(game.play(move));
    }

    KADOKA_REQUIRE(game.status() == GameStatus::Playing);
    KADOKA_REQUIRE(game.can_pass());
    const std::size_t before_pass_ply = game.ply();
    const CoreState before_pass = recorder.record().board_states.back().state;
    const Player before_pass_player = game.current_player();

    KADOKA_REQUIRE(game.pass());
    KADOKA_REQUIRE(game.ply() == before_pass_ply + 1);
    KADOKA_REQUIRE(game.current_player() == opponent(before_pass_player));
    KADOKA_REQUIRE(recorder.record().board_states.back().ply == game.ply());
    KADOKA_REQUIRE(recorder.record().board_states.back().state.cells == before_pass.cells);
    KADOKA_REQUIRE(recorder.record().board_states.back().state.side_to_move == game.current_player());

    while (game.status() == GameStatus::Playing) {
        if (game.can_pass()) {
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        const auto legal = game.legal_moves();
        KADOKA_REQUIRE(!legal.empty());
        KADOKA_REQUIRE(game.play(legal.front()));
    }

    const GameRecord& record = recorder.record();
    KADOKA_REQUIRE(!record.aux_events.empty());
    KADOKA_REQUIRE(record.aux_events.back().event_type == "terminal");
    KADOKA_REQUIRE(record.aux_events.back().terminal.has_value());
    KADOKA_REQUIRE(record.aux_events.back().terminal->black_discs +
           record.aux_events.back().terminal->white_discs == 16);

    for (std::size_t i = 0; i < record.aux_events.size(); ++i) {
        KADOKA_REQUIRE(record.aux_events[i].event_index == i);
        KADOKA_REQUIRE(record.aux_events[i].game_id == game_id);
        KADOKA_REQUIRE(has_board_state_at_ply(record, record.aux_events[i].ply));
    }

    std::ostringstream board_jsonl;
    std::ostringstream aux_jsonl;
    write_game_record_jsonl(record, board_jsonl, aux_jsonl);

    std::istringstream board_input(board_jsonl.str());
    std::istringstream aux_input(aux_jsonl.str());
    const GameRecord parsed = read_game_record_jsonl(board_input, aux_input);
    KADOKA_REQUIRE(parsed.game_id == game_id);
    KADOKA_REQUIRE(parsed.board_states.size() == record.board_states.size());
    KADOKA_REQUIRE(parsed.aux_events.size() == record.aux_events.size());
    KADOKA_REQUIRE(parsed.board_states.front().ply == 0);
    KADOKA_REQUIRE(parsed.aux_events.front().event_type == "illegal_move");
    KADOKA_REQUIRE(parsed.aux_events.back().terminal.has_value());

    std::string future_board = initial_cells;
    future_board.insert(future_board.size() - 1, ",\"future_optional\":{\"x\":1}");
    const BoardStateRecord future_parsed = parse_board_state_record_json(future_board);
    KADOKA_REQUIRE(future_parsed.game_id == game_id);

    std::string future_aux = game_aux_record_to_json(record.aux_events.front());
    future_aux.insert(future_aux.size() - 1, ",\"future_optional\":true");
    const GameAuxRecord future_aux_parsed = parse_game_aux_record_json(future_aux);
    KADOKA_REQUIRE(future_aux_parsed.event_type == "illegal_move");
}

void test_board_sizes() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        Game game(size);
        GameRecordRecorder recorder(game);
        const auto& state = recorder.record().board_states.front();
        KADOKA_REQUIRE(state.state.board_size == size);
        KADOKA_REQUIRE(state.state.cells.size() == size * size);

        const std::string json = board_state_record_to_json(state);
        const BoardStateRecord parsed = parse_board_state_record_json(json);
        KADOKA_REQUIRE(parsed.state.board_size == size);
        KADOKA_REQUIRE(parsed.state.cells == state.state.cells);
    }
}

/*
{
  "責務": { "make_finished_record": "標準の8x8対局を最後まで進め、検査に使う Game Record を作る" },
  "処理": ["合法手の先頭を選び、pass が可能なら pass しながら終局まで進める"],
  "戻り値": { "GameRecord": "終局まで記録した Game Record" },
  "副作用": "なし"
}
*/
GameRecord make_finished_record() {
    Game game(8);
    GameRecordRecorder recorder(game, "01ARZ3NDEKTSV4RRFFQ69G5FAV");
    static_cast<void>(game.play({0, 0}));
    while (game.status() == GameStatus::Playing) {
        if (game.can_pass()) {
            KADOKA_REQUIRE(game.pass());
            continue;
        }
        const auto legal = game.legal_moves();
        KADOKA_REQUIRE(!legal.empty());
        KADOKA_REQUIRE(game.play(legal.front()));
    }
    return recorder.record();
}

/*
{
  "責務": { "reindex_aux_events": "GameAux の event_index を並びの順に 0 から振り直す" },
  "引数": { "record": "振り直す Game Record（書き換え）" },
  "副作用": "record.aux_events の event_index を書き換える"
}
*/
void reindex_aux_events(GameRecord& record) {
    for (std::size_t index = 0; index < record.aux_events.size(); ++index) {
        record.aux_events[index].event_index = index;
    }
}

/*
{
  "責務": { "reads_as_invalid": "検査しない JSONL 直列化で書いた記録を読み、拒否されるかを返す（#149）" },
  "処理": [
    "BoardState と GameAux を検査なしの1行ずつの JSON に直す",
    "read_game_record_jsonl で読み、invalid_argument なら拒否とする"
  ],
  "引数": { "record": "書き出す Game Record（不正な内容を含んでよい）" },
  "戻り値": { "bool": "読み込みが invalid_argument で拒否されたら真" },
  "副作用": "なし"
}
*/
bool reads_as_invalid(const GameRecord& record) {
    std::ostringstream board_jsonl;
    std::ostringstream aux_jsonl;
    for (const auto& state : record.board_states) {
        board_jsonl << board_state_record_to_json(state) << '\n';
    }
    for (const auto& event : record.aux_events) {
        aux_jsonl << game_aux_record_to_json(event) << '\n';
    }
    std::istringstream board_input(board_jsonl.str());
    std::istringstream aux_input(aux_jsonl.str());
    try {
        static_cast<void>(read_game_record_jsonl(board_input, aux_input));
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 壊れた対局履歴（JSON として読めるが時系列が不正）を読み込みで拒否することを確認する（#149）
void test_corrupt_game_records_are_rejected_on_read() {
    const GameRecord valid = make_finished_record();
    KADOKA_REQUIRE(validate_game_record(valid));
    KADOKA_REQUIRE(!reads_as_invalid(valid));

    // initial BoardState（ply=0）が無い
    {
        GameRecord record = valid;
        record.board_states.erase(record.board_states.begin());
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // BoardState の ply が重複する
    {
        GameRecord record = valid;
        record.board_states[2].ply = record.board_states[1].ply;
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // BoardState の並びが逆順
    {
        GameRecord record = valid;
        std::swap(record.board_states[1], record.board_states[2]);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // BoardState の ply が飛ぶ（途中の局面が無い）
    {
        GameRecord record = valid;
        record.board_states.erase(record.board_states.begin() + 2);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // 1つの局面の board_size が途中で変わる
    {
        GameRecord record = valid;
        record.board_states[1].state.board_size = 6;
        record.board_states[1].state.cells.resize(36);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // event_index が重複する
    {
        GameRecord record = valid;
        record.aux_events[1].event_index = record.aux_events[0].event_index;
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // terminal が2件ある
    {
        GameRecord record = valid;
        record.aux_events.push_back(record.aux_events.back());
        reindex_aux_events(record);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // terminal の後に指し手が続く
    {
        GameRecord record = valid;
        GameAuxRecord action = record.aux_events[1];
        record.aux_events.push_back(action);
        reindex_aux_events(record);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // terminal の ply が最終局面と一致しない
    {
        GameRecord record = valid;
        record.aux_events.back().ply = record.aux_events.back().ply - 1;
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // 指し手の ply が現在の ply の次になっていない
    {
        GameRecord record = valid;
        record.aux_events[1].ply = record.aux_events[1].ply + 1;
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // 違法手の ply が現在の ply と一致しない
    {
        GameRecord record = valid;
        GameAuxRecord illegal = record.aux_events.front();
        illegal.event_type = "illegal_move";
        illegal.ply = 1;
        record.aux_events.insert(record.aux_events.begin() + 1, illegal);
        reindex_aux_events(record);
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
    // 未知の理由コードは拒否する
    {
        GameRecord record = valid;
        record.aux_events.front().result->reason = "unknown_reason";
        KADOKA_REQUIRE(reads_as_invalid(record));
    }
}

// 有効な v1 の記録は、違法手を含んでも読み込みと検査を通ることを確認する（#149・#151）
void test_valid_game_record_with_illegal_attempt_is_accepted() {
    Game game(8);
    GameRecordRecorder recorder(game, "01ARZ3NDEKTSV4RRFFQ69G5FAV");
    KADOKA_REQUIRE(!game.play({0, 0}));
    KADOKA_REQUIRE(game.play({2, 3}));
    KADOKA_REQUIRE(validate_game_record(recorder.record()));
    KADOKA_REQUIRE(!reads_as_invalid(recorder.record()));
}

}  // namespace

// Game Record の不変条件検査（#149）
// ミゼールの BoardState を Game Record v1 として書き出せないことを確認する（#442）
void test_misere_board_state_is_rejected_in_v1() {
    Board board(6);
    CoreStateView view;
    view.board = &board;
    view.side_to_move = Player::Black;
    view.rules.variant = GameVariant::Misere;

    BoardStateRecord record;
    record.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    record.ply = 0;
    record.state = make_core_state(view);

    bool rejected = false;
    try {
        (void)board_state_record_to_json(record);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);

    // 標準規則の BoardState は従来どおり書き出せる
    record.state.rules = RulesetIdentity{};
    KADOKA_REQUIRE(board_state_record_to_json(record).find("kadoka.board_state") != std::string::npos);
}

// v2 の BoardState は規則の識別子を保ったまま往復できることを確認する（#448）
void test_board_state_v2_round_trip_keeps_rules() {
    Board board(6);
    CoreStateView view;
    view.board = &board;
    view.side_to_move = Player::White;
    view.rules.variant = GameVariant::Misere;

    BoardStateRecord record;
    record.game_id = "01ARZ3NDEKTSV4RRFFQ69G5FAV";
    record.ply = 3;
    record.state = make_core_state(view);

    const std::string json = board_state_record_v2_to_json(record);
    KADOKA_REQUIRE(json.find("\"version\":2") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"rules\":{\"variant\":\"misere\",\"rules_version\":1}") != std::string::npos);

    const BoardStateRecord parsed = parse_board_state_record_json(json);
    KADOKA_REQUIRE(parsed.game_id == record.game_id);
    KADOKA_REQUIRE(parsed.ply == 3);
    KADOKA_REQUIRE(parsed.state.rules.variant == GameVariant::Misere);
    KADOKA_REQUIRE(parsed.state.cells == record.state.cells);
    KADOKA_REQUIRE(parsed.state.side_to_move == Player::White);

    // 標準規則の v2 も読み直せる。v1 の JSON は標準規則として読まれる
    record.state.rules = RulesetIdentity{};
    const BoardStateRecord standard = parse_board_state_record_json(board_state_record_v2_to_json(record));
    KADOKA_REQUIRE(standard.state.rules.variant == GameVariant::Standard);
    const BoardStateRecord from_v1 = parse_board_state_record_json(board_state_record_to_json(record));
    KADOKA_REQUIRE(from_v1.state.rules.variant == GameVariant::Standard);
}

// Runner の出来事（判断・投了）と終局の記録が不変条件を満たし、往復しても残ることを確認する（#448）
void test_runner_events_and_forfeit_round_trip() {
    Game game(8);
    GameRecordRecorder recorder(game, "game-runner-events-1");
    recorder.record_ai_decision(0, Player::Black, decision_error("model_unavailable", "model missing"));
    recorder.record_ai_decision(0, Player::Black, decision_timeout());
    // 初期局面には合法手があるので、パスは指せない
    recorder.record_ai_decision(0, Player::Black, decision_pass());
    // 手は Core が受理・拒否を記録するので、ここでは書かれない
    recorder.record_ai_decision(0, Player::Black, decision_from_move(Position{2, 3}));
    recorder.record_forfeit(0, Player::Black, kAuxReasonInvalidAttemptLimit);

    const GameRecord& record = recorder.record();
    KADOKA_REQUIRE(record.aux_events.size() == 5);
    KADOKA_REQUIRE(record.aux_events[0].event_type == "ai_decision");
    KADOKA_REQUIRE(record.aux_events[0].result && record.aux_events[0].result->detail == std::optional<std::string>("model_unavailable"));
    KADOKA_REQUIRE(record.aux_events[1].result && record.aux_events[1].result->reason == std::optional<std::string>(kAuxReasonAiTimeout));
    KADOKA_REQUIRE(record.aux_events[2].result && record.aux_events[2].result->reason == std::optional<std::string>(kAuxReasonPassNotAllowed));
    KADOKA_REQUIRE(record.aux_events[3].event_type == "forfeit");
    KADOKA_REQUIRE(record.aux_events[4].event_type == "terminal");
    KADOKA_REQUIRE(record.aux_events[4].terminal && record.aux_events[4].terminal->winner == Winner::White);
    KADOKA_REQUIRE(validate_game_record(record));

    // 終局の後ろに記録があると不変条件を破る
    GameRecord after_terminal = record;
    after_terminal.aux_events.back().event_index = after_terminal.aux_events.size() - 1;
    after_terminal.aux_events.push_back(after_terminal.aux_events.back());
    after_terminal.aux_events.back().event_index = after_terminal.aux_events.size() - 1;
    KADOKA_REQUIRE(!validate_game_record(after_terminal));

    // 投了の直後に終局が無いと不正
    GameRecord no_terminal = record;
    no_terminal.aux_events.pop_back();
    KADOKA_REQUIRE(!validate_game_record(no_terminal));

    // 既知でない理由コードは拒否する
    GameRecord unknown_reason = record;
    unknown_reason.aux_events[1].result->reason = std::string("made_up_reason");
    KADOKA_REQUIRE(!validate_game_record(unknown_reason));

    // event_index が連続しないと不正
    GameRecord bad_index = record;
    bad_index.aux_events[2].event_index = 7;
    KADOKA_REQUIRE(!validate_game_record(bad_index));

    // 書いて読み直しても、理由と詳細が残る
    std::ostringstream boards;
    std::ostringstream aux;
    write_game_record_jsonl(record, boards, aux);
    std::istringstream board_in(boards.str());
    std::istringstream aux_in(aux.str());
    const auto records = read_game_records_jsonl(board_in, aux_in);
    KADOKA_REQUIRE(records.size() == 1);
    KADOKA_REQUIRE(validate_game_record(records.front()));
    KADOKA_REQUIRE(records.front().aux_events[0].result &&
                   records.front().aux_events[0].result->detail == std::optional<std::string>("model_unavailable"));
}

// v1 の旧い記録（detail が無い行）も読めることを確認する（#448）
void test_v1_aux_without_detail_still_parses() {
    GameAuxRecord event;
    event.game_id = "game-v1-1";
    event.ply = 3;
    event.event_index = 0;
    event.event_type = "illegal_move";
    event.result = GameAuxResult{"illegal", std::string(kAuxReasonIllegalMove), std::nullopt};
    std::string json = game_aux_record_to_json(event);
    const std::string detail_key = ",\"detail\":null";
    const auto position = json.find(detail_key);
    KADOKA_REQUIRE(position != std::string::npos);
    json.erase(position, detail_key.size());

    const GameAuxRecord parsed = parse_game_aux_record_json(json);
    KADOKA_REQUIRE(parsed.result && parsed.result->status == "illegal");
    KADOKA_REQUIRE(!parsed.result->detail.has_value());
}

// 最小の GameAux の 1 行を作る。game_id と result は JSON の値をそのまま入れる
std::string minimal_aux_json(const std::string& game_id_json, const std::string& result_json) {
    return std::string("{\"schema\":\"") + kGameAuxRecordSchema +
           "\",\"version\":1,\"game_id\":" + game_id_json +
           ",\"ply\":0,\"event_index\":0,\"event_type\":\"illegal_move\",\"actor\":\"black\"," +
           "\"action\":null,\"result\":" + result_json + ",\"terminal\":null}";
}

// GameAux の 1 行が invalid_argument で拒否されるかを確かめる
bool aux_is_rejected(const std::string& json) {
    try {
        (void)parse_game_aux_record_json(json);
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 読み取りは JSON の構造で行い、文字列の中身・入れ子の同名キー・不正な区切りを取り違えないことを確かめる
void test_game_aux_reader_is_structural() {
    const std::string ok_result = R"({"status":"ok","reason":null,"detail":null})";
    const std::string valid = minimal_aux_json(R"("game-1")", ok_result);
    KADOKA_REQUIRE(parse_game_aux_record_json(valid).event_type == "illegal_move");

    // 文字列の中のエスケープされた引用符と波括弧は構造として数えない
    const GameAuxRecord escaped =
        parse_game_aux_record_json(minimal_aux_json(R"("x\"event_type\":\"bad}")", ok_result));
    KADOKA_REQUIRE(escaped.game_id == R"(x"event_type":"bad})");
    KADOKA_REQUIRE(escaped.event_type == "illegal_move");

    // 入れ子の同名キーは親の項目として読まない
    const GameAuxRecord nested = parse_game_aux_record_json(minimal_aux_json(
        R"("game-2")", R"({"status":"ok","reason":null,"detail":null,"event_type":"nested"})"));
    KADOKA_REQUIRE(nested.event_type == "illegal_move");

    // 入れ子の中にしか無い項目は、トップレベルの項目として見つけない
    KADOKA_REQUIRE(aux_is_rejected(
        R"({"schema":"kadoka.game_aux","version":1,"game_id":"g","ply":0,"event_index":0,)"
        R"("actor":"black","action":null,"result":{"status":"ok","reason":null,"detail":null,)"
        R"("event_type":"x"},"terminal":null})"));

    // 重複キー・余剰の文字・不正な区切り・不正な整数は拒否する
    std::string duplicate = valid;
    duplicate.insert(duplicate.size() - 1, ",\"event_type\":\"other\"");
    KADOKA_REQUIRE(aux_is_rejected(duplicate));
    KADOKA_REQUIRE(aux_is_rejected(valid + "x"));
    std::string bad_separator = valid;
    bad_separator.replace(bad_separator.find(",\"ply\""), 1, " ");
    KADOKA_REQUIRE(aux_is_rejected(bad_separator));
    for (const std::string& ply : {std::string("0.5"), std::string("-1"), std::string("18446744073709551616")}) {
        std::string bad_ply = valid;
        bad_ply.replace(bad_ply.find("\"ply\":0"), 7, "\"ply\":" + ply);
        KADOKA_REQUIRE(aux_is_rejected(bad_ply));
    }
    // 末尾の空白は受理する
    KADOKA_REQUIRE(!aux_is_rejected(valid + " \n"));

    // 非 ASCII の \u escape は UTF-8 として読む。無関係な項目にあっても読める
    const GameAuxRecord unicode = parse_game_aux_record_json(minimal_aux_json(
        R"("\u3042")", R"({"status":"ok","reason":null,"detail":"\u00e9"})"));
    KADOKA_REQUIRE(unicode.game_id == "\xE3\x81\x82");
    KADOKA_REQUIRE(unicode.result.has_value() && unicode.result->detail == "\xC3\xA9");
    // 単独のサロゲートは拒否する
    KADOKA_REQUIRE(aux_is_rejected(minimal_aux_json(R"("\ud83d")", ok_result)));
}

int main() {
    test_ulid_shape();
    test_misere_board_state_is_rejected_in_v1();
    test_board_state_v2_round_trip_keeps_rules();
    test_record_events_and_round_trip();
    test_board_sizes();
    test_runner_events_and_forfeit_round_trip();
    test_v1_aux_without_detail_still_parses();
    test_corrupt_game_records_are_rejected_on_read();
    test_valid_game_record_with_illegal_attempt_is_accepted();
    test_game_aux_reader_is_structural();
    return 0;
}
