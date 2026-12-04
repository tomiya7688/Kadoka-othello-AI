#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <exception>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/glicko2.hpp"
#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/league_scheduler.hpp"
#include "test_support.hpp"

using namespace kadoka::othello;

namespace {

/*
{
  "責務": { "make_entry": "テスト用の manifest から Registry 登録用の参加者を作る" },
  "引数": {
    "manifest_path": "テスト用 manifest の場所",
    "seed": "参加者 seed",
    "config_hash": "時間設定などを表す任意の文字列",
    "role": "Registry 上の役割",
    "checkpoint_id": "Hall of Fame の世代 ID。不要なら空",
    "board_size": "参加者の盤面サイズ（#193 で追加。既定は 6）"
  },
  "戻り値": "読み込んだ参加者と役割を持つ Registry エントリ"
}
*/
LeagueRegistryEntry make_entry(
    const std::string& manifest_path,
    std::uint64_t seed,
    std::string config_hash,
    LeagueParticipantRole role,
    std::string checkpoint_id = {},
    std::size_t board_size = 6) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = board_size;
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
// 時間切れ・異常終了・中断・再試行の上限は、勝敗とは別の独立した失敗理由として残す（#194）
void test_failure_reasons_are_independent_results() {
    HeadlessSummary none;
    none.games = 1;
    KADOKA_REQUIRE(league_failure_reason_from_summary(none) == LeagueFailureReason::None);

    HeadlessSummary retry;
    retry.games = 1;
    retry.forfeits = 1;
    KADOKA_REQUIRE(league_failure_reason_from_summary(retry) == LeagueFailureReason::RetryLimitForfeit);

    HeadlessSummary timeout = retry;
    timeout.timeouts = 1;
    KADOKA_REQUIRE(league_failure_reason_from_summary(timeout) == LeagueFailureReason::Timeout);

    HeadlessSummary crash = retry;
    crash.ai_errors = 1;
    KADOKA_REQUIRE(league_failure_reason_from_summary(crash) == LeagueFailureReason::AiError);

    HeadlessSummary cancelled = retry;
    cancelled.ai_cancellations = 1;
    KADOKA_REQUIRE(league_failure_reason_from_summary(cancelled) == LeagueFailureReason::AiCancelled);

    // 名前は Game Record の投了理由と対応し、JSON の文字列になる
    KADOKA_REQUIRE(league_failure_reason_name(LeagueFailureReason::Timeout) == "timeout");
    KADOKA_REQUIRE(league_failure_reason_name(LeagueFailureReason::AiError) == "ai_error");
    KADOKA_REQUIRE(league_failure_reason_name(LeagueFailureReason::AiCancelled) == "ai_cancelled");
}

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

    // 時間切れの行を読むと、失敗理由は Timeout で、投了の数は 1 になる（#194）
    const std::string none_tag = "\"failure_reason\":\"none\"";
    const std::string timeout_tag = "\"failure_reason\":\"timeout\"";
    const std::size_t tag_at = line.find(none_tag);
    KADOKA_REQUIRE(tag_at != std::string::npos);
    std::string timed_out_line = line;
    timed_out_line.replace(tag_at, none_tag.size(), timeout_tag);
    const LeagueGameRecord timed_out = parse_league_game_record(timed_out_line);
    KADOKA_REQUIRE(timed_out.failure_reason == LeagueFailureReason::Timeout);
    KADOKA_REQUIRE(timed_out.metrics.forfeits == 1);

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

/*
{
  "責務": { "add_schedule_group": "盤面サイズごとに Champion/Candidate/Hall of Fame/Standard の4参加者を登録する（#193）" },
  "引数": {
    "registry": "登録先の Registry",
    "manifest_path": "テスト用 manifest の場所",
    "board_size": "参加者の盤面サイズ",
    "seed_base": "参加者 seed の基準値。盤面ごとに重ならない値を渡す"
  },
  "副作用": "registry に4参加者を追加する"
}
*/
void add_schedule_group(
    LeagueRegistry& registry,
    const std::string& manifest_path,
    std::size_t board_size,
    std::uint64_t seed_base) {
    registry.register_entry(make_entry(
        manifest_path, seed_base + 1, "sched-champion",
        LeagueParticipantRole::Champion, {}, board_size));
    registry.register_entry(make_entry(
        manifest_path, seed_base + 2, "sched-candidate",
        LeagueParticipantRole::Candidate, {}, board_size));
    registry.register_entry(make_entry(
        manifest_path, seed_base + 3, "sched-hof",
        LeagueParticipantRole::HallOfFame, "generation-2025", board_size));
    registry.register_entry(make_entry(
        manifest_path, seed_base + 4, "sched-standard",
        LeagueParticipantRole::Standard, {}, board_size));
}

/*
{
  "責務": { "unordered_pair": "pair の順序を無視して、小さい index を先にした組を返す（#193）" },
  "引数": { "pairing": "判定する pair" },
  "戻り値": "index の小さい順に並べた組"
}
*/
std::pair<std::size_t, std::size_t> unordered_pair(
    const LeagueRegistryPairing pairing) {
    return {
        std::min(pairing.first_entry, pairing.second_entry),
        std::max(pairing.first_entry, pairing.second_entry),
    };
}

/*
{
  "責務": { "require_full_cycles": "schedule が cycle_size ごとに全 pair をちょうど1回ずつ含むことを確かめる（#193）" },
  "引数": {
    "schedule": "検査する schedule",
    "cycle_size": "1周の pair 数"
  },
  "処理": ["各周の中で同じ pair が二度出ないこと、自分自身と組まれないことを確かめる"]
}
*/
void require_full_cycles(
    const std::vector<LeagueRegistryPairing>& schedule,
    std::size_t cycle_size) {
    KADOKA_REQUIRE(schedule.size() % cycle_size == 0);
    for (std::size_t start = 0; start < schedule.size(); start += cycle_size) {
        std::set<std::pair<std::size_t, std::size_t>> seen;
        for (std::size_t i = start; i < start + cycle_size; ++i) {
            KADOKA_REQUIRE(
                schedule[i].first_entry != schedule[i].second_entry);
            seen.insert(unordered_pair(schedule[i]));
        }
        KADOKA_REQUIRE(seen.size() == cycle_size);
    }
}

/*
{
  "責務": { "count_pairs": "schedule 内で各 pair（順序は無視）が出た回数を数える（#193）" },
  "引数": { "schedule": "数える schedule" },
  "戻り値": "pair ごとの出現回数"
}
*/
std::map<std::pair<std::size_t, std::size_t>, std::size_t> count_pairs(
    const std::vector<LeagueRegistryPairing>& schedule) {
    std::map<std::pair<std::size_t, std::size_t>, std::size_t> counts;
    for (const auto pairing : schedule) {
        ++counts[unordered_pair(pairing)];
    }
    return counts;
}

/*
{
  "責務": { "same_schedule": "二つの schedule の並び（参加者 index の順）が一致するかを返す（#193）" },
  "引数": {
    "lhs": "比較する schedule",
    "rhs": "比較する schedule"
  },
  "戻り値": "件数と各 pairing の index が全て一致すれば true"
}
*/
bool same_schedule(
    const std::vector<LeagueRegistryPairing>& lhs,
    const std::vector<LeagueRegistryPairing>& rhs) {
    if (lhs.size() != rhs.size()) return false;
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i].first_entry != rhs[i].first_entry ||
            lhs[i].second_entry != rhs[i].second_entry) {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "test_schedule_board_sizes_duplicates_and_balance": "6/8/10 の盤面分離、総当たりの重複なし、ランダムの偏り、seed 再現、rating band と候補戦の pair を確かめる（#193）" },
  "処理": [
    "3盤面の参加者を一つの Registry に入れ、各 scheduler が他盤面の参加者を選ばないことを確かめる",
    "総当たりは重複なし・各参加者3 pair、ランダムは周ごとに全 pair を一度ずつ使うことを確かめる",
    "途中で止めた schedule は pair の回数差が1以内であることを確かめる"
  ]
}
*/
void test_schedule_board_sizes_duplicates_and_balance(
    const std::string& manifest_path) {
    LeagueRegistry registry;
    add_schedule_group(registry, manifest_path, 6, 5000);
    add_schedule_group(registry, manifest_path, 8, 6000);
    add_schedule_group(registry, manifest_path, 10, 7000);
    KADOKA_REQUIRE(registry.entries().size() == 12);

    const std::size_t board_sizes[] = {6, 8, 10};
    for (const std::size_t board_size : board_sizes) {
        // 4参加者の盤面ごとのグループは、登録順で 0-3 / 4-7 / 8-11 に並ぶ
        const std::size_t offset = ((board_size - 6) / 2) * 4;

        const auto round_robin = schedule_round_robin(registry, board_size);
        KADOKA_REQUIRE(round_robin.size() == 6);
        std::set<std::pair<std::size_t, std::size_t>> unique_pairs;
        std::map<std::size_t, std::size_t> appearances;
        for (const auto pairing : round_robin) {
            KADOKA_REQUIRE(
                registry.entries()[pairing.first_entry]
                    .participant.config.board_size == board_size);
            KADOKA_REQUIRE(
                registry.entries()[pairing.second_entry]
                    .participant.config.board_size == board_size);
            unique_pairs.insert(unordered_pair(pairing));
            ++appearances[pairing.first_entry];
            ++appearances[pairing.second_entry];
        }
        KADOKA_REQUIRE(unique_pairs.size() == round_robin.size());
        KADOKA_REQUIRE(appearances.size() == 4);
        for (const auto& item : appearances) {
            KADOKA_REQUIRE(item.second == 3);
        }

        const auto random_schedule =
            schedule_random_matches(registry, board_size, 12, 31 + board_size);
        require_full_cycles(random_schedule, 6);

        const auto partial =
            schedule_random_matches(registry, board_size, 10, 77);
        const auto counts = count_pairs(partial);
        KADOKA_REQUIRE(counts.size() == 6);
        std::size_t lowest = counts.begin()->second;
        std::size_t highest = counts.begin()->second;
        for (const auto& item : counts) {
            lowest = std::min(lowest, item.second);
            highest = std::max(highest, item.second);
        }
        KADOKA_REQUIRE(highest - lowest <= 1);

        const auto replay =
            schedule_random_matches(registry, board_size, 12, 31 + board_size);
        KADOKA_REQUIRE(same_schedule(random_schedule, replay));
        const auto other_seed =
            schedule_random_matches(registry, board_size, 12, 4242);
        KADOKA_REQUIRE(!same_schedule(random_schedule, other_seed));

        // rating 差が 20 以下なのは Champion と Candidate だけ（0 と 1）
        auto& entries = registry.entries();
        entries[offset + 0].rating.rating = 1500.0;
        entries[offset + 1].rating.rating = 1510.0;
        entries[offset + 2].rating.rating = 1800.0;
        entries[offset + 3].rating.rating = 1200.0;
        const auto band =
            schedule_rating_band(registry, board_size, 3, 20.0, 9876);
        KADOKA_REQUIRE(band.size() == 3);
        for (const auto pairing : band) {
            KADOKA_REQUIRE(
                unordered_pair(pairing) ==
                std::make_pair(offset + 0, offset + 1));
        }

        KADOKA_REQUIRE(
            schedule_candidate_champion(registry, board_size).size() == 1);
        KADOKA_REQUIRE(
            schedule_candidate_hall_of_fame(registry, board_size).size() == 1);
    }
}

/*
{
  "責務": { "test_paired_color_swap_and_fixed_seed_replay": "色交換が組ごとに両色で行われること、同じ league seed の再実行が同じ対局条件・結果になることを確かめる（#193）" },
  "処理": [
    "4参加者の総当たりを2回実行し、対局 seed・reproducibility_key・結果を比べる",
    "game_id は ULID で毎回変わるため比べない",
    "別の league seed では reproducibility_key と対局 seed が変わることを確かめる"
  ]
}
*/
void test_paired_color_swap_and_fixed_seed_replay(
    const std::string& manifest_path) {
    auto run_with_seed = [&](std::uint64_t league_seed) {
        LeagueRegistry registry;
        add_schedule_group(registry, manifest_path, 6, 5000);
        const auto pairings = schedule_round_robin(registry, 6);
        LeagueRunConfig config;
        config.games_per_color = 1;
        config.seed = league_seed;
        return run_registry_schedule(registry, 6, pairings, config);
    };

    const LeagueRunResult first = run_with_seed(424242);
    KADOKA_REQUIRE(first.games.size() == 12);

    // 色交換: 各組は (A黒,B白) と (B黒,A白) を一度ずつ行う
    std::map<std::pair<std::string, std::string>, std::size_t> color_pairs;
    std::map<std::string, std::size_t> black_count;
    std::map<std::string, std::size_t> white_count;
    for (const auto& game : first.games) {
        ++color_pairs[{game.black_participant_id, game.white_participant_id}];
        ++black_count[game.black_participant_id];
        ++white_count[game.white_participant_id];
    }
    KADOKA_REQUIRE(color_pairs.size() == 12);
    for (const auto& item : color_pairs) {
        KADOKA_REQUIRE(item.second == 1);
    }
    KADOKA_REQUIRE(black_count.size() == 4);
    for (const auto& item : black_count) {
        KADOKA_REQUIRE(item.second == 3);
        KADOKA_REQUIRE(white_count[item.first] == 3);
    }

    // 固定 seed: 同じ条件の再実行は、対局 seed・key・結果が一致する
    const LeagueRunResult replay = run_with_seed(424242);
    KADOKA_REQUIRE(replay.games.size() == first.games.size());
    for (std::size_t i = 0; i < first.games.size(); ++i) {
        const auto& lhs = first.games[i];
        const auto& rhs = replay.games[i];
        KADOKA_REQUIRE(lhs.reproducibility_key == rhs.reproducibility_key);
        KADOKA_REQUIRE(lhs.black_participant_id == rhs.black_participant_id);
        KADOKA_REQUIRE(lhs.white_participant_id == rhs.white_participant_id);
        KADOKA_REQUIRE(lhs.black_seed == rhs.black_seed);
        KADOKA_REQUIRE(lhs.white_seed == rhs.white_seed);
        KADOKA_REQUIRE(lhs.outcome == rhs.outcome);
        KADOKA_REQUIRE(lhs.black_discs == rhs.black_discs);
        KADOKA_REQUIRE(lhs.white_discs == rhs.white_discs);
        KADOKA_REQUIRE(lhs.black_rating_after == rhs.black_rating_after);
    }
    for (std::size_t i = 0; i < first.table.size(); ++i) {
        KADOKA_REQUIRE(
            first.table[i].rating.rating == replay.table[i].rating.rating);
    }

    // league seed が変わると、key と対局 seed も変わる
    const LeagueRunResult other = run_with_seed(99991);
    KADOKA_REQUIRE(other.games.size() == first.games.size());
    KADOKA_REQUIRE(
        other.games[0].reproducibility_key !=
        first.games[0].reproducibility_key);
    KADOKA_REQUIRE(
        other.games[0].black_seed != first.games[0].black_seed ||
        other.games[0].white_seed != first.games[0].white_seed);
}

/*
{
  "責務": { "test_glicko2_reference_and_properties": "Glicko-2 を公式の worked example と、draw・対局の無い期間・疎な参加者・収束・不正値の拒否で確かめる（#195）" },
  "処理": [
    "glickman の例（1500/200/0.06 と3対局）で rating・RD・σ が公式値と一致することを確かめる",
    "draw、対局の無い期間、1局だけの RD、多数対局での RD の収束、NaN・Inf・範囲外の拒否を確かめる"
  ],
  "引数": { "": "なし" },
  "副作用": "なし。失敗時は KADOKA_REQUIRE で終了する",
  "補足": ["参照値は glicko.net の Glicko-2 worked example（τ = 0.5）による"]
}
*/
void test_glicko2_reference_and_properties() {
    // 公式 worked example: 1500/200/0.06 に3対局（1400/30 勝ち、1550/100 負け、1700/300 負け）
    const Glicko2Rating reference = glicko2_update(
        Glicko2Rating{1500.0, 200.0, 0.06},
        {Glicko2Game{Glicko2Rating{1400.0, 30.0, 0.06}, 1.0},
         Glicko2Game{Glicko2Rating{1550.0, 100.0, 0.06}, 0.0},
         Glicko2Game{Glicko2Rating{1700.0, 300.0, 0.06}, 0.0}},
        0.5);
    KADOKA_REQUIRE(std::fabs(reference.rating - 1464.06) < 0.01);
    KADOKA_REQUIRE(std::fabs(reference.deviation - 151.52) < 0.01);
    KADOKA_REQUIRE(std::fabs(reference.volatility - 0.05999) < 0.00001);

    // draw: 同じ強さの相手との引き分けは rating を変えない
    const Glicko2Rating draw = glicko2_update(
        Glicko2Rating{1500.0, 200.0, 0.06},
        {Glicko2Game{Glicko2Rating{1500.0, 200.0, 0.06}, 0.5}});
    KADOKA_REQUIRE(std::fabs(draw.rating - 1500.0) < 1e-9);
    KADOKA_REQUIRE(draw.deviation < 200.0);

    // 対局の無い period は rating を変えず、RD だけを広げる
    const Glicko2Rating idle = glicko2_update(
        Glicko2Rating{1500.0, 200.0, 0.06}, {});
    KADOKA_REQUIRE(idle.rating == 1500.0);
    KADOKA_REQUIRE(idle.deviation > 200.0);
    KADOKA_REQUIRE(idle.volatility == 0.06);

    // 疎な参加者（1局だけ）は RD が大きいまま残る
    const Glicko2Rating sparse = glicko2_update(
        Glicko2Rating{1500.0, 350.0, 0.06},
        {Glicko2Game{Glicko2Rating{1500.0, 350.0, 0.06}, 1.0}});
    KADOKA_REQUIRE(sparse.deviation > 250.0);

    // 多数対局では RD が単調に減り、十分小さくなる
    Glicko2Rating many{1500.0, 350.0, 0.06};
    double previous_deviation = many.deviation;
    for (int i = 0; i < 200; ++i) {
        many = glicko2_update(
            many,
            {Glicko2Game{Glicko2Rating{1500.0, 50.0, 0.06}, i % 2 == 0 ? 1.0 : 0.0}});
        KADOKA_REQUIRE(many.deviation <= previous_deviation);
        previous_deviation = many.deviation;
    }
    KADOKA_REQUIRE(many.deviation < 100.0);
    KADOKA_REQUIRE(std::fabs(many.rating - 1500.0) < 25.0);

    // NaN・Inf・RD や σ の非正値・得点の範囲外・τ の非正値は拒否する
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const std::vector<Glicko2Game> one_win{
        Glicko2Game{Glicko2Rating{1500.0, 350.0, 0.06}, 1.0}};
    const auto rejects = [&](const Glicko2Rating& player,
                             const std::vector<Glicko2Game>& games,
                             double tau) {
        try {
            static_cast<void>(glicko2_update(player, games, tau));
            return false;
        } catch (const std::exception&) {
            return true;
        }
    };
    KADOKA_REQUIRE(rejects(Glicko2Rating{nan, 350.0, 0.06}, one_win, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, inf, 0.06}, one_win, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, 0.0, 0.06}, one_win, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, 350.0, -1.0}, one_win, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, 350.0, 0.06},
        {Glicko2Game{Glicko2Rating{1500.0, nan, 0.06}, 1.0}}, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, 350.0, 0.06},
        {Glicko2Game{Glicko2Rating{1500.0, 350.0, 0.06}, 1.5}}, 0.5));
    KADOKA_REQUIRE(rejects(Glicko2Rating{1500.0, 350.0, 0.06}, one_win, 0.0));
}

/*
{
  "責務": { "test_league_replay_and_pool_separation": "対局記録の再計算が実行結果と一致し、盤面の違う pool が Rating を混ぜないことを確かめる（#195）" },
  "処理": [
    "2参加者の総当たりを実行し、その対局記録だけから Rating を再計算して表の値と比べる",
    "同じ2参加者の盤面 6 と 8 の対局を作り、pool ごとに別の Rating になることを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" },
  "副作用": "なし。失敗時は KADOKA_REQUIRE で終了する"
}
*/
void test_league_replay_and_pool_separation(
    const std::string& manifest_path) {
    LeagueParticipantConfig first_config;
    first_config.manifest_path = manifest_path;
    first_config.board_size = 6;
    first_config.seed = 2001;
    first_config.config_hash = "replay-a";
    LeagueParticipantConfig second_config = first_config;
    second_config.seed = 2002;
    second_config.config_hash = "replay-b";
    const LeagueParticipant first = load_league_participant(first_config);
    const LeagueParticipant second = load_league_participant(second_config);

    LeagueRunConfig run_config;
    run_config.games_per_color = 2;
    run_config.seed = 31337;
    const LeagueRunResult result = run_round_robin_league(
        std::vector<LeagueParticipant>{first, second}, run_config);
    KADOKA_REQUIRE(result.games.size() == 4);

    // 初期値は既定の Rating。記録だけから作った値が表の値と一致する
    const std::map<std::string, LeagueRating> replayed =
        replay_league_ratings({}, result.games);
    for (const LeagueTableEntry& entry : result.table) {
        const std::string key = league_rating_key(
            RatingPoolKey{6, GameVariant::Standard, AIRole::Benchmark, 1},
            entry.participant.participant_id);
        const auto found = replayed.find(key);
        KADOKA_REQUIRE(found != replayed.end());
        KADOKA_REQUIRE(std::fabs(found->second.rating - entry.rating.rating) < 1e-9);
        KADOKA_REQUIRE(std::fabs(found->second.deviation - entry.rating.deviation) < 1e-9);
        KADOKA_REQUIRE(std::fabs(found->second.volatility - entry.rating.volatility) < 1e-9);
        KADOKA_REQUIRE(found->second.games == entry.rating.games);
    }

    // 盤面 6 では黒が勝ち、盤面 8 では白が勝つ。pool が違えば Rating も別になる
    LeagueGameRecord on_six;
    on_six.black_participant_id = first.participant_id;
    on_six.white_participant_id = second.participant_id;
    on_six.outcome = LeagueGameOutcome::BlackWin;
    on_six.rating_pool = RatingPoolKey{6, GameVariant::Standard, AIRole::Benchmark, 1};
    LeagueGameRecord on_eight = on_six;
    on_eight.outcome = LeagueGameOutcome::WhiteWin;
    on_eight.rating_pool = RatingPoolKey{8, GameVariant::Standard, AIRole::Benchmark, 1};

    const auto pools = replay_league_ratings({}, {on_six, on_eight});
    const LeagueRating six = pools.at(league_rating_key(on_six.rating_pool, first.participant_id));
    const LeagueRating eight = pools.at(league_rating_key(on_eight.rating_pool, first.participant_id));
    KADOKA_REQUIRE(six.games == 1 && six.wins == 1 && six.losses == 0);
    KADOKA_REQUIRE(eight.games == 1 && eight.wins == 0 && eight.losses == 1);
    KADOKA_REQUIRE(six.rating > 1500.0);
    KADOKA_REQUIRE(eight.rating < 1500.0);
}

/*
{
  "責務": { "test_registry_rating_versioning": "Registry の Rating に volatility と計算方法の版を書き、旧形式の行を既定値で読むことを確かめる（#195）" },
  "処理": [
    "新形式の行に volatility と rating_algorithm が入り、読み戻すと値が一致する",
    "volatility と rating_algorithm の無い旧形式の行は、σ を 0.06 として読める",
    "未知の rating_algorithm の行は拒否する"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" },
  "副作用": "なし。失敗時は KADOKA_REQUIRE で終了する"
}
*/
void test_registry_rating_versioning(const std::string& manifest_path) {
    LeagueRegistryEntry entry = make_entry(
        manifest_path, 3001, "version-a", LeagueParticipantRole::Standard);
    entry.rating.volatility = 0.2;
    entry.rating.rating = 1523.5;
    entry.rating.deviation = 210.25;

    const std::string line = league_registry_entry_to_json(entry);
    KADOKA_REQUIRE(line.find("\"rating_algorithm\":\"glicko2.v1\"") != std::string::npos);
    const LeagueRegistryEntry restored = parse_league_registry_entry_json(line);
    KADOKA_REQUIRE(restored.rating.volatility == 0.2);
    KADOKA_REQUIRE(restored.rating.rating == 1523.5);
    KADOKA_REQUIRE(restored.rating.deviation == 210.25);

    // 旧形式（volatility と rating_algorithm が無い）は σ = 0.06 として読む
    std::string legacy = line;
    const std::size_t begin = legacy.find(",\"volatility\"");
    const std::size_t end = legacy.find(",\"games\"");
    KADOKA_REQUIRE(begin != std::string::npos && end != std::string::npos);
    legacy.erase(begin, end - begin);
    const LeagueRegistryEntry old_row = parse_league_registry_entry_json(legacy);
    KADOKA_REQUIRE(old_row.rating.volatility == 0.06);

    // 未知の計算方法の行は、数値を別の手順で読まないよう拒否する
    std::string unknown = line;
    const std::size_t algorithm = unknown.find("glicko2.v1");
    KADOKA_REQUIRE(algorithm != std::string::npos);
    unknown.replace(algorithm, 10, "glicko9.v9");
    bool rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(unknown));
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
}

int main(int argc, char** argv) {
    KADOKA_REQUIRE(argc == 2);
    const std::string manifest_path = argv[1];

    test_round_robin_compatibility(manifest_path);
    test_failure_reasons_are_independent_results();
    test_game_record_v2_and_legacy(manifest_path);
    test_registry_schedulers_and_persistence(manifest_path);
    test_incompatible_capability_is_rejected_before_play(manifest_path);
    test_identity_registry_validation_and_round_trip(manifest_path);
    test_schedule_board_sizes_duplicates_and_balance(manifest_path);
    test_paired_color_swap_and_fixed_seed_replay(manifest_path);
    test_glicko2_reference_and_properties();
    test_league_replay_and_pool_separation(manifest_path);
    test_registry_rating_versioning(manifest_path);
    return 0;
}
