#include <cstdint>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/league_scheduler.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

LeagueRegistryEntry make_entry(
    const std::string& manifest_path,
    std::uint64_t seed,
    std::string config_hash,
    LeagueParticipantRole role,
    std::string checkpoint_id = {}) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = seed;
    config.config_hash = std::move(config_hash);

    LeagueRegistryEntry entry;
    entry.participant =
        load_league_participant(std::move(config));
    entry.role = role;
    entry.checkpoint_id = std::move(checkpoint_id);
    return entry;
}

void test_round_robin_compatibility(
    const std::string& manifest_path) {
    LeagueParticipantConfig first_config;
    first_config.manifest_path = manifest_path;
    first_config.board_size = 6;
    first_config.seed = 1001;
    first_config.config_hash = "test-a";

    LeagueParticipantConfig second_config = first_config;
    second_config.seed = 1002;
    second_config.config_hash = "test-b";

    const LeagueParticipant first =
        load_league_participant(first_config);
    const LeagueParticipant second =
        load_league_participant(second_config);

    KADOKA_REQUIRE(
        first.participant_id != second.participant_id);

    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 777;
    run_config.collect_metrics = true;

    std::ostringstream game_log;
    std::ostringstream dataset;
    const LeagueRunResult result = run_round_robin_league(
        std::vector<LeagueParticipant>{first, second},
        run_config,
        &game_log,
        &dataset);

    KADOKA_REQUIRE(result.games.size() == 2);
    KADOKA_REQUIRE(result.table.size() == 2);
    KADOKA_REQUIRE(
        result.games[0].black_participant_id ==
        first.participant_id);
    KADOKA_REQUIRE(
        result.games[0].white_participant_id ==
        second.participant_id);
    KADOKA_REQUIRE(
        result.games[1].black_participant_id ==
        second.participant_id);
    KADOKA_REQUIRE(
        result.games[1].white_participant_id ==
        first.participant_id);
    KADOKA_REQUIRE(
        result.games[0].game_id != result.games[1].game_id);
    KADOKA_REQUIRE(
        result.games[0].game_id.size() == 26);
    KADOKA_REQUIRE(
        result.games[0].reproducibility_key.rfind(
            "run-", 0) == 0);

    for (const auto& entry : result.table) {
        KADOKA_REQUIRE(entry.rating.games == 2);
        KADOKA_REQUIRE(entry.rating.deviation < 350.0);
        KADOKA_REQUIRE(
            entry.rating.wins +
            entry.rating.losses +
            entry.rating.draws == 2);
    }

    KADOKA_REQUIRE(
        game_log.str().find("kadoka.league_game.v2") !=
        std::string::npos);
    KADOKA_REQUIRE(
        game_log.str().find("\"total_nodes\"") !=
        std::string::npos);
    KADOKA_REQUIRE(
        dataset.str().find("kadoka.league_position.v1") !=
        std::string::npos);
}

void test_registry_schedulers_and_persistence(
    const std::string& manifest_path) {
    LeagueRegistry registry;
    registry.register_entry(make_entry(
        manifest_path,
        2001,
        "champion-v1",
        LeagueParticipantRole::Champion));
    registry.register_entry(make_entry(
        manifest_path,
        2002,
        "candidate-v2",
        LeagueParticipantRole::Candidate));
    registry.register_entry(make_entry(
        manifest_path,
        2003,
        "checkpoint-2025",
        LeagueParticipantRole::HallOfFame,
        "generation-2025"));
    registry.register_entry(make_entry(
        manifest_path,
        2004,
        "standard-control",
        LeagueParticipantRole::Standard));

    KADOKA_REQUIRE(registry.entries().size() == 4);

    registry.entries()[0].rating.rating = 1500.0;
    registry.entries()[1].rating.rating = 1510.0;
    registry.entries()[2].rating.rating = 1800.0;
    registry.entries()[3].rating.rating = 1200.0;

    const auto round_robin =
        schedule_round_robin(registry, 6);
    KADOKA_REQUIRE(round_robin.size() == 6);

    const auto random_schedule =
        schedule_random_matches(registry, 6, 5, 1234);
    KADOKA_REQUIRE(random_schedule.size() == 5);
    for (const auto pair : random_schedule) {
        KADOKA_REQUIRE(
            pair.first_entry != pair.second_entry);
    }

    const auto rating_schedule =
        schedule_rating_band(
            registry,
            6,
            3,
            20.0,
            9876);
    KADOKA_REQUIRE(rating_schedule.size() == 3);
    for (const auto pair : rating_schedule) {
        const double lhs =
            registry.entries()[pair.first_entry].rating.rating;
        const double rhs =
            registry.entries()[pair.second_entry].rating.rating;
        KADOKA_REQUIRE(
            lhs - rhs <= 20.0 && rhs - lhs <= 20.0);
    }

    const auto candidate_champion =
        schedule_candidate_champion(registry, 6);
    KADOKA_REQUIRE(candidate_champion.size() == 1);
    const auto candidate_hof =
        schedule_candidate_hall_of_fame(registry, 6);
    KADOKA_REQUIRE(candidate_hof.size() == 1);

    LeagueRunConfig config;
    config.games_per_color = 1;
    config.seed = 424242;
    config.collect_metrics = true;

    std::ostringstream game_log;
    std::ostringstream board_state;
    std::ostringstream game_aux;
    LeagueRunOutputs outputs;
    outputs.game_log = &game_log;
    outputs.board_state_output = &board_state;
    outputs.game_aux_output = &game_aux;

    const LeagueRunResult result = run_registry_schedule(
        registry,
        6,
        candidate_champion,
        config,
        outputs);

    KADOKA_REQUIRE(result.games.size() == 2);
    KADOKA_REQUIRE(result.table.size() == 2);

    for (const auto& game : result.games) {
        KADOKA_REQUIRE(game.game_id.size() == 26);
        KADOKA_REQUIRE(
            board_state.str().find(game.game_id) !=
            std::string::npos);
        KADOKA_REQUIRE(
            game_aux.str().find(game.game_id) !=
            std::string::npos);
        KADOKA_REQUIRE(
            game.reproducibility_key.rfind("run-", 0) == 0);
    }

    const LeagueRegistryEntry* champion = nullptr;
    const LeagueRegistryEntry* candidate = nullptr;
    for (const auto& entry : registry.entries()) {
        if (entry.role == LeagueParticipantRole::Champion) {
            champion = &entry;
        } else if (
            entry.role == LeagueParticipantRole::Candidate) {
            candidate = &entry;
        }
    }
    KADOKA_REQUIRE(champion != nullptr);
    KADOKA_REQUIRE(candidate != nullptr);
    KADOKA_REQUIRE(champion->rating.games == 2);
    KADOKA_REQUIRE(candidate->rating.games == 2);
    KADOKA_REQUIRE(champion->rating.deviation < 350.0);
    KADOKA_REQUIRE(candidate->rating.deviation < 350.0);

    std::ostringstream persisted;
    write_league_registry_jsonl(registry, persisted);
    KADOKA_REQUIRE(
        persisted.str().find(
            "\"role\":\"hall_of_fame\"") !=
        std::string::npos);
    KADOKA_REQUIRE(
        persisted.str().find(
            "\"checkpoint_id\":\"generation-2025\"") !=
        std::string::npos);

    std::istringstream input(persisted.str());
    const LeagueRegistry restored =
        read_league_registry_jsonl(input);
    KADOKA_REQUIRE(restored.entries().size() == 4);

    const auto& restored_candidate = restored.entries()[1];
    KADOKA_REQUIRE(
        restored_candidate.role ==
        LeagueParticipantRole::Candidate);
    KADOKA_REQUIRE(restored_candidate.rating.games == 2);
}

// 宣言が役割を許さない AI は、対局の前にリーグから拒否される（#456）
void test_incompatible_capability_is_rejected_before_play(
    const std::string& manifest_path) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = 2001;
    config.config_hash = "test-compat";

    const LeagueParticipant compatible =
        load_league_participant(config);

    LeagueParticipant incompatible = compatible;
    incompatible.manifest.capability.roles = {AIRole::Player};

    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 99;

    bool rejected = false;
    std::string message;
    try {
        (void)run_league_schedule(
            {compatible, incompatible},
            std::vector<LeagueRating>(2),
            {LeaguePairing{0, 1}},
            run_config);
    } catch (const std::invalid_argument& error) {
        rejected = true;
        message = error.what();
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(message.find("unsupported_role") != std::string::npos);

    // 盤面の一辺が宣言に無い時は、読み込みの時点で拒否される
    incompatible = compatible;
    incompatible.manifest.capability.supported_board_sizes = {8};
    rejected = false;
    try {
        (void)run_league_schedule(
            {compatible, incompatible},
            std::vector<LeagueRating>(2),
            {LeaguePairing{0, 1}},
            run_config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

// v2 の記録の読み書き・v1 の移行・fingerprint の感度を確かめる（#447）
void test_game_record_v2_and_legacy(
    const std::string& manifest_path) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = 2001;
    config.config_hash = "v2-a";
    const LeagueParticipant first = load_league_participant(config);
    config.config_hash = "v2-b";
    const LeagueParticipant changed = load_league_participant(config);

    // 設定が違えば参加者の fingerprint も ID も変わる
    KADOKA_REQUIRE(first.fingerprints.participant != changed.fingerprints.participant);
    KADOKA_REQUIRE(first.participant_id != changed.participant_id);
    // 同じ宣言なら package と effective_config は変わらない
    KADOKA_REQUIRE(first.fingerprints.package == changed.fingerprints.package);
    KADOKA_REQUIRE(first.fingerprints.effective_config == changed.fingerprints.effective_config);
    KADOKA_REQUIRE(first.fingerprints.league_config != changed.fingerprints.league_config);
    KADOKA_REQUIRE(first.participant_id.find(":h") != std::string::npos);

    LeagueRunConfig run_config;
    run_config.seed = 99;
    run_config.time_profile = "fixed-1s";
    run_config.opening_set = "book-a";
    run_config.execution_environment = "test-host";

    std::ostringstream game_log;
    const LeagueRunResult result = run_round_robin_league(
        std::vector<LeagueParticipant>{first, changed},
        run_config,
        &game_log,
        nullptr);
    KADOKA_REQUIRE(!result.games.empty());

    const LeagueGameRecord& game = result.games.front();
    KADOKA_REQUIRE(game.schema_version == 2);
    KADOKA_REQUIRE(rating_pool_key_text(game.rating_pool) == "pool.v1:b6:standard:benchmark:r1");
    KADOKA_REQUIRE(game.black_participant_fingerprint == first.fingerprints.participant);
    KADOKA_REQUIRE(game.white_participant_fingerprint == changed.fingerprints.participant);
    KADOKA_REQUIRE(game.time_profile_fingerprint.rfind("fnv1a64:", 0) == 0);
    KADOKA_REQUIRE(game.opening_set_fingerprint != game.time_profile_fingerprint);
    KADOKA_REQUIRE(game.failure_reason == LeagueFailureReason::None);
    KADOKA_REQUIRE(!game.metrics_ref.has_value());

    // 書いた行を読み直すと、同じ項目に戻る
    std::string line;
    std::istringstream lines(game_log.str());
    std::getline(lines, line);
    const LeagueGameRecord parsed = parse_league_game_record(line);
    KADOKA_REQUIRE(parsed.schema_version == 2);
    KADOKA_REQUIRE(parsed.game_id == game.game_id);
    KADOKA_REQUIRE(parsed.rating_pool.board_size == 6);
    KADOKA_REQUIRE(parsed.black_participant_fingerprint == game.black_participant_fingerprint);
    KADOKA_REQUIRE(parsed.execution_environment_fingerprint == game.execution_environment_fingerprint);
    KADOKA_REQUIRE(parsed.failure_reason == LeagueFailureReason::None);
    KADOKA_REQUIRE(parsed.metrics.games == 1);

    // v1 の行は既定値で埋め、失敗理由は Unknown にする
    const std::string legacy_line =
        "{\"format\":\"kadoka.league_game.v1\",\"game_id\":\"01TESTGAMEID000000000000000\","
        "\"reproducibility_key\":\"run-0\",\"black\":\"a\",\"white\":\"b\",\"board_size\":8,"
        "\"black_seed\":5,\"white_seed\":6,\"outcome\":\"white_win\",\"black_discs\":20,"
        "\"white_discs\":44,\"elapsed_us\":1.5,\"turns\":60,\"ai_calls\":60,\"invalid_attempts\":0,"
        "\"total_ai_think_us\":10,\"max_ai_think_us\":2,\"total_nodes\":0,\"node_reports\":0,"
        "\"total_simulations\":0,\"simulation_reports\":0,\"max_depth\":0,\"depth_reports\":0,"
        "\"total_search_effort\":0,\"search_effort_reports\":0,\"black_rating_before\":1500,"
        "\"white_rating_before\":1500,\"black_deviation_before\":350,\"white_deviation_before\":350,"
        "\"black_rating_after\":1484,\"white_rating_after\":1516,\"black_deviation_after\":349,"
        "\"white_deviation_after\":349}";
    const LeagueGameRecord legacy = parse_league_game_record(legacy_line);
    KADOKA_REQUIRE(legacy.schema_version == 1);
    KADOKA_REQUIRE(legacy.outcome == LeagueGameOutcome::WhiteWin);
    KADOKA_REQUIRE(legacy.rating_pool.board_size == 8);
    KADOKA_REQUIRE(legacy.failure_reason == LeagueFailureReason::Unknown);
    KADOKA_REQUIRE(legacy.black_participant_fingerprint.empty());
    KADOKA_REQUIRE(legacy.metrics.total_black_discs == 20);

    // 壊れた記録は拒否する
    bool rejected = false;
    try {
        static_cast<void>(parse_league_game_record("{\"format\":\"kadoka.league_game.v9\"}"));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

/*
{
  "責務": { "register_is_rejected": "Registry へ登録して、invalid_argument で拒否されたかを返す（#192）" },
  "引数": { "entry": "登録を試す参加者の記録（値渡し）" },
  "戻り値": { "bool": "拒否された時は true、登録できた時は false" }
}
*/
bool register_is_rejected(LeagueRegistryEntry entry) {
    LeagueRegistry registry;
    try {
        registry.register_entry(std::move(entry));
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/*
{
  "責務": { "test_identity_registry_validation_and_round_trip": "参加者の同一性・配置表記に依らない fingerprint・Registry の拒否条件・1件の往復を確かめる（#192）" },
  "処理": [
    "同じ入力の二回の読み込みで ID が一致することを確かめる",
    "同じファイルを別の表記（./ を挟んだ形）で指定しても ID が変わらないことを確かめる",
    "重複・不正な盤面・W/L/D の不整合・非正の偏差・空の場所・空の ID を登録時に拒否することを確かめる",
    "1件を JSON にして読み戻し、ID・役割・checkpoint・rating が一致することを確かめる",
    "保存された ID を改ざんした行と、未知の format の行を読み込み時に拒否することを確かめる"
  ],
  "引数": { "manifest_path": "テスト用の manifest のパス" }
}
*/
void test_identity_registry_validation_and_round_trip(
    const std::string& manifest_path) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = 3001;
    config.config_hash = "identity-a";

    const LeagueParticipant first = load_league_participant(config);
    const LeagueParticipant again = load_league_participant(config);
    // 同じ入力からは同じ ID と fingerprint が得られる（stable serialization）
    KADOKA_REQUIRE(first.participant_id == again.participant_id);
    KADOKA_REQUIRE(
        first.fingerprints.participant == again.fingerprints.participant);

    // 同じファイルを別の表記で指す時も、同一性は場所の文字列に依らない
    const std::filesystem::path original(manifest_path);
    LeagueParticipantConfig alias_config = config;
    alias_config.manifest_path =
        (original.parent_path() / "." / original.filename()).string();
    KADOKA_REQUIRE(alias_config.manifest_path != manifest_path);
    const LeagueParticipant aliased = load_league_participant(alias_config);
    KADOKA_REQUIRE(aliased.participant_id == first.participant_id);
    KADOKA_REQUIRE(
        aliased.fingerprints.package == first.fingerprints.package);

    // 登録の拒否条件。どれも登録前に invalid_argument で落ちる
    LeagueRegistryEntry base;
    base.participant = first;
    base.role = LeagueParticipantRole::Standard;
    base.checkpoint_id = "identity-check";
    base.rating.games = 4;
    base.rating.wins = 2;
    base.rating.losses = 1;
    base.rating.draws = 1;

    {
        LeagueRegistry registry;
        registry.register_entry(base);
        bool duplicate_rejected = false;
        try {
            registry.register_entry(base);
        } catch (const std::invalid_argument& error) {
            duplicate_rejected =
                std::string(error.what()).find("duplicate") !=
                std::string::npos;
        }
        KADOKA_REQUIRE(duplicate_rejected);
        KADOKA_REQUIRE(registry.entries().size() == 1);
    }

    LeagueRegistryEntry invalid = base;
    invalid.participant.config.board_size = 7;
    KADOKA_REQUIRE(register_is_rejected(invalid));

    invalid = base;
    invalid.rating.wins = 3;
    KADOKA_REQUIRE(register_is_rejected(invalid));

    invalid = base;
    invalid.rating.deviation = 0.0;
    KADOKA_REQUIRE(register_is_rejected(invalid));

    invalid = base;
    invalid.participant.config.manifest_path.clear();
    KADOKA_REQUIRE(register_is_rejected(invalid));

    invalid = base;
    invalid.participant.participant_id.clear();
    KADOKA_REQUIRE(register_is_rejected(invalid));

    // 1件を JSON にして読み戻すと、ID・役割・checkpoint・rating が一致する
    base.rating.rating = 1612.5;
    base.rating.deviation = 80.0;
    const std::string json = league_registry_entry_to_json(base);
    const LeagueRegistryEntry parsed =
        parse_league_registry_entry_json(json);
    KADOKA_REQUIRE(parsed.participant.participant_id == base.participant.participant_id);
    KADOKA_REQUIRE(parsed.role == base.role);
    KADOKA_REQUIRE(parsed.checkpoint_id == base.checkpoint_id);
    KADOKA_REQUIRE(parsed.rating.rating == 1612.5);
    KADOKA_REQUIRE(parsed.rating.deviation == 80.0);
    KADOKA_REQUIRE(parsed.rating.games == 4);
    KADOKA_REQUIRE(parsed.rating.wins == 2);
    KADOKA_REQUIRE(parsed.rating.losses == 1);
    KADOKA_REQUIRE(parsed.rating.draws == 1);

    // 保存された ID を書き換えた行は、読み込みで拒否される
    std::string tampered = json;
    const std::string id = base.participant.participant_id;
    const std::size_t id_pos = tampered.find(id);
    KADOKA_REQUIRE(id_pos != std::string::npos);
    tampered[id_pos + id.size() - 1] =
        id.back() == '0' ? '1' : '0';
    bool tampered_rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(tampered));
    } catch (const std::invalid_argument& error) {
        tampered_rejected =
            std::string(error.what()).find("no longer matches") !=
            std::string::npos;
    }
    KADOKA_REQUIRE(tampered_rejected);

    // 未知の registry format は拒否される
    std::string unknown_format = json;
    const std::string format = kLeagueRegistryFormat;
    const std::size_t format_pos = unknown_format.find(format);
    KADOKA_REQUIRE(format_pos != std::string::npos);
    unknown_format.replace(format_pos, format.size(), "kadoka.league_registry.v0");
    bool format_rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(unknown_format));
    } catch (const std::invalid_argument&) {
        format_rejected = true;
    }
    KADOKA_REQUIRE(format_rejected);
}

}  // namespace

int main(int argc, char** argv) {
    KADOKA_REQUIRE(argc == 2);
    const std::string manifest_path = argv[1];

    test_round_robin_compatibility(manifest_path);
    test_game_record_v2_and_legacy(manifest_path);
    test_registry_schedulers_and_persistence(manifest_path);
    test_incompatible_capability_is_rejected_before_play(manifest_path);
    test_identity_registry_validation_and_round_trip(manifest_path);
    return 0;
}
