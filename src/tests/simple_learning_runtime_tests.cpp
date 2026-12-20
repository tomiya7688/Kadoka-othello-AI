// Simple Learning の推論 Runtime（#315）の検査。
// 合法手の一致・pass と 1 手の扱い・固定 seed の再現・エラーコード・package 選択・確保の回数を確かめる。

#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/board.hpp"
#include "kadoka_othello/input_contract.hpp"
#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/package.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/rules.hpp"
#include "simple_learning/artifact.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/runtime.hpp"
#include "simple_learning/simple_learning_ai.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace {

// 確保の回数を数えるための計数（この実行ファイルだけで有効）
std::atomic<bool> g_counting{false};
std::atomic<std::size_t> g_allocation_count{0};

// 数えながら確保する。確保できなければ bad_alloc を投げる
void* counted_alloc(std::size_t size) {
    if (g_counting.load()) g_allocation_count.fetch_add(1);
    void* pointer = std::malloc(size == 0 ? 1 : size);
    if (pointer == nullptr) throw std::bad_alloc();
    return pointer;
}

}  // namespace

void* operator new(std::size_t size) { return counted_alloc(size); }
void* operator new[](std::size_t size) { return counted_alloc(size); }
void operator delete(void* pointer) noexcept { std::free(pointer); }
void operator delete[](void* pointer) noexcept { std::free(pointer); }
void operator delete(void* pointer, std::size_t) noexcept { std::free(pointer); }
void operator delete[](void* pointer, std::size_t) noexcept { std::free(pointer); }

namespace {

// 10x10 の初期局面（中央の 4 石）
Board make_initial_board() {
    Board board(kBoardSize10);
    board.set({4, 4}, Cell::White);
    board.set({5, 5}, Cell::White);
    board.set({4, 5}, Cell::Black);
    board.set({5, 4}, Cell::Black);
    return board;
}

// 全マスが空の 10x10 の盤面（Board の既定の生成は中央に石を置くため、空にしてから使う）
Board make_empty_board() {
    Board board(kBoardSize10);
    for (std::size_t row = 0; row < kBoardSize10; ++row) {
        for (std::size_t col = 0; col < kBoardSize10; ++col) {
            board.set({row, col}, Cell::Empty);
        }
    }
    return board;
}

// 盤面と手番から AI の入力を作る（規則は標準）
AIInput make_input(const Board& board, Player side) {
    AIInput input;
    input.board = &board;
    input.side_to_move = side;
    input.rules.variant = GameVariant::Standard;
    return input;
}

// 固定 seed の共有モデル（package と同じ重み）
std::shared_ptr<const SimpleLearningModel> make_seeded_model(std::uint64_t seed) {
    Network network = initialize_network(seed);
    return std::make_shared<const SimpleLearningModel>(std::move(network), "kadoka.simple_learning.test");
}

// 乱数で合法手を選んで局を進め、いろいろな局面を集める（pass も含む）
std::vector<std::pair<Board, Player>> collect_positions(std::uint64_t seed, std::size_t count) {
    std::mt19937_64 rng(seed);
    std::vector<std::pair<Board, Player>> positions;
    while (positions.size() < count) {
        Board board = make_initial_board();
        Player side = Player::Black;
        for (int ply = 0; ply < 200 && positions.size() < count; ++ply) {
            const std::vector<Position> moves = rules::legal_moves(board, side);
            if (moves.empty()) {
                const std::vector<Position> other = rules::legal_moves(board, opponent(side));
                if (other.empty()) break;
                side = opponent(side);
                continue;
            }
            positions.emplace_back(board, side);
            const Position chosen = moves[rng() % moves.size()];
            rules::apply_move(board, chosen, side);
            side = opponent(side);
        }
    }
    return positions;
}

// 合法性マスクを、rules::legal_moves の結果と比べる
void require_mask_matches_rules(const Board& board, Player side) {
    LegalMask legal{};
    const std::size_t count = compute_legal_mask(board, side, legal);
    const std::vector<Position> moves = rules::legal_moves(board, side);
    KADOKA_REQUIRE(count == moves.size());
    std::size_t marked = 0;
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        if (legal[i]) ++marked;
    }
    KADOKA_REQUIRE(marked == moves.size());
    for (const Position& move : moves) {
        KADOKA_REQUIRE(legal[move.row * kBoardSize10 + move.col]);
    }
    KADOKA_REQUIRE(!legal[kPassIndex]);
}

// 1. 合法性マスクが rules::legal_moves と一致する（pass を含む局面も）
void test_legal_mask_matches_rules() {
    for (const auto& [board, side] : collect_positions(1, 300)) {
        require_mask_matches_rules(board, side);
        require_mask_matches_rules(board, opponent(side));
    }
}

// 2. 入力の符号化が encode_position（学習側）と一致する
void test_encode_matches_training_encoding() {
    for (const auto& [board, side] : collect_positions(2, 60)) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) continue;
        LegalMask legal{};
        (void)compute_legal_mask(board, side, legal);
        EncodedInput input{};
        encode_into(board, side, legal, input);
        const EncodedPosition expected = encode_position(board, side);
        for (std::size_t i = 0; i < kInputSize; ++i) {
            KADOKA_REQUIRE(input[i] == expected.input[i]);
        }
    }
}

// 3. 合法手が無い時は pass を返し、推論しない
void test_pass_when_no_legal_move() {
    // 全マス黒。白には相手の石が無いので合法手が無い
    Board board = make_empty_board();
    for (std::size_t row = 0; row < kBoardSize10; ++row) {
        for (std::size_t col = 0; col < kBoardSize10; ++col) {
            board.set({row, col}, Cell::Black);
        }
    }
    AIInput input = make_input(board, Player::White);
    SimpleLearningAI ai(make_seeded_model(315));
    const AIOutput output = ai.think(input);
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Pass);
    KADOKA_REQUIRE(!ai_output_selected_move(output).has_value());
    const SimpleLearningTelemetry telemetry = ai.telemetry();
    KADOKA_REQUIRE(telemetry.passes == 1);
    KADOKA_REQUIRE(telemetry.inference_calls == 0);
}

// 4. 合法手が 1 つの時は推論を省いてその手を返す
void test_forced_move_skips_inference() {
    // 白の合法手は (0,0) だけ（(0,1) の黒を (0,2) の白で挟む）
    Board board = make_empty_board();
    board.set({0, 1}, Cell::Black);
    board.set({0, 2}, Cell::White);
    AIInput input = make_input(board, Player::White);
    const std::vector<Position> moves = rules::legal_moves(board, Player::White);
    KADOKA_REQUIRE(moves.size() == 1);

    SimpleLearningAI ai(make_seeded_model(315));
    const AIOutput output = ai.think(input);
    const std::optional<Position> move = ai_output_selected_move(output);
    KADOKA_REQUIRE(move.has_value());
    KADOKA_REQUIRE(*move == moves.front());
    const SimpleLearningTelemetry telemetry = ai.telemetry();
    KADOKA_REQUIRE(telemetry.forced_moves == 1);
    KADOKA_REQUIRE(telemetry.inference_calls == 0);
}

// 5. 返す手は必ず合法手で、同じ局面・同じモデルなら同じ手になる（決定性）
void test_legal_only_and_deterministic_replay() {
    const auto model = make_seeded_model(315);
    SimpleLearningAI first(model);
    SimpleLearningAI second(model);
    std::size_t inferred = 0;
    for (const auto& [board, side] : collect_positions(3, 200)) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        AIInput input = make_input(board, side);
        const AIOutput a = first.think(input);
        const AIOutput b = second.think(input);
        if (moves.empty()) {
            KADOKA_REQUIRE(a.decision.kind == AIDecisionKind::Pass);
            continue;
        }
        KADOKA_REQUIRE(a.decision.kind == AIDecisionKind::Move);
        KADOKA_REQUIRE(ai_output_selected_move(a) == ai_output_selected_move(b));
        bool legal = false;
        for (const Position& move : moves) {
            legal = legal || move == *ai_output_selected_move(a);
        }
        KADOKA_REQUIRE(legal);
        if (moves.size() >= 2) ++inferred;
    }
    KADOKA_REQUIRE(first.telemetry().inference_calls == inferred);
    KADOKA_REQUIRE(first.telemetry().errors == 0);
}

// 6. 盤面と規則の不正は、例外ではなく安定したコードの Error で返す
void test_unsupported_input_returns_stable_error() {
    SimpleLearningAI ai(make_seeded_model(315));

    const Board eight(8);
    const AIOutput board_error = ai.think(make_input(eight, Player::Black));
    KADOKA_REQUIRE(board_error.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(board_error.decision.error.has_value());
    KADOKA_REQUIRE(board_error.decision.error->code == kErrorUnsupportedBoard);

    const Board ten = make_initial_board();
    AIInput misere = make_input(ten, Player::Black);
    misere.rules.variant = GameVariant::Misere;
    const AIOutput rules_error = ai.think(misere);
    KADOKA_REQUIRE(rules_error.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(rules_error.decision.error->code == kErrorUnsupportedRules);

    AIInput none;
    const AIOutput input_error = ai.think(none);
    KADOKA_REQUIRE(input_error.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(input_error.decision.error->code == kErrorInvalidInput);

    KADOKA_REQUIRE(ai.telemetry().errors == 3);
    KADOKA_REQUIRE(ai.telemetry().inference_calls == 0);
}

// 7. 形が違う重み・NaN の重みは、読み込み時（モデルの生成時）に拒否する
void test_corrupted_weights_are_rejected_at_load() {
    Network wrong = initialize_network(315);
    wrong.dense1_weight.pop_back();
    bool threw = false;
    try {
        (void)SimpleLearningModel(std::move(wrong), "kadoka.simple_learning.test");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    Network nan = initialize_network(315);
    nan.policy_bias[3] = std::numeric_limits<float>::quiet_NaN();
    threw = false;
    try {
        (void)SimpleLearningModel(std::move(nan), "kadoka.simple_learning.test");
    } catch (const std::runtime_error& error) {
        threw = std::string(error.what()).find("simple_learning.corrupted_weights") != std::string::npos;
    }
    KADOKA_REQUIRE(threw);
}

// 8. 推論の出力が有限でない時は、手を選ばず non_finite_output で返す
void test_non_finite_output_returns_error() {
    // 重みを極端に大きくし、推論の途中で無限大にする（重みそのものは有限）
    Network huge = initialize_network(315);
    for (float& value : huge.dense1_weight) value = 1e38f;
    for (float& value : huge.dense2_weight) value = 1e38f;
    for (float& value : huge.policy_weight) value = 1e38f;
    const auto model = std::make_shared<const SimpleLearningModel>(std::move(huge), "kadoka.simple_learning.huge");

    const Board board = make_initial_board();
    SimpleLearningAI ai(model);
    const AIOutput output = ai.think(make_input(board, Player::Black));
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Error);
    KADOKA_REQUIRE(output.decision.error->code == kErrorNonFiniteOutput);
    KADOKA_REQUIRE(ai.telemetry().errors == 1);
}

// 9. package の model.json は、宣言の fingerprint と一致する時だけ読める
void test_package_model_fingerprint_is_pinned() {
    const std::string source = KADOKA_SOURCE_DIR;
    const SimpleLearningModel model = load_package_model(
        source + "/official/packages/simple_learning/model.json");
    KADOKA_REQUIRE(model.model_id() == "kadoka.simple_learning.mlp10.seed315");
    KADOKA_REQUIRE(model.weights_fingerprint() == weights_fingerprint_of(initialize_network(315)));

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_simple_learning_runtime_fp";
    std::filesystem::create_directories(dir);
    const auto write_model = [&dir](const std::string& text) {
        const std::string path = (dir / "model.json").string();
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << text;
        return path;
    };
    // package model.json の書式（盤面・契約・識別子を含む #316）を作る
    const std::string contract_fp = input_contract_fingerprint(simple_learning_runtime_contract());
    const auto model_text = [&](const std::string& board, const std::string& architecture,
                                const std::string& contract, const std::string& seed,
                                const std::string& weights, const std::string& identity) {
        return std::string("{\"format\":\"kadoka.simple_learning.package_model.v1\",") +
               "\"model_id\":\"m\",\"board_size\":\"" + board + "\"," +
               "\"architecture\":\"" + architecture + "\"," +
               "\"input_contract_fingerprint\":\"" + contract + "\"," +
               "\"init_seed\":\"" + seed + "\",\"weights_fingerprint\":\"" + weights + "\"," +
               "\"identity_fingerprint\":\"" + identity + "\"}";
    };
    const std::string kArch = "kadoka.simple_learning.mlp10.v1";
    const std::string kIdentity = model.identity_fingerprint();
    const std::string good = model_text("10", kArch, contract_fp, "315", model.weights_fingerprint(), kIdentity);
    KADOKA_REQUIRE(load_package_model(write_model(good)).model_id() == "m");

    // 失敗の文字列（先頭の安定したコード）が期待と一致することを確かめる
    const auto expect_reject = [&](const std::string& text, const std::string& code) {
        bool threw = false;
        try {
            (void)load_package_model(write_model(text));
        } catch (const std::runtime_error& error) {
            threw = std::string(error.what()).find(code) != std::string::npos;
        }
        KADOKA_REQUIRE(threw);
    };

    // 別の seed の fingerprint を宣言すると拒否する
    expect_reject(model_text("10", kArch, contract_fp, "316", model.weights_fingerprint(), kIdentity),
                  "simple_learning.weights_fingerprint_mismatch");
    // architecture が違えば contract_mismatch で拒否する
    expect_reject(model_text("10", "other", contract_fp, "315", model.weights_fingerprint(), kIdentity),
                  "simple_learning.contract_mismatch");
    // 盤面 8 の model は、10x10 の package に載せると unsupported_board で拒否する（#316）
    expect_reject(model_text("8", kArch, contract_fp, "315", model.weights_fingerprint(), kIdentity),
                  "simple_learning.unsupported_board");
    // 入力契約の fingerprint が違えば contract_mismatch で拒否する
    expect_reject(model_text("10", kArch, "fnv1a64:0000000000000000", "315", model.weights_fingerprint(), kIdentity),
                  "simple_learning.contract_mismatch");
    // 識別子が盤面・契約・重みから作った値と違えば identity_mismatch で拒否する
    expect_reject(model_text("10", kArch, contract_fp, "315", model.weights_fingerprint(),
                             "sha256:" + std::string(64, '0')),
                  "simple_learning.identity_mismatch");
    std::filesystem::remove_all(dir);
}

// 10. package として 10x10 のプレイヤーに選べ、9x9 などは拒否される。読み込んだ AI は合法手を返す
void test_package_is_selectable_in_ten_by_ten() {
    const std::string source = KADOKA_SOURCE_DIR;
    const AIPackageManifest manifest = load_ai_manifest(
        source + "/official/packages/simple_learning/manifest.json");
    KADOKA_REQUIRE(manifest.id == "kadoka.simple_learning");

    const MatchRequest ten{10, GameVariant::Standard, AIRole::Player};
    KADOKA_REQUIRE(check_ai_admission(manifest, ten).ok);
    KADOKA_REQUIRE(is_ten_by_ten_player_allowed("kadoka.simple_learning"));

    // 10x10 以外は宣言の対応盤面に無いので拒否される
    const MatchRequest eight{8, GameVariant::Standard, AIRole::Player};
    KADOKA_REQUIRE(!check_ai_admission(manifest, eight).ok);
    // 10x10 のプレイヤーは標準規則だけ（misere は拒否される）
    const MatchRequest misere{10, GameVariant::Misere, AIRole::Player};
    KADOKA_REQUIRE(!check_ai_admission(manifest, misere).ok);

    const LoadedAIPackage loaded = load_ai_package(manifest);
    const std::unique_ptr<IAIEngine> engine = loaded.create_match_instance(MatchAIContext{"g", "p", 7});
    KADOKA_REQUIRE(engine->id() == "kadoka.simple_learning");
    const Board board = make_initial_board();
    const AIOutput output = engine->think(make_input(board, Player::Black));
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Move);
    const std::vector<Position> moves = rules::legal_moves(board, Player::Black);
    bool legal = false;
    for (const Position& move : moves) legal = legal || move == *ai_output_selected_move(output);
    KADOKA_REQUIRE(legal);
}

// 11. artifact（save・load）から作ったモデルは、package のモデルと同じ手を返す
void test_artifact_model_matches_package_model() {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "kadoka_simple_learning_runtime_artifact";
    std::filesystem::remove_all(dir);
    ArtifactMetadata metadata;
    metadata.model_id = "kadoka.simple_learning.test_artifact";
    metadata.init_seed = 315;
    save_artifact(dir.string(), initialize_network(315), metadata);
    const LoadedArtifact loaded = load_artifact(dir.string());
    const auto from_artifact = std::make_shared<const SimpleLearningModel>(model_from_artifact(loaded));
    KADOKA_REQUIRE(from_artifact->weights_fingerprint() == loaded.weights_sha256);

    const std::string source = KADOKA_SOURCE_DIR;
    const auto from_package = std::make_shared<const SimpleLearningModel>(
        load_package_model(source + "/official/packages/simple_learning/model.json"));
    SimpleLearningAI a(from_artifact);
    SimpleLearningAI b(from_package);
    for (const auto& [board, side] : collect_positions(4, 40)) {
        const AIOutput x = a.think(make_input(board, side));
        const AIOutput y = b.think(make_input(board, side));
        KADOKA_REQUIRE(ai_output_selected_move(x) == ai_output_selected_move(y));
    }
    std::filesystem::remove_all(dir);
}

// 12. 1 手の推論で、動的な確保をしない（符号化・推論・選択はすべて固定バッファ）
void test_think_hot_path_does_not_allocate() {
    SimpleLearningAI ai(make_seeded_model(315));
    const Board board = make_initial_board();
    const AIInput input = make_input(board, Player::Black);
    // 初回の呼び出しで、遅延初期化を済ませておく
    (void)ai.think(input);

    g_allocation_count.store(0);
    g_counting.store(true);
    const AIOutput output = ai.think(input);
    g_counting.store(false);
    KADOKA_REQUIRE(output.decision.kind == AIDecisionKind::Move);
    KADOKA_REQUIRE(g_allocation_count.load() == 0);
}

// 13. 推論の経過時間は Runtime が測る（推論を行った時だけ正の値になる）
void test_latency_is_recorded_for_inference() {
    SimpleLearningAI ai(make_seeded_model(315));
    const Board board = make_initial_board();
    (void)ai.think(make_input(board, Player::Black));
    const SimpleLearningTelemetry telemetry = ai.telemetry();
    KADOKA_REQUIRE(telemetry.inference_calls == 1);
    KADOKA_REQUIRE(telemetry.last_inference_ns > 0);
}

}  // namespace

// 16. 名前空間と昇格の識別子は盤面サイズと fingerprint で分かれ、8x8 の値は拒否される（#316）
void test_namespace_and_promotion_identity_are_separated() {
    const std::string fp = "sha256:" + std::string(64, 'a');
    const std::string other = "sha256:" + std::string(64, 'b');
    const std::string dir = artifact_namespace_dir("/artifact_base", 10, fp);
    KADOKA_REQUIRE(dir == "/artifact_base/othello/standard/10x10/simple_learning/" + std::string(16, 'a'));
    KADOKA_REQUIRE(artifact_namespace_dir("/artifact_base", 10, other) != dir);
    bool threw = false;
    try {
        (void)artifact_namespace_dir("/artifact_base", 8, fp);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);

    // 同じ fingerprint でも系統が違えば別の昇格の識別子になる
    const std::string simple = promotion_identity_key("simple_learning", 10, fp);
    const std::string evaluate = promotion_identity_key("evaluate_learning", 10, fp);
    KADOKA_REQUIRE(simple != evaluate);
    KADOKA_REQUIRE(simple.rfind("simple_learning/", 0) == 0);
    KADOKA_REQUIRE(promotion_identity_key("simple_learning", 10, other) != simple);
    threw = false;
    try {
        (void)promotion_identity_key("simple_learning", 8, fp);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    KADOKA_REQUIRE(threw);
}

// 17. 固定の model の識別子は、盤面サイズ・契約・architecture・重みから決まる（名前では変わらない）
void test_identity_fingerprint_depends_on_contract_fields() {
    const std::string weights = weights_fingerprint_of(initialize_network(315));
    const std::string contract = input_contract_fingerprint(simple_learning_runtime_contract());
    const std::string base = model_identity_fingerprint(10, contract, "kadoka.move.row_col.v1", "kadoka.simple_learning.mlp10.v1", weights);
    KADOKA_REQUIRE(base == SimpleLearningModel(initialize_network(315), "any-name").identity_fingerprint());
    KADOKA_REQUIRE(model_identity_fingerprint(8, contract, "kadoka.move.row_col.v1", "kadoka.simple_learning.mlp10.v1", weights) != base);
    KADOKA_REQUIRE(model_identity_fingerprint(10, contract, "other", "kadoka.simple_learning.mlp10.v1", weights) != base);
    KADOKA_REQUIRE(model_identity_fingerprint(10, contract, "kadoka.move.row_col.v1", "other", weights) != base);
    KADOKA_REQUIRE(model_identity_fingerprint(10, contract, "kadoka.move.row_col.v1", "kadoka.simple_learning.mlp10.v1", "sha256:" + std::string(64, '0')) != base);
}

int main() {
    try {
        test_legal_mask_matches_rules();
        test_encode_matches_training_encoding();
        test_pass_when_no_legal_move();
        test_forced_move_skips_inference();
        test_legal_only_and_deterministic_replay();
        test_unsupported_input_returns_stable_error();
        test_corrupted_weights_are_rejected_at_load();
        test_non_finite_output_returns_error();
        test_package_model_fingerprint_is_pinned();
        test_package_is_selectable_in_ten_by_ten();
        test_artifact_model_matches_package_model();
        test_think_hot_path_does_not_allocate();
        test_latency_is_recorded_for_inference();
        test_namespace_and_promotion_identity_are_separated();
        test_identity_fingerprint_depends_on_contract_fields();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "simple_learning runtime tests passed\n";
    return 0;
}
