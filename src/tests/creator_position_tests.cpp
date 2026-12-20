#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai_creator.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/package_loader.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_patterned_board": "行と列から決まる模様の盤面を作る（テスト用・6/8/10 の全セルを使う）" },
  "処理": ["セルを空・黒・白の3種類で循環させ、すべての形式が同じ盤面を指すようにする"],
  "引数": { "size": "盤面の一辺" },
  "戻り値": { "Board": "模様の盤面" },
  "副作用": "なし"
}
*/
Board make_patterned_board(std::size_t size) {
    Board board(size);
    for (std::size_t row = 0; row < size; ++row) {
        for (std::size_t col = 0; col < size; ++col) {
            const std::size_t pick = (row * 3 + col) % 3;
            const Cell cell = pick == 0 ? Cell::Empty : (pick == 1 ? Cell::Black : Cell::White);
            board.set({row, col}, cell);
        }
    }
    return board;
}

/*
{
  "責務": { "to_legacy_text": "盤面を旧い text 形式（size player ply と盤面の行）にする（legacy import のテスト用）" },
  "引数": {
    "board": "盤面",
    "player": "手番",
    "ply": "手数"
  },
  "戻り値": { "string": "legacy text" },
  "副作用": "なし"
}
*/
std::string to_legacy_text(const Board& board, const std::string& player, std::size_t ply) {
    std::ostringstream out;
    out << board.size() << ' ' << player << ' ' << ply << '\n';
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            const Cell cell = board.at({row, col});
            out << (cell == Cell::Empty ? '.' : (cell == Cell::Black ? 'B' : 'W'));
        }
        out << '\n';
    }
    return out.str();
}

bool same_cells(const Board& left, const Board& right) {
    if (left.size() != right.size()) return false;
    for (std::size_t row = 0; row < left.size(); ++row) {
        for (std::size_t col = 0; col < left.size(); ++col) {
            if (left.at({row, col}) != right.at({row, col})) return false;
        }
    }
    return true;
}

// canonical な CoreState JSON を読むと、盤面・手番・規則・時間が保たれることを確認する（#150）
void test_canonical_core_state_json_is_the_primary_input() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = make_patterned_board(size);
        CoreStateView view;
        view.board = &board;
        view.side_to_move = Player::White;
        view.time.black_remaining_ms = 1234;
        view.time.white_remaining_ms = 5678;
        const std::string json = core_state_to_json(view);

        const CreatorPosition position = parse_creator_position_text(json);
        KADOKA_REQUIRE(position.board.size() == size);
        KADOKA_REQUIRE(same_cells(position.board, board));
        KADOKA_REQUIRE(position.player == Player::White);
        KADOKA_REQUIRE(position.time.black_remaining_ms == std::optional<std::uint64_t>(1234));
        KADOKA_REQUIRE(position.time.white_remaining_ms == std::optional<std::uint64_t>(5678));
        KADOKA_REQUIRE(position.ply == 0);

        // 書き戻した CoreState は元の CoreState と同じ（canonical の往復）
        const CoreState back = core_state_from_creator_position(position);
        KADOKA_REQUIRE(back.board_size == size);
        KADOKA_REQUIRE(back.cells == parse_core_state_json(json).cells);
        KADOKA_REQUIRE(core_state_to_json(back) == json);
    }
}

// リポジトリの canonical サンプル（samples/position_8x8.core.json）と同じ内容を、改行付きでも読めることを確認する（#150）
void test_canonical_sample_file_content_loads() {
    const std::string sample =
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":8,\"cells\":["
        "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,1,0,0,0,"
        "0,0,0,1,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":null,"
        "\"white_remaining_ms\":null,\"move_limit_ms\":null}}\n";
    const CreatorPosition position = parse_creator_position_text(sample);
    KADOKA_REQUIRE(position.board.size() == 8);
    KADOKA_REQUIRE(position.player == Player::Black);
    KADOKA_REQUIRE(position.board.at({3, 3}) == Cell::White);
    KADOKA_REQUIRE(position.board.at({3, 4}) == Cell::Black);
    KADOKA_REQUIRE(position.board.at({4, 3}) == Cell::Black);
    KADOKA_REQUIRE(position.board.at({4, 4}) == Cell::White);
}

// 旧い text 形式は import adapter で CoreState に正規化され、canonical と同じ局面になる（#150）
void test_legacy_text_is_imported_through_core_state() {
    for (const std::size_t size : {6U, 8U, 10U}) {
        const Board board = make_patterned_board(size);
        const std::string legacy = to_legacy_text(board, "white", 7);

        const CreatorPosition imported = parse_creator_position_text(legacy);
        KADOKA_REQUIRE(same_cells(imported.board, board));
        KADOKA_REQUIRE(imported.player == Player::White);
        KADOKA_REQUIRE(imported.ply == 7);

        // canonical 経路と同じ CoreState になる（text が第2の正規形式にならない）
        const CoreState canonical = core_state_from_creator_position(imported);
        CoreStateView view;
        view.board = &board;
        view.side_to_move = Player::White;
        KADOKA_REQUIRE(canonical.cells == make_core_state(view).cells);
        KADOKA_REQUIRE(canonical.side_to_move == Player::White);
    }
}

// Game Record の BoardState から、同じ CoreState 経路で局面を解析できることを確認する（#150）
void test_board_state_record_uses_the_core_state_path() {
    Game game(6);
    GameRecordRecorder recorder(game);
    KADOKA_REQUIRE(game.play({1, 2}));
    KADOKA_REQUIRE(game.play(game.legal_moves().front()));

    const BoardStateRecord& record = recorder.record().board_states.back();
    const CreatorPosition position = creator_position_from_board_state(record);
    KADOKA_REQUIRE(position.ply == record.ply);
    KADOKA_REQUIRE(position.player == record.state.side_to_move);
    KADOKA_REQUIRE(core_state_from_creator_position(position).cells == record.state.cells);
}

// 形式が不正な入力は拒否されることを確認する（#150）
void test_invalid_creator_positions_are_rejected() {
    const auto rejected = [](const std::string& text) {
        try {
            static_cast<void>(parse_creator_position_text(text));
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    KADOKA_REQUIRE(rejected(""));
    KADOKA_REQUIRE(rejected("   \n"));
    KADOKA_REQUIRE(rejected("{\"format\":\"kadoka.core_state.v1\""));
    KADOKA_REQUIRE(rejected("8 black 0\n........\n"));
    KADOKA_REQUIRE(rejected("5 black 0\n.....\n.....\n.....\n.....\n.....\n"));
}

/*
{
  "責務": { "StatefulCountingEngine": "推論のたびに呼び出し回数を進める、状態を持つテスト用の AI の実体" },
  "フィールド": { "calls": "この実体での inspect の呼び出し回数" },
  "処理": ["inspect は呼び出し回数を進め、diagnostics の calls に記録する"],
  "補足": ["新しい実体は calls が 0 から始まるため、独立した局面では毎回 calls が 1 になる"]
}
*/
class StatefulCountingEngine final : public IAIEngine {
public:
    /*
    {
      "責務": { "id": "テスト用の実体の識別子を返す" },
      "戻り値": { "string": "test.stateful" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] std::string id() const override { return "test.stateful"; }

    /*
    {
      "責務": { "think": "テストでは手を使わないため、既定の空の出力を返す" },
      "引数": { "input": "推論に使う入力（テストでは使わない）" },
      "戻り値": { "AIOutput": "既定の出力" },
      "副作用": "なし"
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input) override {
        static_cast<void>(input);
        return AIOutput{};
    }

    /*
    {
      "責務": { "inspect": "呼び出し回数を進め、その値を diagnostics へ入れる" },
      "引数": { "input": "推論に使う入力（テストでは中身を使わない）" },
      "戻り値": { "AIInspection": "calls の診断を 1 つ持つ検査結果" },
      "副作用": "calls を 1 増やす"
    }
    */
    [[nodiscard]] AIInspection inspect(const AIInput& input) override {
        static_cast<void>(input);
        ++calls;
        AIInspection inspection;
        inspection.diagnostics.push_back({"calls", std::to_string(calls)});
        return inspection;
    }

private:
    int calls{0};
};

/*
{
  "責務": { "CountingFactory": "作った実体の数を数えるテスト用の factory" },
  "フィールド": { "created": "作った実体の数を共有して数える" },
  "処理": ["create_match_instance のたびに created を 1 増やし、新しい StatefulCountingEngine を返す"]
}
*/
class CountingFactory final : public IAIEngineFactory {
public:
    /*
    {
      "責務": { "CountingFactory": "作成数を数える共有カウンタを受け取る" },
      "引数": { "created": "作成数を入れる共有カウンタ" },
      "副作用": "なし"
    }
    */
    explicit CountingFactory(std::shared_ptr<int> created) : created_(std::move(created)) {}

    /*
    {
      "責務": { "create_match_instance": "新しい StatefulCountingEngine を作り、作成数を 1 増やす" },
      "引数": { "context": "テストでは使わない" },
      "戻り値": { "unique_ptr<IAIEngine>": "新しい実体" },
      "副作用": "created の値を 1 増やす"
    }
    */
    [[nodiscard]] std::unique_ptr<IAIEngine> create_match_instance(
        const MatchAIContext& context) const override {
        static_cast<void>(context);
        ++*created_;
        return std::make_unique<StatefulCountingEngine>();
    }

private:
    std::shared_ptr<int> created_;
};

// 独立局面の解析は局面ごとに新しい実体を使う。並び順を変えても各局面の結果は変わらず、単体解析と一致する（#49）
void test_batch_analysis_is_isolated_per_position() {
    // 並列実行や前回の失敗残りと衝突しないよう、一意なディレクトリを使う
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("kadoka_issue49_batch_" + std::to_string(stamp));
    std::filesystem::create_directories(dir);
    const std::string sample =
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":8,\"cells\":["
        "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,1,0,0,0,"
        "0,0,0,1,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":null,"
        "\"white_remaining_ms\":null,\"move_limit_ms\":null}}\n";
    std::vector<std::string> paths;
    for (const char* name : {"a.json", "b.json", "c.json"}) {
        const std::string path = (dir / name).string();
        std::ofstream(path) << sample;
        paths.push_back(path);
    }

    auto created = std::make_shared<int>(0);
    LoadedAIPackage package;
    package.manifest.id = "test.stateful";
    package.factory = std::make_shared<CountingFactory>(created);

    const auto forward = run_batch_analysis(package, paths, 7);
    std::vector<std::string> reversed_paths(paths.rbegin(), paths.rend());
    const auto backward = run_batch_analysis(package, reversed_paths, 7);
    KADOKA_REQUIRE(forward.size() == 3);
    KADOKA_REQUIRE(backward.size() == 3);
    // 状態を持つ AI でも、各局面は新しい実体で 1 回目の結果になる
    for (const auto& item : forward) {
        KADOKA_REQUIRE(item.result.inspection.diagnostics.size() == 1);
        KADOKA_REQUIRE(item.result.inspection.diagnostics[0].value == "1");
    }
    for (const auto& item : backward) {
        KADOKA_REQUIRE(item.result.inspection.diagnostics[0].value == "1");
    }
    // 局面ごとに 1 つ作るため、2 回のバッチで計 6 個
    KADOKA_REQUIRE(*created == 6);

    // 単体解析と同じ局面は同じ結果になる
    const CreatorPosition position = parse_creator_position_text(sample);
    const AICreatorRunResult single = run_creator_inference(package, position, 7);
    KADOKA_REQUIRE(single.inspection.diagnostics[0].value == forward[0].result.inspection.diagnostics[0].value);

    std::filesystem::remove_all(dir);
}

// benchmark は反復ごとに新しい実体で計る。実体の作成数は反復回数と一致する（#49）
void test_benchmark_resets_instance_per_iteration() {
    auto created = std::make_shared<int>(0);
    LoadedAIPackage package;
    package.manifest.id = "test.stateful";
    package.factory = std::make_shared<CountingFactory>(created);
    const CreatorPosition position = parse_creator_position_text(
        "{\"format\":\"kadoka.core_state.v1\",\"board_size\":8,\"cells\":["
        "0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,2,1,0,0,0,"
        "0,0,0,1,2,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0],"
        "\"side_to_move\":\"black\",\"time\":{\"black_remaining_ms\":null,"
        "\"white_remaining_ms\":null,\"move_limit_ms\":null}}");
    static_cast<void>(benchmark_creator_ai(package, position, 4, 7));
    KADOKA_REQUIRE(*created == 4);
}

}  // namespace

int main() {
    test_canonical_core_state_json_is_the_primary_input();
    test_canonical_sample_file_content_loads();
    test_legacy_text_is_imported_through_core_state();
    test_board_state_record_uses_the_core_state_path();
    test_invalid_creator_positions_are_rejected();
    test_batch_analysis_is_isolated_per_position();
    test_benchmark_resets_instance_per_iteration();
    return 0;
}
