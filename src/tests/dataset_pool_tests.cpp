#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_set>
#include <vector>

#include "kadoka_othello/dataset_pool.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

DatasetEntry make_entry(
    std::string dataset_id,
    DatasetUsage usage,
    std::size_t board_size,
    std::vector<std::string> game_ids) {
    DatasetEntry entry;
    entry.dataset_id = std::move(dataset_id);
    entry.usage = usage;
    entry.provenance.source_type = "league";
    entry.provenance.board_size = board_size;
    entry.provenance.generator_model =
        DatasetModelRef{"kadoka.generator", "1.2.3"};
    entry.provenance.opponent_model =
        DatasetModelRef{"kadoka.opponent", "2.0.0"};
    entry.provenance.search_config = "depth=7;nodes=10000";
    entry.provenance.relabel_history = {"initial-label"};
    entry.provenance.created_at = "2026-09-20T00:00:00Z";
    entry.provenance.license = "MIT";
    entry.provenance.game_ids = std::move(game_ids);
    entry.tags = {"league"};
    entry.artifacts = {
        "board-state.jsonl",
        "game-aux.jsonl",
    };
    return entry;
}

template <typename Callable>
bool throws_invalid_argument(const Callable& callable) {
    try {
        callable();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

void test_dataset_id() {
    const std::string first = generate_dataset_id();
    const std::string second = generate_dataset_id();
    KADOKA_REQUIRE(first.rfind("dataset-", 0) == 0);
    KADOKA_REQUIRE(first.size() == 34);
    KADOKA_REQUIRE(first != second);
}

void test_registry_round_trip_and_board_sizes() {
    DatasetRegistry registry;
    registry.register_dataset(make_entry(
        "league-6", DatasetUsage::Training, 6, {"game-6"}));
    registry.register_dataset(make_entry(
        "league-8", DatasetUsage::Training, 8, {"game-8"}));
    registry.register_dataset(make_entry(
        "league-10", DatasetUsage::Benchmark, 10, {"game-10"}));

    std::ostringstream output;
    write_dataset_registry_jsonl(registry, output);

    std::istringstream input(output.str());
    DatasetRegistry parsed = read_dataset_registry_jsonl(input);
    KADOKA_REQUIRE(parsed.entries().size() == 3);
    KADOKA_REQUIRE(parsed.find("league-6") != nullptr);
    KADOKA_REQUIRE(parsed.find("league-8") != nullptr);
    KADOKA_REQUIRE(parsed.find("league-10") != nullptr);
    KADOKA_REQUIRE(
        parsed.find("league-10")->usage == DatasetUsage::Benchmark);
    KADOKA_REQUIRE(
        parsed.find("league-8")->provenance.generator_model->model_version ==
        "1.2.3");

    KADOKA_REQUIRE(throws_invalid_argument([&] {
        parsed.register_dataset(make_entry(
            "league-8", DatasetUsage::Training, 8, {"another-game"}));
    }));
}

void test_derived_dataset() {
    const DatasetEntry parent = make_entry(
        "raw-league",
        DatasetUsage::Training,
        8,
        {"game-a", "game-b", "game-c"});

    const DatasetEntry derived = derive_dataset(
        parent,
        "opening-only",
        "opening_only",
        DatasetUsage::Training,
        "2026-09-20T01:00:00Z",
        {"game-a", "game-c"});

    KADOKA_REQUIRE(derived.dataset_id == "opening-only");
    KADOKA_REQUIRE(derived.provenance.source_type == "derived");
    KADOKA_REQUIRE(
        derived.provenance.parent_dataset ==
        std::optional<std::string>{"raw-league"});
    KADOKA_REQUIRE(derived.provenance.board_size == 8);
    KADOKA_REQUIRE(
        derived.provenance.created_at == "2026-09-20T01:00:00Z");
    KADOKA_REQUIRE(derived.provenance.game_ids.size() == 2);
    KADOKA_REQUIRE(derived.tags.back() == "opening_only");

    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(derive_dataset(
            parent,
            "bad-derived",
            "endgame_only",
            DatasetUsage::Training,
            "2026-09-20T02:00:00Z",
            {"not-in-parent"}));
    }));
}

void test_provenance_parent_validation() {
    DatasetRegistry missing_parent;
    DatasetEntry orphan = make_entry(
        "orphan",
        DatasetUsage::Training,
        8,
        {"game-a"});
    orphan.provenance.source_type = "derived";
    orphan.provenance.parent_dataset = "missing";
    missing_parent.register_dataset(orphan);
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        missing_parent.validate();
    }));

    DatasetRegistry cycle;
    DatasetEntry first = make_entry(
        "cycle-a",
        DatasetUsage::Training,
        8,
        {"game-cycle"});
    DatasetEntry second = make_entry(
        "cycle-b",
        DatasetUsage::Training,
        8,
        {"game-cycle"});
    first.provenance.source_type = "derived";
    second.provenance.source_type = "derived";
    first.provenance.parent_dataset = "cycle-b";
    second.provenance.parent_dataset = "cycle-a";
    cycle.register_dataset(first);
    cycle.register_dataset(second);
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        cycle.validate();
    }));
}

void test_large_subset_validation_is_linear() {
    // 10万件規模でも子ごとの親線形走査をしないことを、完走時間で確かめる
    constexpr std::size_t kGameCount = 100000;
    std::vector<std::string> parent_games;
    parent_games.reserve(kGameCount);
    for (std::size_t i = 0; i < kGameCount; ++i) {
        parent_games.push_back("game-" + std::to_string(i));
    }

    DatasetRegistry registry;
    registry.register_dataset(make_entry(
        "large-raw",
        DatasetUsage::Training,
        8,
        parent_games));

    // 全件を子へ入れても、親の部分集合として受理される
    DatasetEntry child = make_entry(
        "large-child",
        DatasetUsage::Training,
        8,
        parent_games);
    child.provenance.source_type = "derived";
    child.provenance.parent_dataset = "large-raw";
    registry.register_dataset(child);
    registry.validate();

    const DatasetEntry derived = derive_dataset(
        registry.entries().front(),
        "large-derived",
        "large_subset",
        DatasetUsage::Training,
        "2026-09-20T03:00:00Z",
        parent_games);
    KADOKA_REQUIRE(derived.provenance.game_ids.size() == kGameCount);

    // 末尾に親に無いgame_idを1件混ぜると、従来どおり拒否される
    DatasetRegistry rejected;
    rejected.register_dataset(make_entry(
        "large-raw",
        DatasetUsage::Training,
        8,
        parent_games));
    DatasetEntry bad_child = make_entry(
        "large-bad-child",
        DatasetUsage::Training,
        8,
        parent_games);
    bad_child.provenance.game_ids.back() = "game-unknown";
    bad_child.provenance.source_type = "derived";
    bad_child.provenance.parent_dataset = "large-raw";
    rejected.register_dataset(bad_child);
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        rejected.validate();
    }));

    std::vector<std::string> bad_ids = parent_games;
    bad_ids.back() = "game-unknown";
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(derive_dataset(
            registry.entries().front(),
            "large-bad-derived",
            "large_subset",
            DatasetUsage::Training,
            "2026-09-20T04:00:00Z",
            bad_ids));
    }));
}

void test_recipe_dedup_and_usage_separation() {
    DatasetRegistry registry;
    const DatasetEntry raw = make_entry(
        "raw",
        DatasetUsage::Training,
        8,
        {"game-a", "game-b"});
    const DatasetEntry derived = derive_dataset(
        raw,
        "derived",
        "uncertain_positions",
        DatasetUsage::Training,
        "2026-09-20T01:00:00Z",
        {"game-b"});
    registry.register_dataset(raw);
    registry.register_dataset(derived);
    registry.register_dataset(make_entry(
        "fixed-validation",
        DatasetUsage::Validation,
        8,
        {"game-v"}));

    DatasetRecipe recipe;
    recipe.recipe_id = "recipe-eval-standard-v1";
    recipe.model_id = "eval_ml_standard";
    recipe.usage = DatasetUsage::Training;
    recipe.datasets = {
        {"derived", 0.25},
        {"raw", 0.75},
    };

    const ResolvedDatasetRecipe resolved = registry.resolve(recipe);
    KADOKA_REQUIRE(resolved.datasets.size() == 2);
    KADOKA_REQUIRE(resolved.unique_game_count == 2);
    KADOKA_REQUIRE(resolved.datasets[0].game_ids.size() == 1);
    KADOKA_REQUIRE(resolved.datasets[0].game_ids[0] == "game-b");
    KADOKA_REQUIRE(resolved.datasets[1].game_ids.size() == 1);
    KADOKA_REQUIRE(resolved.datasets[1].game_ids[0] == "game-a");
    KADOKA_REQUIRE(
        std::abs(
            resolved.datasets[0].ratio +
            resolved.datasets[1].ratio - 1.0) < 1e-12);

    std::unordered_set<std::string> unique_games;
    for (const auto& slice : resolved.datasets) {
        for (const auto& game_id : slice.game_ids) {
            KADOKA_REQUIRE(unique_games.insert(game_id).second);
        }
    }

    DatasetRecipe invalid = recipe;
    invalid.datasets = {{"fixed-validation", 1.0}};
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(registry.resolve(invalid));
    }));
}

void test_recipe_extreme_ratio_normalization() {
    DatasetRegistry registry;
    registry.register_dataset(make_entry(
        "ext-a",
        DatasetUsage::Training,
        8,
        {"ext-game-a"}));
    registry.register_dataset(make_entry(
        "ext-b",
        DatasetUsage::Training,
        8,
        {"ext-game-b"}));
    registry.register_dataset(make_entry(
        "ext-c",
        DatasetUsage::Training,
        8,
        {"ext-game-c"}));

    DatasetRecipe recipe;
    recipe.recipe_id = "recipe-extreme";
    recipe.model_id = "eval_ml_standard";
    recipe.usage = DatasetUsage::Training;

    // 合計すると+Infになる大きいfinite ratioでも、正規化は1へ収束する
    recipe.datasets = {
        {"ext-a", 1e308},
        {"ext-b", 1e308},
        {"ext-c", 1e308},
    };
    const ResolvedDatasetRecipe large = registry.resolve(recipe);
    KADOKA_REQUIRE(large.datasets.size() == 3);
    double large_total = 0.0;
    for (const auto& slice : large.datasets) {
        KADOKA_REQUIRE(std::isfinite(slice.ratio));
        KADOKA_REQUIRE(slice.ratio > 0.0);
        KADOKA_REQUIRE(std::abs(slice.ratio - 1.0 / 3.0) < 1e-12);
        large_total += slice.ratio;
    }
    KADOKA_REQUIRE(std::abs(large_total - 1.0) < 1e-9);

    // 差が極端で0へ潰れる比率は、silentに0にせず拒否する
    recipe.datasets = {
        {"ext-a", 1e300},
        {"ext-b", 1e-300},
    };
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(registry.resolve(recipe));
    }));

    // 差が大きくても0へ潰れない比率は、正で合計1のまま残る
    recipe.datasets = {
        {"ext-a", 1.0},
        {"ext-b", 1e-300},
    };
    const ResolvedDatasetRecipe skewed = registry.resolve(recipe);
    KADOKA_REQUIRE(skewed.datasets.size() == 2);
    KADOKA_REQUIRE(skewed.datasets[0].ratio > 0.0);
    KADOKA_REQUIRE(skewed.datasets[1].ratio > 0.0);
    KADOKA_REQUIRE(
        std::abs(
            skewed.datasets[0].ratio + skewed.datasets[1].ratio - 1.0) <
        1e-9);

    // 重複除去で除外されたsliceの巨大ratioは合計に入らない
    DatasetRegistry dedup;
    dedup.register_dataset(make_entry(
        "dup-raw",
        DatasetUsage::Training,
        8,
        {"dup-game-a", "dup-game-b"}));
    dedup.register_dataset(derive_dataset(
        dedup.entries()[0],
        "dup-derived",
        "uncertain_positions",
        DatasetUsage::Training,
        "2026-09-20T01:00:00Z",
        {"dup-game-b"}));
    DatasetRecipe dedup_recipe = recipe;
    dedup_recipe.datasets = {
        {"dup-raw", 1e308},
        {"dup-derived", 1e308},
    };
    const ResolvedDatasetRecipe deduped = dedup.resolve(dedup_recipe);
    KADOKA_REQUIRE(deduped.datasets.size() == 1);
    KADOKA_REQUIRE(deduped.datasets[0].ratio == 1.0);
    KADOKA_REQUIRE(deduped.unique_game_count == 2);

    // 不正な値（負・0・NaN・Inf）は拒否する
    const double invalid_values[] = {
        -1.0,
        0.0,
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::infinity(),
    };
    for (const double value : invalid_values) {
        DatasetRecipe invalid = recipe;
        invalid.datasets = {
            {"ext-a", value},
            {"ext-b", 1.0},
        };
        KADOKA_REQUIRE(throws_invalid_argument([&] {
            static_cast<void>(registry.resolve(invalid));
        }));
    }
}

void test_recipe_round_trip_and_model_metadata() {
    DatasetRecipe recipe;
    recipe.recipe_id = "recipe-1";
    recipe.model_id = "kadoka.eval_ml";
    recipe.usage = DatasetUsage::Training;
    recipe.datasets = {
        {"league-8", 0.6},
        {"exact-endgame", 0.4},
    };

    const std::string json = dataset_recipe_to_json(recipe);
    const DatasetRecipe parsed = parse_dataset_recipe_json(json);
    KADOKA_REQUIRE(parsed.recipe_id == recipe.recipe_id);
    KADOKA_REQUIRE(parsed.model_id == recipe.model_id);
    KADOKA_REQUIRE(parsed.datasets.size() == 2);
    KADOKA_REQUIRE(std::abs(parsed.datasets[0].ratio - 0.6) < 1e-12);

    const std::string metadata =
        "{\"format\":\"kadoka.ai_metadata.v1\","
        "\"model_id\":\"kadoka.eval_ml\","
        "\"model_name\":\"Eval ML\","
        "\"model_version\":\"1.0.0\","
        "\"architecture\":\"eval_ml\","
        "\"game\":\"othello\","
        "\"license\":\"MIT\"}";

    const std::string with_recipe =
        metadata_with_training_recipe(metadata, recipe);
    KADOKA_REQUIRE(
        with_recipe.find(
            "\"training_recipe\":{\"format\":\"kadoka.dataset_recipe.v1\"") !=
        std::string::npos);
    KADOKA_REQUIRE(
        with_recipe.find("\"recipe_id\":\"recipe-1\"") !=
        std::string::npos);

    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(
            metadata_with_training_recipe(with_recipe, recipe));
    }));

    DatasetRecipe wrong_model = recipe;
    wrong_model.model_id = "other.model";
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(
            metadata_with_training_recipe(metadata, wrong_model));
    }));

    DatasetRecipe validation_recipe = recipe;
    validation_recipe.usage = DatasetUsage::Validation;
    KADOKA_REQUIRE(throws_invalid_argument([&] {
        static_cast<void>(
            metadata_with_training_recipe(metadata, validation_recipe));
    }));
}

void test_entry_json_unknown_optional_field() {
    const DatasetEntry entry = make_entry(
        "raw-8",
        DatasetUsage::LeagueEvaluation,
        8,
        {"game-x"});
    std::string json = dataset_entry_to_json(entry);
    json.insert(
        json.size() - 1,
        ",\"future_optional\":{\"enabled\":true}");

    const DatasetEntry parsed = parse_dataset_entry_json(json);
    KADOKA_REQUIRE(parsed.dataset_id == "raw-8");
    KADOKA_REQUIRE(
        parsed.usage == DatasetUsage::LeagueEvaluation);
    KADOKA_REQUIRE(parsed.provenance.game_ids[0] == "game-x");
}

}  // namespace

/*
{
  "責務": { "test_dataset_readers_are_structural": "Dataset Entry・Recipe・モデルメタデータの読み取りが文字列の中身や入れ子の同名キーに惑わされず、不正な JSON を拒否することを確かめる（#23）" },
  "処理": [
    "文字列内の escape された引用符と波括弧を含む値を往復で保つことを確かめる",
    "入れ子の同名キーがルートの項目として読まれないことを確かめる",
    "型の誤り・区切りの欠落・末尾のカンマ・重複キー・余分な文字を拒否することを確かめる",
    "文字列の中の training_recipe を既存の項目として扱わないことを確かめる"
  ],
  "副作用": { "テスト出力": "失敗時は KADOKA_REQUIRE が例外を投げる" }
}
*/
void test_dataset_readers_are_structural() {
    auto rejects_entry = [](const std::string& text) {
        try {
            static_cast<void>(parse_dataset_entry_json(text));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    auto rejects_recipe = [](const std::string& text) {
        try {
            static_cast<void>(parse_dataset_recipe_json(text));
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    // Dataset Entry: escape された引用符と波括弧は値として往復する
    DatasetEntry entry = make_entry(
        "raw-8", DatasetUsage::LeagueEvaluation, 8, {"game-x"});
    entry.provenance.search_config = "depth=\"3\" {x}, [y]";
    const std::string entry_json = dataset_entry_to_json(entry);
    const DatasetEntry round = parse_dataset_entry_json(entry_json);
    KADOKA_REQUIRE(round.provenance.search_config == entry.provenance.search_config);

    // 入れ子の同名キーは、ルートの項目として読まれない（先頭に置いても誤読しない）
    std::string nested = entry_json;
    nested.insert(1, "\"future\":{\"dataset_id\":\"nested\",\"usage\":\"bogus\"},");
    const DatasetEntry nested_round = parse_dataset_entry_json(nested);
    KADOKA_REQUIRE(nested_round.dataset_id == "raw-8");
    KADOKA_REQUIRE(nested_round.usage == DatasetUsage::LeagueEvaluation);

    // 型・区切り・末尾・重複キーの誤りを拒否する
    const auto board_pos = entry_json.find("\"board_size\":8");
    KADOKA_REQUIRE(board_pos != std::string::npos);
    std::string wrong_type = entry_json;
    wrong_type.replace(board_pos, 14, "\"board_size\":\"8\"");
    KADOKA_REQUIRE(rejects_entry(wrong_type));
    KADOKA_REQUIRE(rejects_entry(entry_json + "x"));
    std::string trailing_comma = entry_json;
    trailing_comma.insert(trailing_comma.size() - 1, ",");
    KADOKA_REQUIRE(rejects_entry(trailing_comma));
    std::string duplicate = entry_json;
    duplicate.insert(1, "\"dataset_id\":\"dup\",");
    KADOKA_REQUIRE(rejects_entry(duplicate));
    const auto id_pos = entry_json.find("\"dataset_id\":");
    KADOKA_REQUIRE(id_pos != std::string::npos);
    std::string missing_colon = entry_json;
    missing_colon.replace(id_pos + 12, 1, " ");
    KADOKA_REQUIRE(rejects_entry(missing_colon));

    // Dataset Recipe: 入れ子の同名キーは読まず、型と区切りの誤りを拒否する
    DatasetRecipe recipe;
    recipe.recipe_id = "recipe-1";
    recipe.model_id = "kadoka.eval_ml";
    recipe.usage = DatasetUsage::Training;
    recipe.datasets = {{"league-8", 0.6}, {"exact-endgame", 0.4}};
    const std::string recipe_json = dataset_recipe_to_json(recipe);
    std::string recipe_nested = recipe_json;
    recipe_nested.insert(
        1,
        "\"note\":{\"model_id\":\"nested\",\"datasets\":[{\"dataset_id\":\"x\",\"ratio\":\"bad\"}]},");
    KADOKA_REQUIRE(parse_dataset_recipe_json(recipe_nested).model_id == "kadoka.eval_ml");

    std::string missing_comma = recipe_json;
    const auto item_sep = missing_comma.find("},{");
    KADOKA_REQUIRE(item_sep != std::string::npos);
    missing_comma.replace(item_sep, 3, "} {");
    KADOKA_REQUIRE(rejects_recipe(missing_comma));
    std::string string_ratio = recipe_json;
    string_ratio.insert(
        string_ratio.find("\"datasets\":[") + 12,
        "{\"dataset_id\":\"x\",\"ratio\":\"1\"},");
    KADOKA_REQUIRE(rejects_recipe(string_ratio));
    std::string recipe_trailing = recipe_json;
    recipe_trailing.insert(recipe_trailing.size() - 1, ",");
    KADOKA_REQUIRE(rejects_recipe(recipe_trailing));

    // モデルメタデータ: 文字列の中の training_recipe は既存の項目ではないので差し込める
    const std::string metadata =
        "{\"format\":\"kadoka.ai_metadata.v1\",\"model_id\":\"kadoka.eval_ml\","
        "\"model_name\":\"training_recipe\",\"notes\":{\"training_recipe\":\"x\"}}";
    const std::string with_recipe = metadata_with_training_recipe(metadata, recipe);
    const JsonValue root = parse_json_strict(with_recipe);
    const JsonValue* attached = root.find("training_recipe");
    KADOKA_REQUIRE(attached != nullptr);
    KADOKA_REQUIRE(attached->find("recipe_id") != nullptr);
    KADOKA_REQUIRE(root.find("model_name")->string == "training_recipe");
}

/*
{
  "責務": { "test_provenance_field_validation": "Dataset Entryのprovenance項目の欠落・不正値が拒否されることを確かめる" },
  "処理": [
    "board_size 7 と 12 を拒否する",
    "game_id の空文字と同一Dataset内の重複を拒否する",
    "dataset_id・created_at・license の空文字を拒否する",
    "model_version の無い generator_model を拒否する"
  ],
  "引数": {},
  "戻り値": { "void": "全ケースが期待どおり拒否されれば何もしない" },
  "エラー": { "KADOKA_REQUIRE": "拒否されなかったケースがあれば失敗する" },
  "補足": [ "6・8・10 だけが受理対象であることを、境界の外側で確かめる" ]
}
*/
void test_provenance_field_validation() {
    // 登録時に検査されるので、登録ごと拒否を確かめる
    const auto rejects_entry = [](const DatasetEntry& entry) {
        return throws_invalid_argument([&] {
            DatasetRegistry registry;
            registry.register_dataset(entry);
        });
    };

    // 6・8・10 以外の盤面サイズは拒否する（境界の両側を見る）
    KADOKA_REQUIRE(rejects_entry(make_entry(
        "bad-size-7", DatasetUsage::Training, 7, {"game-a"})));
    KADOKA_REQUIRE(rejects_entry(make_entry(
        "bad-size-12", DatasetUsage::Training, 12, {"game-a"})));

    // game_id の空文字と、同一Dataset内の重複を拒否する
    KADOKA_REQUIRE(rejects_entry(make_entry(
        "empty-game", DatasetUsage::Training, 8, {"game-a", ""})));
    KADOKA_REQUIRE(rejects_entry(make_entry(
        "dup-game", DatasetUsage::Training, 8, {"game-a", "game-a"})));

    // 必須項目の空文字を拒否する
    KADOKA_REQUIRE(rejects_entry(make_entry(
        "", DatasetUsage::Training, 8, {"game-a"})));

    DatasetEntry no_created_at = make_entry(
        "no-created-at", DatasetUsage::Training, 8, {"game-a"});
    no_created_at.provenance.created_at.clear();
    KADOKA_REQUIRE(rejects_entry(no_created_at));

    DatasetEntry no_license = make_entry(
        "no-license", DatasetUsage::Training, 8, {"game-a"});
    no_license.provenance.license.clear();
    KADOKA_REQUIRE(rejects_entry(no_license));

    // model_version の無いモデル参照を拒否する
    DatasetEntry no_version = make_entry(
        "no-version", DatasetUsage::Training, 8, {"game-a"});
    no_version.provenance.generator_model =
        DatasetModelRef{"kadoka.generator", ""};
    KADOKA_REQUIRE(rejects_entry(no_version));
}

/*
{
  "責務": { "test_round_trip_keeps_ids_and_lineage": "6・8・10 の親子Datasetを書き出して読み直し、ID・系譜・provenanceが変わらないことを確かめる" },
  "処理": [
    "各盤面サイズで親Datasetと、親の部分集合を持つ派生Datasetを作る",
    "Registryを JSONL へ書き出して読み直す",
    "dataset_id・game_id・parent・relabel_history・search_config が元と一致することを確かめる",
    "読み直したRegistryを validate() で検査する"
  ],
  "引数": {},
  "戻り値": { "void": "全ての比較が一致すれば何もしない" },
  "エラー": { "KADOKA_REQUIRE": "不一致があれば失敗する" },
  "補足": [ "game_id は ULID 以外の opaque な文字列でも保持されることを含む" ]
}
*/
void test_round_trip_keeps_ids_and_lineage() {
    DatasetRegistry registry;
    for (const std::size_t board_size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const std::string prefix = "rt-" + std::to_string(board_size);
        // ULID ではない legacy な game_id も opaque な stable ID として保持する
        const std::vector<std::string> games = {
            prefix + "-legacy-game", prefix + "-game-b"};
        DatasetEntry parent = make_entry(
            prefix + "-raw", DatasetUsage::Training, board_size, games);
        registry.register_dataset(parent);
        registry.register_dataset(derive_dataset(
            parent,
            prefix + "-derived",
            "opening_only",
            DatasetUsage::Training,
            "2026-09-20T03:00:00Z",
            {games[1]}));
    }

    std::ostringstream output;
    write_dataset_registry_jsonl(registry, output);
    std::istringstream input(output.str());
    DatasetRegistry parsed = read_dataset_registry_jsonl(input);
    parsed.validate();

    KADOKA_REQUIRE(parsed.entries().size() == 6);
    for (const std::size_t board_size : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const std::string prefix = "rt-" + std::to_string(board_size);
        const DatasetEntry* parent = parsed.find(prefix + "-raw");
        const DatasetEntry* child = parsed.find(prefix + "-derived");
        KADOKA_REQUIRE(parent != nullptr);
        KADOKA_REQUIRE(child != nullptr);
        KADOKA_REQUIRE(parent->provenance.board_size == board_size);
        KADOKA_REQUIRE(child->provenance.board_size == board_size);
        KADOKA_REQUIRE(parent->provenance.game_ids.size() == 2);
        KADOKA_REQUIRE(parent->provenance.game_ids[0] == prefix + "-legacy-game");
        KADOKA_REQUIRE(
            child->provenance.parent_dataset ==
            std::optional<std::string>{prefix + "-raw"});
        KADOKA_REQUIRE(child->provenance.game_ids.size() == 1);
        KADOKA_REQUIRE(child->provenance.game_ids[0] == prefix + "-game-b");
        KADOKA_REQUIRE(parent->provenance.search_config == "depth=7;nodes=10000");
        KADOKA_REQUIRE(parent->provenance.relabel_history.size() == 1);
        KADOKA_REQUIRE(child->provenance.created_at == "2026-09-20T03:00:00Z");
    }
}

int main() {
    test_dataset_id();
    test_registry_round_trip_and_board_sizes();
    test_derived_dataset();
    test_provenance_parent_validation();
    test_provenance_field_validation();
    test_round_trip_keeps_ids_and_lineage();
    test_large_subset_validation_is_linear();
    test_recipe_dedup_and_usage_separation();
    test_recipe_extreme_ratio_normalization();
    test_recipe_round_trip_and_model_metadata();
    test_entry_json_unknown_optional_field();
    test_dataset_readers_are_structural();
    return 0;
}
