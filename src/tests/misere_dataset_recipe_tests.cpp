#include <cmath>
#include <iostream>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/sha256.hpp"
#include "misere/dataset_recipe.hpp"
#include "misere/features.hpp"
#include "misere/learner.hpp"
#include "misere/selfplay.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::misere;

namespace {

// 10x10 の自己対戦の Recipe を作る（局数と seed を指定する）
DatasetRecipe self_play_recipe(std::size_t games, std::uint64_t seed) {
    DatasetRecipe recipe;
    recipe.recipe_id = "test-selfplay-10x10";
    recipe.games = games;
    recipe.seed = seed;
    return recipe;
}

// 関数が std::invalid_argument を投げるかを調べる
template <typename Function>
bool throws_invalid_argument(Function function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

// 自己対戦の記録を、同じ指し手を持つ Game Record（accepted_move・pass）に変換する
GameRecord to_game_record(const MisereGameRecord& record, const std::string& game_id) {
    GameRecord out;
    out.game_id = game_id;

    BoardStateRecord start;
    start.game_id = game_id;
    start.ply = 0;
    start.state.board_size = record.provenance.board_size;
    start.state.cells = record.positions.front().cells;
    start.state.side_to_move = Player::Black;
    start.state.rules = RulesetIdentity{GameVariant::Misere, 1};
    out.board_states.push_back(start);

    std::size_t event_index = 0;
    for (const PositionSample& position : record.positions) {
        GameAuxRecord event;
        event.game_id = game_id;
        event.ply = position.ply;
        event.event_index = event_index++;
        event.actor = position.side_to_move;
        if (position.pass_forced) {
            event.event_type = "pass";
            event.action = GameAuxAction{GameAuxActionType::Pass, std::nullopt};
        } else {
            event.event_type = "accepted_move";
            event.action = GameAuxAction{GameAuxActionType::Move, position.action};
            event.result = GameAuxResult{"accepted", std::nullopt, std::nullopt};
        }
        out.aux_events.push_back(event);
    }
    return out;
}

// #312: Recipe の JSON と hash が固定の書式で、内容が変われば hash も変わる
void test_recipe_json_and_hash() {
    const DatasetRecipe recipe = self_play_recipe(4, 7);
    const std::string json = dataset_recipe_to_json(recipe);
    KADOKA_REQUIRE(json.find("\"format\":\"kadoka.misere.dataset_recipe.v1\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"board_size\":10") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"split_rule\":\"game_index_mod5_holdout\"") != std::string::npos);
    KADOKA_REQUIRE(json.find("\"source\":\"self_play\"") != std::string::npos);

    KADOKA_REQUIRE(recipe_hash(recipe) == kadoka::othello::sha256_hex(json));
    KADOKA_REQUIRE(recipe_hash(recipe) != recipe_hash(self_play_recipe(4, 8)));

    verify_recipe_hash(recipe, recipe_hash(recipe));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        verify_recipe_hash(recipe, recipe_hash(self_play_recipe(4, 8)));
    }));
}

// #312: 10x10 以外の Recipe と不正な宣言は、生成の前に拒否する
void test_rejects_non_10x10_and_bad_declarations() {
    DatasetRecipe eight = self_play_recipe(2, 1);
    eight.board_size = 8;
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_recipe(eight); }));
    KADOKA_REQUIRE(throws_invalid_argument([&] { build_lightweight_dataset(eight); }));

    DatasetRecipe six = self_play_recipe(2, 1);
    six.board_size = 6;
    KADOKA_REQUIRE(throws_invalid_argument([&] { build_lightweight_dataset(six); }));

    DatasetRecipe bad_id = self_play_recipe(2, 1);
    bad_id.recipe_id = "bad id";
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_recipe(bad_id); }));

    DatasetRecipe no_games = self_play_recipe(0, 1);
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_recipe(no_games); }));

    DatasetRecipe unknown_split = self_play_recipe(2, 1);
    unknown_split.split_rule = "random";
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_recipe(unknown_split); }));
}

// #312: 同じ seed なら同じ dataset（fingerprint も一致）。seed が違えば別の dataset
void test_self_play_dataset_is_deterministic() {
    const DatasetRecipe recipe = self_play_recipe(6, 7);
    const auto first = build_lightweight_dataset(recipe);
    const auto second = build_lightweight_dataset(recipe);
    KADOKA_REQUIRE(!first.empty());
    KADOKA_REQUIRE(first.size() == second.size());
    KADOKA_REQUIRE(dataset_fingerprint(first) == dataset_fingerprint(second));

    const auto other = build_lightweight_dataset(self_play_recipe(6, 8));
    KADOKA_REQUIRE(dataset_fingerprint(first) != dataset_fingerprint(other));

    for (const LightweightSample& sample : first) {
        KADOKA_REQUIRE(sample.board_size == 10);
        KADOKA_REQUIRE(sample.phase < kPhaseCount);
    }
}

// #312: 分割は局の番号で決まり、同じ局の局面は必ず同じ分割に入る
void test_split_is_by_game() {
    const auto samples = build_lightweight_dataset(self_play_recipe(6, 3));
    bool saw_train = false;
    bool saw_holdout = false;
    for (const LightweightSample& sample : samples) {
        const bool holdout = sample.game_index % kHoldoutModulus == kHoldoutModulus - 1;
        KADOKA_REQUIRE(sample.split == (holdout ? SplitLabel::Holdout : SplitLabel::Train));
        if (holdout) saw_holdout = true;
        else saw_train = true;
    }
    KADOKA_REQUIRE(saw_train && saw_holdout);
}

// #312: Recipe の宣言と dataset の実際が合わなければ拒否する（混入・欠け・重複・値の異常）
void test_mismatch_is_rejected() {
    const DatasetRecipe recipe = self_play_recipe(6, 5);
    const auto base = build_lightweight_dataset(recipe);
    KADOKA_REQUIRE(!base.empty());

    auto mixed = base;
    mixed[0].board_size = 8;
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, mixed); }));

    auto missing_game = base;
    const std::size_t dropped_game = missing_game[0].game_index;
    std::vector<LightweightSample> kept;
    for (const LightweightSample& sample : missing_game) {
        if (sample.game_index != dropped_game) kept.push_back(sample);
    }
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, kept); }));

    auto duplicated = base;
    duplicated.push_back(base.front());
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, duplicated); }));

    auto bad_wdl = base;
    bad_wdl[0].wdl = 2;
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, bad_wdl); }));

    auto bad_split = base;
    bad_split[0].split = bad_split[0].split == SplitLabel::Train ? SplitLabel::Holdout : SplitLabel::Train;
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, bad_split); }));

    auto bad_disc = base;
    bad_disc[0].disc_diff_target = std::numeric_limits<double>::quiet_NaN();
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, bad_disc); }));

    auto bad_feature = base;
    bad_feature[0].features.values[0] = std::numeric_limits<double>::infinity();
    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, bad_feature); }));

    KADOKA_REQUIRE(throws_invalid_argument([&] { validate_samples_against_recipe(recipe, {}); }));
}

// #312: 合成の局面（4 石だけの 10x10）から、特徴量・段階・目的値が正しく作られる
void test_synthetic_position_targets() {
    MisereGameRecord record;
    record.provenance = Provenance{0, SelfPlayPolicy::Random, 10, 1, 3};

    std::vector<Cell> cells(100, Cell::Empty);
    cells[0] = Cell::Black;
    cells[1] = Cell::Black;
    cells[10] = Cell::White;
    cells[11] = Cell::White;

    PositionSample position;
    position.cells = cells;
    position.side_to_move = Player::Black;
    position.ply = 0;
    position.action = Position{0, 2};
    record.positions.push_back(position);
    record.result = GameResult{2, 2, Winner::Draw};

    const auto samples = build_samples_from_record(record, "synthetic:1");
    KADOKA_REQUIRE(samples.size() == 1);
    const LightweightSample& sample = samples.front();

    Board board(10);
    for (std::size_t r = 0; r < 10; ++r) {
        for (std::size_t c = 0; c < 10; ++c) board.set(Position{r, c}, cells[r * 10 + c]);
    }
    const FeatureVector expected = extract_features(board, Player::Black);
    for (std::size_t i = 0; i < kFeatureCount; ++i) {
        KADOKA_REQUIRE(sample.features.values[i] == expected.values[i]);
    }
    KADOKA_REQUIRE(sample.phase == phase_index(board));
    KADOKA_REQUIRE(sample.phase == 0);
    KADOKA_REQUIRE(sample.wdl == 0);
    KADOKA_REQUIRE(sample.disc_diff_target == 0.0);
    KADOKA_REQUIRE(sample.split == SplitLabel::Train);
    KADOKA_REQUIRE(sample.sample_id == "synthetic:1#0");

    // 勝ちの結果は手番側視点の +1 になる（石数の少ない側が勝ち）
    record.result = GameResult{1, 9, Winner::Black};
    const auto won = build_samples_from_record(record, "synthetic:1");
    KADOKA_REQUIRE(won.front().wdl == 1);
    KADOKA_REQUIRE(std::abs(won.front().disc_diff_target - 0.08) < 1e-12);

    // 8x8 の記録は拒否する
    MisereGameRecord eight = record;
    eight.provenance.board_size = 8;
    KADOKA_REQUIRE(throws_invalid_argument([&] { build_samples_from_record(eight, "synthetic:8"); }));
}

// #312: 既存の Game Record の指し手を再生した dataset は、自己対戦から作った dataset と一致する
void test_game_record_matches_self_play() {
    const SelfPlayConfig config{10, 3, 11, SelfPlayPolicy::Random, SelfPlayPolicy::Random};
    const auto records = generate_misere_games(config);

    std::vector<GameRecord> game_records;
    for (std::size_t i = 0; i < records.size(); ++i) {
        game_records.push_back(to_game_record(records[i], "selfplay:" + std::to_string(11 + i)));
    }

    const DatasetRecipe self_recipe = self_play_recipe(3, 11);
    DatasetRecipe record_recipe = self_recipe;
    record_recipe.source = LightweightSource::GameRecord;

    const auto from_self = build_lightweight_dataset(self_recipe);
    const auto from_records = build_lightweight_dataset(record_recipe, game_records);
    KADOKA_REQUIRE(dataset_fingerprint(from_self) == dataset_fingerprint(from_records));
    KADOKA_REQUIRE(from_self.size() == from_records.size());

    // 件数が違う、または自己対戦の Recipe に棋譜を渡すのは拒否する
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(record_recipe, {game_records.front()});
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(self_recipe, game_records);
    }));
}

// #312: 棋譜の盤面が 10 でない、または途中で終わっている棋譜は拒否する
// #187: benchmark corpus の局面（盤・手番）や識別子を含む入力は Recipe が拒否する。含まなければ結果は変わらない
kadoka::othello::benchmark::BenchmarkEntry benchmark_entry(
    const std::string& id,
    std::size_t size,
    const std::vector<Cell>& cells,
    Player side) {
    kadoka::othello::benchmark::BenchmarkEntry entry;
    entry.id = id;
    entry.board = Board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            entry.board.set(Position{r, c}, cells[r * size + c]);
        }
    }
    entry.side = side;
    return entry;
}

void test_benchmark_positions_are_excluded() {
    const SelfPlayConfig config{10, 3, 11, SelfPlayPolicy::Random, SelfPlayPolicy::Random};
    const auto records = generate_misere_games(config);
    const DatasetRecipe self_recipe = self_play_recipe(3, 11);
    const std::string baseline = dataset_fingerprint(build_lightweight_dataset(self_recipe));

    // 全ての局は同じ開始局面から始まるので、先頭の局面は benchmark の局面として確実に入力に含まれる
    const std::vector<Cell> opening = records[0].positions[0].cells;
    const Player opening_side = records[0].positions[0].side_to_move;

    // 無関係な benchmark（盤の 1 マスが違う局面・同じ盤で手番が違う局面）は除外しない
    std::vector<Cell> changed = opening;
    changed[0] = Cell::Black;
    const auto unrelated = make_benchmark_exclusion({
        benchmark_entry("bench-10x10-changed", 10, changed, opening_side),
        benchmark_entry("bench-10x10-other-side", 10, opening,
                        opening_side == Player::Black ? Player::White : Player::Black),
    });
    KADOKA_REQUIRE(dataset_fingerprint(build_lightweight_dataset(self_recipe, {}, unrelated)) == baseline);
    KADOKA_REQUIRE(dataset_fingerprint(build_lightweight_dataset(self_recipe, {}, BenchmarkExclusion{})) == baseline);

    // 盤と手番が一致する benchmark の局面が入っていれば拒否する（識別子が違っても盤の一致で拒否する）
    const auto by_board = make_benchmark_exclusion({
        benchmark_entry("bench-10x10-opening", 10, opening, opening_side),
    });
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(self_recipe, {}, by_board);
    }));

    // benchmark の識別子が対局の識別子（selfplay:seed + 局の番号）と一致すれば拒否する
    const auto by_id = make_benchmark_exclusion({
        benchmark_entry("selfplay:11", 10, changed, opening_side),
    });
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(self_recipe, {}, by_id);
    }));

    // 棋譜の由来でも同じ規則で拒否する。無関係な除外なら、棋譜の由来の結果は自己対戦と一致したまま
    std::vector<GameRecord> game_records;
    for (std::size_t i = 0; i < records.size(); ++i) {
        game_records.push_back(to_game_record(records[i], "selfplay:" + std::to_string(11 + i)));
    }
    DatasetRecipe record_recipe = self_recipe;
    record_recipe.source = LightweightSource::GameRecord;
    KADOKA_REQUIRE(dataset_fingerprint(build_lightweight_dataset(record_recipe, game_records, unrelated)) == baseline);
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(record_recipe, game_records, by_board);
    }));
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        build_lightweight_dataset(record_recipe, game_records,
                                  make_benchmark_exclusion({benchmark_entry("selfplay:12", 10, changed, opening_side)}));
    }));
}

void test_game_record_rejections() {
    const SelfPlayConfig config{10, 1, 21, SelfPlayPolicy::Random, SelfPlayPolicy::Random};
    const auto records = generate_misere_games(config);

    GameRecord eight = to_game_record(records.front(), "selfplay:21");
    eight.board_states.front().state.board_size = 8;
    KADOKA_REQUIRE(throws_invalid_argument([&] { replay_game_record(eight, 0); }));

    GameRecord unfinished = to_game_record(records.front(), "selfplay:21");
    unfinished.aux_events.pop_back();
    KADOKA_REQUIRE(throws_invalid_argument([&] { replay_game_record(unfinished, 0); }));

    GameRecord wrong_actor = to_game_record(records.front(), "selfplay:21");
    wrong_actor.aux_events.front().actor = Player::White;
    KADOKA_REQUIRE(throws_invalid_argument([&] { replay_game_record(wrong_actor, 0); }));
}

}  // namespace

// 由来の検査（#316）: 8x8 の祖先の混入、train/validation の祖先の重なり、循環・親の欠落を拒否する
void test_lineage_rejects_contamination() {
    using misere::DatasetLineageNode;
    const auto expect_throw = [](const auto& fn, const char* code) {
        bool threw = false;
        try {
            fn();
        } catch (const std::invalid_argument& error) {
            threw = std::string(error.what()).find(code) != std::string::npos;
        }
        KADOKA_REQUIRE(threw);
    };

    // 10x10 の raw → 派生 → 派生の連鎖は通る
    const std::vector<DatasetLineageNode> clean = {
        {"raw10", 10, {}, {"g1", "g2"}},
        {"derived10", 10, {"raw10"}, {}},
        {"derived10b", 10, {"derived10"}, {}},
    };
    misere::validate_lineage_board_sizes(clean, "derived10b", 10);

    // 祖先に 8x8 が混じれば拒否する（派生 Dataset 自体は 10 でも）
    const std::vector<DatasetLineageNode> mixed = {
        {"raw8", 8, {}, {"g8"}},
        {"raw10", 10, {}, {"g1"}},
        {"relabel10", 10, {"raw8", "raw10"}, {}},
    };
    expect_throw([&] { misere::validate_lineage_board_sizes(mixed, "relabel10", 10); }, "dataset.board_size_mismatch");

    // 親が無い・循環は拒否する
    const std::vector<DatasetLineageNode> missing = {{"d", 10, {"nope"}, {}}};
    expect_throw([&] { misere::validate_lineage_board_sizes(missing, "d", 10); }, "dataset.lineage_missing");
    const std::vector<DatasetLineageNode> cyclic = {{"a", 10, {"b"}, {}}, {"b", 10, {"a"}, {}}};
    expect_throw([&] { misere::validate_lineage_board_sizes(cyclic, "a", 10); }, "dataset.lineage_cycle");

    // train と validation が同じ raw 対局の祖先を持てば拒否、別なら通る
    const std::vector<DatasetLineageNode> overlap = {
        {"raw", 10, {}, {"g1", "g2"}},
        {"train", 10, {"raw"}, {}},
        {"validation", 10, {}, {"g2"}},
    };
    expect_throw([&] { misere::validate_split_ancestry_disjoint(overlap, "train", "validation"); },
                 "dataset.split_ancestor_overlap");
    const std::vector<DatasetLineageNode> disjoint = {
        {"raw", 10, {}, {"g1"}},
        {"train", 10, {"raw"}, {}},
        {"validation", 10, {}, {"g9"}},
    };
    misere::validate_split_ancestry_disjoint(disjoint, "train", "validation");
}

int main() {
    try {
        test_recipe_json_and_hash();
        test_lineage_rejects_contamination();
        test_rejects_non_10x10_and_bad_declarations();
        test_self_play_dataset_is_deterministic();
        test_split_is_by_game();
        test_mismatch_is_rejected();
        test_synthetic_position_targets();
        test_game_record_matches_self_play();
        test_game_record_rejections();
        test_benchmark_positions_are_excluded();
    } catch (const std::exception& error) {
        std::cerr << "misere dataset recipe tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "misere dataset recipe tests passed\n";
    return 0;
}
