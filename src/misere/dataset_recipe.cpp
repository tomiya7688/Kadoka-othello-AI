#include "misere/dataset_recipe.hpp"

#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

#include "kadoka_othello/benchmark_corpus.hpp"
#include "kadoka_othello/game.hpp"
#include "kadoka_othello/sha256.hpp"
#include "kadoka_othello/board_size.hpp"
#include "misere/learner.hpp"

namespace kadoka::othello::misere {
namespace {

/*
{
  "責務": { "policy_name": "自己対戦の方策を Recipe の書式の文字列にする" },
  "引数": { "policy": "方策" },
  "戻り値": { "string": "random または baseline_greedy" }
}
*/
std::string policy_name(SelfPlayPolicy policy) {
    return policy == SelfPlayPolicy::Random ? "random" : "baseline_greedy";
}

/*
{
  "責務": { "is_safe_identifier": "文字列が英数字と . _ - だけでできているかを判定する" },
  "処理": ["空でなく、すべての文字が英数字・. _ - のいずれかなら真"],
  "引数": { "text": "判定する文字列" },
  "戻り値": { "bool": "使える識別子なら true" }
}
*/
bool is_safe_identifier(const std::string& text) {
    if (text.empty()) return false;
    for (const char ch : text) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

/*
{
  "責務": { "format_number": "数値を、同じ入力なら同じ文字列になる固定の書式にする（%.17g）" },
  "引数": { "value": "書式にする値" },
  "戻り値": { "string": "数値の文字列" }
}
*/
std::string format_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/*
{
  "責務": { "board_from_cells": "マスの並び（行優先）から盤面を復元する" },
  "引数": {
    "size": "盤面の一辺",
    "cells": "マスの並び（行優先）"
  },
  "戻り値": { "Board": "復元した盤面" },
  "エラー": { "std::invalid_argument": "マスの数が一辺の二乗と一致しない時" }
}
*/
Board board_from_cells(std::size_t size, const std::vector<Cell>& cells) {
    if (cells.size() != square_cell_count(size)) {
        throw std::invalid_argument("cell count does not match the board size");
    }
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            board.set(Position{r, c}, cells[r * size + c]);
        }
    }
    return board;
}

/*
{
  "責務": { "snapshot_cells": "盤面のマスを行優先の列にする" },
  "引数": { "board": "対象の盤面" },
  "戻り値": { "vector": "マスの並び（行優先）" }
}
*/
std::vector<Cell> snapshot_cells(const Board& board) {
    std::vector<Cell> cells;
    cells.reserve(board.size() * board.size());
    for (std::size_t r = 0; r < board.size(); ++r) {
        for (std::size_t c = 0; c < board.size(); ++c) {
            cells.push_back(board.at(Position{r, c}));
        }
    }
    return cells;
}

/*
{
  "責務": { "position_key": "盤サイズ・手番・盤面を、比べられる 1 つの文字列にする（#187）" },
  "処理": ["盤サイズ・手番（B か W）・マスの並び（. 空き・B 黒・W 白）を順に連結する"],
  "引数": {
    "size": "盤面の一辺",
    "cells": "マスの並び（行優先）",
    "side": "手番"
  },
  "戻り値": { "string": "局面の識別用の文字列" },
  "副作用": "なし"
}
*/
std::string position_key(std::size_t size, const std::vector<Cell>& cells, Player side) {
    std::string key = std::to_string(size) + (side == Player::Black ? ":B:" : ":W:");
    key.reserve(key.size() + cells.size());
    for (const Cell cell : cells) {
        key.push_back(cell == Cell::Black ? 'B' : (cell == Cell::White ? 'W' : '.'));
    }
    return key;
}

/*
{
  "責務": { "self_play_game_key": "自己対戦の局の識別子（selfplay:seed+局の番号）を作る" },
  "引数": {
    "recipe": "自己対戦の Recipe",
    "index": "局の番号（0 始まり）"
  },
  "戻り値": { "string": "局の識別子" },
  "副作用": "なし"
}
*/
std::string self_play_game_key(const DatasetRecipe& recipe, std::size_t index) {
    return "selfplay:" + std::to_string(recipe.seed + index);
}

/*
{
  "責務": { "build_self_play_samples": "自己対戦の記録を、局ごとの game_key 付きの軽量サンプルにする" },
  "引数": {
    "recipe": "検査済みの Recipe（自己対戦の由来）",
    "records": "generate_misere_games の出力"
  },
  "戻り値": { "vector": "局順・局面順の軽量サンプル" },
  "副作用": "なし"
}
*/
std::vector<LightweightSample> build_self_play_samples(
    const DatasetRecipe& recipe,
    const std::vector<MisereGameRecord>& records) {
    std::vector<LightweightSample> samples;
    for (std::size_t i = 0; i < records.size(); ++i) {
        const std::string game_key = self_play_game_key(recipe, i);
        auto game_samples = build_samples_from_record(records[i], game_key);
        samples.insert(samples.end(), game_samples.begin(), game_samples.end());
    }
    return samples;
}

}  // namespace

/*
{
  "責務": { "make_benchmark_exclusion": "benchmark corpus の局面から、学習の入力から外す除外の集合を作る（#187）" },
  "処理": [
    "各局面の識別子を ids に入れる",
    "各局面の盤サイズ・手番・盤面を position_keys の書式にして入れる"
  ],
  "引数": { "entries": "benchmark corpus の局面一覧（DataRole::Benchmark）" },
  "戻り値": { "BenchmarkExclusion": "除外の集合" },
  "副作用": "なし"
}
*/
BenchmarkExclusion make_benchmark_exclusion(const std::vector<benchmark::BenchmarkEntry>& entries) {
    BenchmarkExclusion exclusion;
    for (const benchmark::BenchmarkEntry& entry : entries) {
        exclusion.ids.insert(entry.id);
        exclusion.position_keys.insert(
            position_key(entry.board.size(), snapshot_cells(entry.board), entry.side));
    }
    return exclusion;
}

/*
{
  "責務": { "validate_no_benchmark_positions": "1 局の記録に benchmark の局面や識別子が無いかを検査する（#187）" },
  "処理": [
    "game_key が除外の ids に含まれれば拒否する",
    "記録の各局面（盤サイズ・手番・盤面）が position_keys に含まれれば拒否する（盤の一致で判定する）"
  ],
  "引数": {
    "record": "検査する 1 局の記録",
    "game_key": "その局の識別子",
    "exclusion": "除外の集合"
  },
  "戻り値": { "なし": "" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "benchmark の識別子または局面が含まれる時" }
}
*/
void validate_no_benchmark_positions(
    const MisereGameRecord& record,
    const std::string& game_key,
    const BenchmarkExclusion& exclusion) {
    // 除外が空なら検査する材料が無いので、既存の挙動（除外なし）と同じに進める
    if (exclusion.ids.empty() && exclusion.position_keys.empty()) return;

    if (exclusion.ids.count(game_key) != 0) {
        throw std::invalid_argument("dataset.benchmark_leak: game key " + game_key + " is a benchmark id");
    }
    for (std::size_t i = 0; i < record.positions.size(); ++i) {
        const PositionSample& position = record.positions[i];
        const std::string key = position_key(record.provenance.board_size, position.cells, position.side_to_move);
        if (exclusion.position_keys.count(key) != 0) {
            throw std::invalid_argument(
                "dataset.benchmark_leak: position " + std::to_string(i) + " of " + game_key +
                " matches a benchmark position");
        }
    }
}

std::string lightweight_source_name(LightweightSource source) {
    return source == LightweightSource::SelfPlay ? "self_play" : "game_record";
}

std::string split_label_name(SplitLabel split) {
    return split == SplitLabel::Train ? "train" : "holdout";
}

SplitLabel split_for_game_index(std::size_t game_index) {
    Provenance provenance;
    provenance.game_index = game_index;
    return is_holdout_game(provenance) ? SplitLabel::Holdout : SplitLabel::Train;
}

void validate_recipe(const DatasetRecipe& recipe) {
    // 6x6・8x8 は #312 の対象外。混ざる前に拒否する
    if (recipe.board_size != kLightweightBoardSize) {
        throw std::invalid_argument("lightweight recipe accepts only board_size 10");
    }
    if (recipe.feature_version != kLightweightFeatureVersion) {
        throw std::invalid_argument("unknown feature_version in lightweight recipe");
    }
    if (recipe.split_rule != kLightweightSplitRule) {
        throw std::invalid_argument("unknown split_rule in lightweight recipe");
    }
    if (!is_safe_identifier(recipe.recipe_id)) {
        throw std::invalid_argument("recipe_id must contain only [A-Za-z0-9._-]");
    }
    if (recipe.games == 0) {
        throw std::invalid_argument("lightweight recipe needs at least one game");
    }
}

std::string dataset_recipe_to_json(const DatasetRecipe& recipe) {
    validate_recipe(recipe);
    // キーの順序を固定し、同じ Recipe から同じ文字列を作る
    std::string json = "{";
    json += "\"format\":\"" + std::string(kLightweightRecipeFormat) + "\",";
    json += "\"recipe_id\":\"" + recipe.recipe_id + "\",";
    json += "\"board_size\":" + std::to_string(recipe.board_size) + ",";
    json += "\"feature_version\":\"" + recipe.feature_version + "\",";
    json += "\"split_rule\":\"" + recipe.split_rule + "\",";
    json += "\"holdout_modulus\":" + std::to_string(kHoldoutModulus) + ",";
    json += "\"source\":\"" + lightweight_source_name(recipe.source) + "\",";
    json += "\"seed\":" + std::to_string(recipe.seed) + ",";
    json += "\"games\":" + std::to_string(recipe.games) + ",";
    json += "\"policy_black\":\"" + policy_name(recipe.policy_black) + "\",";
    json += "\"policy_white\":\"" + policy_name(recipe.policy_white) + "\"";
    json += "}";
    return json;
}

std::string recipe_hash(const DatasetRecipe& recipe) {
    return sha256_hex(dataset_recipe_to_json(recipe));
}

void verify_recipe_hash(const DatasetRecipe& recipe, const std::string& expected_hash) {
    if (recipe_hash(recipe) != expected_hash) {
        throw std::invalid_argument("lightweight recipe hash does not match the saved hash");
    }
}

MisereGameRecord replay_game_record(const GameRecord& record, std::size_t game_index) {
    if (record.game_id.empty()) {
        throw std::invalid_argument("game record needs a game_id");
    }
    if (record.board_states.empty()) {
        throw std::invalid_argument("game record has no board state");
    }
    const std::size_t board_size = record.board_states.front().state.board_size;
    if (board_size != kLightweightBoardSize) {
        throw std::invalid_argument("game record is not board_size 10");
    }

    // 記録の指し手は標準規則でも負けオセロでも同じ合法性で通るため、負けオセロの規則で再生する
    const RulesetIdentity rules{GameVariant::Misere, 1};
    Game game(board_size, rules);

    MisereGameRecord out;
    out.provenance = Provenance{0, SelfPlayPolicy::Random, board_size, rules.rules_version, game_index};

    for (const GameAuxRecord& event : record.aux_events) {
        if (!event.action.has_value()) continue;
        // 受理されなかった事象は盤面を変えないので読み飛ばす
        if (event.result.has_value() && event.result->status != "accepted") continue;

        if (event.action->type == GameAuxActionType::Move) {
            if (!is_move_event_type(event.event_type) || !event.action->move.has_value()) continue;
            if (game.status() != GameStatus::Playing) {
                throw std::invalid_argument("game record continues after the game finished");
            }
            const Player side = game.current_player();
            if (event.actor.has_value() && *event.actor != side) {
                throw std::invalid_argument("game record actor does not match the side to move");
            }
            const Position action = *event.action->move;

            PositionSample sample;
            sample.cells = snapshot_cells(game.board());
            sample.side_to_move = side;
            sample.ply = game.ply();
            sample.action = action;
            out.positions.push_back(std::move(sample));
            if (!game.play(action)) {
                throw std::invalid_argument("game record contains an illegal move");
            }
        } else {
            if (game.status() != GameStatus::Playing) {
                throw std::invalid_argument("game record continues after the game finished");
            }
            if (!game.legal_moves().empty()) {
                throw std::invalid_argument("game record passes while a legal move exists");
            }
            PositionSample sample;
            sample.cells = snapshot_cells(game.board());
            sample.side_to_move = game.current_player();
            sample.ply = game.ply();
            sample.pass_forced = true;
            out.positions.push_back(std::move(sample));
            ++out.pass_count;
            if (!game.pass()) {
                throw std::invalid_argument("game record pass was rejected");
            }
        }
    }

    const auto result = game.result();
    if (!result.has_value()) {
        throw std::invalid_argument("game record does not reach the end of the game");
    }
    out.result = *result;
    return out;
}

std::vector<LightweightSample> build_samples_from_record(
    const MisereGameRecord& record,
    const std::string& game_key) {
    if (game_key.empty()) {
        throw std::invalid_argument("game_key must not be empty");
    }
    if (record.provenance.board_size != kLightweightBoardSize) {
        throw std::invalid_argument("lightweight samples accept only board_size 10");
    }

    // 目的値は既存の変換（build_training_samples）と同じ規則で作り、位置を揃える
    const std::vector<TrainingSample> targets = build_training_samples(record);
    const std::size_t game_index = record.provenance.game_index;
    const SplitLabel split = split_for_game_index(game_index);

    std::vector<LightweightSample> samples;
    samples.reserve(record.positions.size());
    for (std::size_t i = 0; i < record.positions.size(); ++i) {
        const PositionSample& position = record.positions[i];
        const Board board = board_from_cells(record.provenance.board_size, position.cells);

        LightweightSample sample;
        // 手数はパスで増えないことがあるため、局面の順番を識別子に使う
        sample.sample_id = game_key + "#" + std::to_string(i);
        sample.game_key = game_key;
        sample.game_index = game_index;
        sample.board_size = record.provenance.board_size;
        sample.split = split;
        sample.ply = position.ply;
        sample.side_to_move = position.side_to_move;
        sample.pass_forced = position.pass_forced;
        sample.phase = phase_index(board);
        sample.features = extract_features(board, position.side_to_move);
        sample.wdl = targets[i].wdl;
        sample.disc_diff_target = targets[i].disc_diff_target;
        samples.push_back(std::move(sample));
    }
    return samples;
}

std::vector<LightweightSample> build_lightweight_dataset(
    const DatasetRecipe& recipe,
    const std::vector<GameRecord>& records,
    const BenchmarkExclusion& exclusion) {
    validate_recipe(recipe);

    std::vector<LightweightSample> samples;
    if (recipe.source == LightweightSource::SelfPlay) {
        if (!records.empty()) {
            throw std::invalid_argument("self_play recipe must not receive game records");
        }
        SelfPlayConfig config;
        config.board_size = recipe.board_size;
        config.games = recipe.games;
        config.base_seed = recipe.seed;
        config.policy_black = recipe.policy_black;
        config.policy_white = recipe.policy_white;
        const std::vector<MisereGameRecord> generated = generate_misere_games(config);
        for (std::size_t i = 0; i < generated.size(); ++i) {
            validate_no_benchmark_positions(generated[i], self_play_game_key(recipe, i), exclusion);
        }
        samples = build_self_play_samples(recipe, generated);
    } else {
        if (records.size() != recipe.games) {
            throw std::invalid_argument("game record count does not match recipe games");
        }
        for (std::size_t i = 0; i < records.size(); ++i) {
            const MisereGameRecord replayed = replay_game_record(records[i], i);
            validate_no_benchmark_positions(replayed, records[i].game_id, exclusion);
            auto game_samples = build_samples_from_record(replayed, records[i].game_id);
            samples.insert(samples.end(), game_samples.begin(), game_samples.end());
        }
    }

    validate_samples_against_recipe(recipe, samples);
    return samples;
}

void validate_samples_against_recipe(
    const DatasetRecipe& recipe,
    const std::vector<LightweightSample>& samples) {
    validate_recipe(recipe);
    if (samples.empty()) {
        throw std::invalid_argument("lightweight dataset is empty");
    }

    std::set<std::string> sample_ids;
    std::set<std::size_t> game_indices;
    for (const LightweightSample& sample : samples) {
        if (sample.board_size != recipe.board_size) {
            throw std::invalid_argument("sample board_size does not match the recipe (mixed sizes)");
        }
        if (sample.game_key.empty()) {
            throw std::invalid_argument("sample game_key must not be empty");
        }
        if (!sample_ids.insert(sample.sample_id).second) {
            throw std::invalid_argument("duplicate sample_id in lightweight dataset");
        }
        if (sample.split != split_for_game_index(sample.game_index)) {
            throw std::invalid_argument("sample split does not match the split rule");
        }
        if (sample.phase >= kPhaseCount) {
            throw std::invalid_argument("sample phase is out of range");
        }
        if (sample.wdl < -1 || sample.wdl > 1) {
            throw std::invalid_argument("sample wdl is out of range");
        }
        if (!std::isfinite(sample.disc_diff_target) || std::abs(sample.disc_diff_target) > 1.0) {
            throw std::invalid_argument("sample disc_diff_target is not finite or out of range");
        }
        for (const double value : sample.features.values) {
            if (!std::isfinite(value)) {
                throw std::invalid_argument("sample feature is not finite");
            }
        }
        game_indices.insert(sample.game_index);
    }

    // 宣言した対局数と実際の対局数が一致しなければ、欠けか混入がある
    if (game_indices.size() != recipe.games) {
        throw std::invalid_argument("number of games does not match the recipe");
    }
}

std::string dataset_fingerprint(const std::vector<LightweightSample>& samples) {
    std::string text;
    for (const LightweightSample& sample : samples) {
        text += sample.sample_id + '\t';
        text += sample.game_key + '\t';
        text += std::to_string(sample.game_index) + '\t';
        text += std::to_string(sample.board_size) + '\t';
        text += split_label_name(sample.split) + '\t';
        text += std::to_string(sample.ply) + '\t';
        text += (sample.side_to_move == Player::Black ? "B" : "W");
        text += sample.pass_forced ? "\tP\t" : "\tN\t";
        text += std::to_string(sample.phase) + '\t';
        text += std::to_string(sample.wdl) + '\t';
        text += format_number(sample.disc_diff_target);
        for (const double value : sample.features.values) {
            text += '\t';
            text += format_number(value);
        }
        text += '\n';
    }
    return sha256_hex(text);
}

namespace {

/*
{
  "責務": { "find_lineage_node": "由来の一覧から dataset_id の Dataset を引く（#316）" },
  "引数": { "nodes": "由来の一覧", "dataset_id": "引く Dataset の識別子" },
  "戻り値": { "DatasetLineageNode": "見つけた Dataset（参照）" },
  "エラー": { "std::invalid_argument": "無い時（dataset.lineage_missing）" }
}
*/
const DatasetLineageNode& find_lineage_node(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& dataset_id) {
    for (const DatasetLineageNode& node : nodes) {
        if (node.dataset_id == dataset_id) {
            return node;
        }
    }
    throw std::invalid_argument("dataset.lineage_missing: 由来が無い Dataset: " + dataset_id);
}

/*
{
  "責務": { "collect_ancestors": "Dataset とその祖先を深さ優先で訪れ、一覧に集める（#316）" },
  "処理": [
    "今の経路（path）に同じ識別子があれば循環として拒否する",
    "訪れ済み（visited）の Dataset は再び訪れない",
    "親を順に再帰して訪れる"
  ],
  "引数": {
    "nodes": "由来の一覧",
    "dataset_id": "起点の Dataset の識別子",
    "path": "今の経路の識別子（循環の検出）",
    "visited": "訪れ済みの識別子",
    "out": "訪れた Dataset を追加する先"
  },
  "副作用": "path・visited・out を書き換える",
  "エラー": { "std::invalid_argument": "循環・親の欠落の時" }
}
*/
void collect_ancestors(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& dataset_id,
    std::set<std::string>& path,
    std::set<std::string>& visited,
    std::vector<const DatasetLineageNode*>& out) {
    if (path.count(dataset_id) != 0) {
        throw std::invalid_argument("dataset.lineage_cycle: 由来が循環している: " + dataset_id);
    }
    if (visited.count(dataset_id) != 0) {
        return;
    }
    const DatasetLineageNode& node = find_lineage_node(nodes, dataset_id);
    visited.insert(dataset_id);
    out.push_back(&node);
    path.insert(dataset_id);
    for (const std::string& parent : node.parent_ids) {
        collect_ancestors(nodes, parent, path, visited, out);
    }
    path.erase(dataset_id);
}

}  // namespace

void validate_lineage_board_sizes(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& dataset_id,
    std::size_t expected_board_size) {
    std::set<std::string> path;
    std::set<std::string> visited;
    std::vector<const DatasetLineageNode*> ancestors;
    collect_ancestors(nodes, dataset_id, path, visited, ancestors);
    for (const DatasetLineageNode* node : ancestors) {
        if (node->board_size != expected_board_size) {
            throw std::invalid_argument(
                "dataset.board_size_mismatch: 祖先 " + node->dataset_id + " の盤面は " +
                std::to_string(node->board_size) + "（期待は " + std::to_string(expected_board_size) + "）");
        }
    }
}

void validate_split_ancestry_disjoint(
    const std::vector<DatasetLineageNode>& nodes,
    const std::string& train_id,
    const std::string& validation_id) {
    // 両側の祖先を含めた raw Game Record の集合を作る
    const auto raw_keys_of = [&nodes](const std::string& dataset_id) {
        std::set<std::string> path;
        std::set<std::string> visited;
        std::vector<const DatasetLineageNode*> ancestors;
        collect_ancestors(nodes, dataset_id, path, visited, ancestors);
        std::set<std::string> keys;
        for (const DatasetLineageNode* node : ancestors) {
            keys.insert(node->raw_game_keys.begin(), node->raw_game_keys.end());
        }
        return keys;
    };
    const std::set<std::string> train_keys = raw_keys_of(train_id);
    const std::set<std::string> validation_keys = raw_keys_of(validation_id);
    for (const std::string& key : validation_keys) {
        if (train_keys.count(key) != 0) {
            throw std::invalid_argument(
                "dataset.split_ancestor_overlap: train と validation が同じ raw Game Record を共有: " + key);
        }
    }
}

}  // namespace kadoka::othello::misere
