#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <functional>
#include <optional>
#include <exception>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/glicko2.hpp"
#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_metrics.hpp"
#include "kadoka_othello/league_regression.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/league_scheduler.hpp"
#include "kadoka_othello/time_control.hpp"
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
/*
{
  "責務": { "set_test_rating": "テスト用に、登録簿の添字の参加者の rating の値だけを検査付きで変える（#58）" },
  "処理": [
    "添字の参加者の Rating を複製し、rating の値だけ書き換える",
    "LeagueRegistry::set_rating で反映する（検査は set_rating に任せる）"
  ],
  "引数": {
    "registry": "変える登録簿",
    "index": "登録簿の添字",
    "rating": "新しい rating の値"
  },
  "副作用": { "registry": "対象参加者の rating を書き換える" },
  "エラー": { "std::invalid_argument": "set_rating の検査に通らない時" }
}
*/
void set_test_rating(LeagueRegistry& registry, std::size_t index, double rating) {
    LeagueRating updated = registry.entries()[index].rating;
    updated.rating = rating;
    registry.set_rating(
        registry.entries()[index].participant.participant_id,
        updated);
}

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

    // Rating の変更は検査付きの set_rating を通す（#58）
    set_test_rating(registry, 0, 1500.0);
    set_test_rating(registry, 1, 1510.0);
    set_test_rating(registry, 2, 1800.0);
    set_test_rating(registry, 3, 1200.0);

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

/*
{
  "責務": { "test_registry_mutation_goes_through_checked_api": "登録簿の内部を読み取り専用に保ち、役割と Rating は検査付きの関数だけで変えられることを確かめる（#58）" },
  "処理": [
    "entries と find の戻り値が const であることを型で固定する",
    "set_role で役割を変え、set_rating で検査に通る Rating を反映する",
    "検査に通らない Rating と、登録簿にない参加者は例外になり、登録簿が変わらないことを確かめる"
  ],
  "引数": { "manifest_path": "テスト用の manifest のパス" },
  "エラー": { "KADOKA_REQUIRE": "いずれかの確認が外れた時は失敗する" }
}
*/
void test_registry_mutation_goes_through_checked_api(const std::string& manifest_path) {
    // 外から内部の vector を可変で取れないことを、型で固定する
    static_assert(std::is_same_v<
        decltype(std::declval<LeagueRegistry&>().entries()),
        const std::vector<LeagueRegistryEntry>&>);
    static_assert(std::is_same_v<
        decltype(std::declval<LeagueRegistry&>().find(std::declval<const std::string&>())),
        const LeagueRegistryEntry*>);

    LeagueRegistry registry;
    registry.register_entry(make_entry(
        manifest_path, 3001, "checkpoint-a", LeagueParticipantRole::Standard));
    registry.register_entry(make_entry(
        manifest_path, 3002, "checkpoint-b", LeagueParticipantRole::Standard));
    const std::string id =
        registry.entries()[0].participant.participant_id;
    const std::string other =
        registry.entries()[1].participant.participant_id;

    // 役割の変更は set_role だけで行える
    registry.set_role(id, LeagueParticipantRole::Champion);
    KADOKA_REQUIRE(registry.find(id)->role == LeagueParticipantRole::Champion);
    KADOKA_REQUIRE(registry.find(other)->role == LeagueParticipantRole::Standard);

    // 検査に通る Rating は反映される
    LeagueRating good = registry.find(id)->rating;
    good.rating = 1600.0;
    good.games = 2;
    good.wins = 2;
    registry.set_rating(id, good);
    KADOKA_REQUIRE(registry.find(id)->rating.rating == 1600.0);

    // 検査に通らない Rating は拒否され、登録簿は元のまま
    LeagueRating mismatched = good;
    mismatched.games = 5;  // W/L/D の合計と一致しない
    bool rejected = false;
    try {
        registry.set_rating(id, mismatched);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(registry.find(id)->rating.games == 2);

    LeagueRating zero_deviation = good;
    zero_deviation.deviation = 0.0;  // RD は正の値のみ
    rejected = false;
    try {
        registry.set_rating(id, zero_deviation);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(registry.find(id)->rating.deviation == good.deviation);

    // 登録簿にない参加者は、役割も Rating も変えられない
    rejected = false;
    try {
        registry.set_role("missing-participant", LeagueParticipantRole::Candidate);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
    KADOKA_REQUIRE(registry.entries().size() == 2);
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

// 関数が invalid_argument で拒否することを確かめる（#447）
template <typename Callable>
void expect_invalid_argument(Callable&& callable) {
    bool rejected = false;
    try {
        callable();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    KADOKA_REQUIRE(rejected);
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

    // metrics_ref は共有の ArtifactRef として読み直す（#447・#457）。書き出しの null を参照に置き換えて確かめる
    const std::string fingerprint = fingerprint_bytes("metrics");
    const std::string null_ref = "\"metrics_ref\":null";
    KADOKA_REQUIRE(line.find(null_ref) != std::string::npos);
    std::string metrics_line = line;
    metrics_line.replace(
        metrics_line.find(null_ref),
        null_ref.size(),
        "\"metrics_ref\":{\"type\":\"league_evaluation\",\"fingerprint\":\"" + fingerprint +
            "\",\"locator\":\"runs/metrics.jsonl\"}");
    const LeagueGameRecord metrics_back = parse_league_game_record(metrics_line);
    KADOKA_REQUIRE(metrics_back.metrics_ref.has_value());
    KADOKA_REQUIRE(metrics_back.metrics_ref->type == ArtifactType::LeagueEvaluation);
    KADOKA_REQUIRE(metrics_back.metrics_ref->fingerprint == fingerprint);
    KADOKA_REQUIRE(metrics_back.metrics_ref->locator == std::optional<std::string>("runs/metrics.jsonl"));

    // 場所を省いた参照は、locator を持たないまま読む
    std::string bare_line = line;
    bare_line.replace(
        bare_line.find(null_ref),
        null_ref.size(),
        "\"metrics_ref\":{\"type\":\"league_evaluation\",\"fingerprint\":\"" + fingerprint + "\"}");
    const LeagueGameRecord bare_back = parse_league_game_record(bare_line);
    KADOKA_REQUIRE(bare_back.metrics_ref.has_value());
    KADOKA_REQUIRE(!bare_back.metrics_ref->locator.has_value());

    // 知らない種類の名前と、形の正しくない fingerprint は拒否する
    std::string unknown_type = metrics_line;
    const std::string league_type = "\"league_evaluation\"";
    unknown_type.replace(unknown_type.find(league_type), league_type.size(), "\"unknown_kind\"");
    expect_invalid_argument([&] { static_cast<void>(parse_league_game_record(unknown_type)); });
    std::string broken_fingerprint = metrics_line;
    const std::string fingerprint_prefix = "\"fingerprint\":\"fnv1a64:";
    broken_fingerprint.replace(broken_fingerprint.find(fingerprint_prefix), fingerprint_prefix.size(),
                               "\"fingerprint\":\"md5:");
    expect_invalid_argument([&] { static_cast<void>(parse_league_game_record(broken_fingerprint)); });

    // 対局記録の fingerprint は、結果と参加者で変わり、Rating・経過時間・場所では変わらない（#447）
    const std::string game_fp = league_game_fingerprint(metrics_back);
    KADOKA_REQUIRE(game_fp.rfind("fnv1a64:", 0) == 0);
    LeagueGameRecord rated = metrics_back;
    rated.black_rating_after += 10.0;
    rated.elapsed_us += 123.0;
    KADOKA_REQUIRE(league_game_fingerprint(rated) == game_fp);
    LeagueGameRecord moved_locator = metrics_back;
    moved_locator.metrics_ref->locator = std::string("elsewhere/metrics.jsonl");
    KADOKA_REQUIRE(league_game_fingerprint(moved_locator) == game_fp);
    LeagueGameRecord timed_out_result = metrics_back;
    timed_out_result.failure_reason = LeagueFailureReason::Timeout;
    KADOKA_REQUIRE(league_game_fingerprint(timed_out_result) != game_fp);
    LeagueGameRecord swapped_participant = metrics_back;
    swapped_participant.white_participant_fingerprint = metrics_back.black_participant_fingerprint;
    KADOKA_REQUIRE(league_game_fingerprint(swapped_participant) != game_fp);

    // envelope は両参加者と metrics を親にし、同じ fingerprint の親は1つにまとめる
    const std::string code_fp = fingerprint_bytes("league-code");
    const ArtifactEnvelope envelope = make_league_game_envelope(metrics_back, code_fp);
    validate_envelope(envelope);
    KADOKA_REQUIRE(envelope.type == ArtifactType::LeagueEvaluation);
    KADOKA_REQUIRE(envelope.config_fingerprint == game_fp);
    KADOKA_REQUIRE(rules_identity_text(envelope.rules_identity) == "standard.v1");
    KADOKA_REQUIRE(envelope.parents.size() == 3);
    KADOKA_REQUIRE(envelope.parents[0].fingerprint == metrics_back.black_participant_fingerprint);
    KADOKA_REQUIRE(envelope.parents[2].type == ArtifactType::LeagueEvaluation);
    LeagueGameRecord same_side = metrics_back;
    same_side.white_participant_fingerprint = same_side.black_participant_fingerprint;
    same_side.metrics_ref.reset();
    const ArtifactEnvelope merged = make_league_game_envelope(same_side, code_fp);
    validate_envelope(merged);
    KADOKA_REQUIRE(merged.parents.size() == 1);

    // 不正な code_fingerprint と v1 の記録は拒否する
    expect_invalid_argument([&] { static_cast<void>(make_league_game_envelope(metrics_back, "sha256:x")); });
    expect_invalid_argument([&] { static_cast<void>(league_game_fingerprint(legacy)); });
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

    // 構文木で読むため、重複キー・末尾の余剰文字は拒否され、文字列中の引用符は項目を壊さない（#23）
    std::string duplicate_key = json;
    duplicate_key.insert(duplicate_key.size() - 1, ",\"wins\":9");
    bool duplicate_rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(duplicate_key));
    } catch (const std::invalid_argument&) {
        duplicate_rejected = true;
    }
    KADOKA_REQUIRE(duplicate_rejected);

    bool trailing_rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(json + "x"));
    } catch (const std::invalid_argument&) {
        trailing_rejected = true;
    }
    KADOKA_REQUIRE(trailing_rejected);

    std::string escaped_checkpoint = json;
    const std::string checkpoint_token = "\"checkpoint_id\":\"" + base.checkpoint_id + "\"";
    const std::size_t checkpoint_pos = escaped_checkpoint.find(checkpoint_token);
    KADOKA_REQUIRE(checkpoint_pos != std::string::npos);
    escaped_checkpoint.replace(
        checkpoint_pos, checkpoint_token.size(),
        "\"checkpoint_id\":\"a\\\"wins\\\":9\"");
    KADOKA_REQUIRE(parse_league_registry_entry_json(escaped_checkpoint).checkpoint_id == "a\"wins\":9");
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
        set_test_rating(registry, offset + 0, 1500.0);
        set_test_rating(registry, offset + 1, 1510.0);
        set_test_rating(registry, offset + 2, 1800.0);
        set_test_rating(registry, offset + 3, 1200.0);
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

/*
{
  "責務": { "make_metrics_record": "集計の検査用に、必要な項目だけを持つ対局の記録を作る（#196）" },
  "引数": {
    "black・white": "参加者 ID",
    "outcome": "対局の結果",
    "black_discs・white_discs": "最終の石数",
    "reason": "失敗理由",
    "board_size": "盤面",
    "time_profile": "時間設定の fingerprint"
  },
  "戻り値": "集計検査用の対局記録（AI 集計は未設定）"
}
*/
LeagueGameRecord make_metrics_record(
    const std::string& black,
    const std::string& white,
    LeagueGameOutcome outcome,
    std::size_t black_discs,
    std::size_t white_discs,
    LeagueFailureReason reason,
    std::size_t board_size,
    const std::string& time_profile) {
    LeagueGameRecord record;
    record.game_id = black + "-" + white;
    record.black_participant_id = black;
    record.white_participant_id = white;
    record.board_size = board_size;
    record.outcome = outcome;
    record.black_discs = black_discs;
    record.white_discs = white_discs;
    record.failure_reason = reason;
    record.time_profile_fingerprint = time_profile;
    return record;
}

/*
{
  "責務": { "make_side_metrics": "手番側の AI 集計の検査用の値を作る（#196）" },
  "引数": { "calls": "呼び出し数", "think_us": "思考時間の合計", "nodes": "nodes": "nodes の合計", "node_reports": "nodes を報告した回数" }
}
*/
HeadlessAIMetrics make_side_metrics(
    std::size_t calls,
    double think_us,
    std::uint64_t nodes,
    std::size_t node_reports) {
    HeadlessAIMetrics metrics;
    metrics.calls = calls;
    metrics.total_think_us = think_us;
    metrics.max_think_us = think_us;
    metrics.total_nodes = nodes;
    metrics.node_reports = node_reports;
    return metrics;
}

/*
{
  "責務": { "test_league_metrics_aggregation": "対局の記録から勝敗・石差・失敗の帰属・AI 集計・絞り込みを検査する（#196）" },
  "処理": [
    "手で計算した期待値と集計の値を比べる",
    "報告の無い指標は未設定、件数 0 として出すことを確かめる",
    "絞り込みで対象の対局だけが数えられることを確かめる"
  ]
}
*/
void test_league_metrics_aggregation() {
    constexpr double kEpsilon = 1e-9;
    const std::string tp1 = "tp1";
    const std::string tp2 = "tp2";

    std::vector<LeagueGameRecord> games;
    // G1: A の黒勝ち。黒 A の AI 集計と白 B の集計（報告なし）を持つ
    LeagueGameRecord g1 = make_metrics_record(
        "A", "B", LeagueGameOutcome::BlackWin, 40, 24, LeagueFailureReason::None, 6, tp1);
    g1.black_ai_metrics = make_side_metrics(10, 100.0, 500, 10);
    g1.white_ai_metrics = make_side_metrics(3, 30.0, 0, 0);
    g1.metrics.ai_calls = 13;
    g1.metrics.invalid_move_attempts = 2;
    g1.metrics.turns = 20;
    games.push_back(g1);
    // G2: B が黒、A が白で白勝ち。AI 集計は無い（旧形式を想定）
    games.push_back(make_metrics_record(
        "B", "A", LeagueGameOutcome::WhiteWin, 20, 44, LeagueFailureReason::None, 6, tp1));
    // G3: A が黒で負け。時間切れなので A の負けとして数える
    LeagueGameRecord g3 = make_metrics_record(
        "A", "C", LeagueGameOutcome::WhiteWin, 10, 30, LeagueFailureReason::Timeout, 6, tp1);
    g3.black_ai_metrics = make_side_metrics(3, 300.0, 0, 0);
    games.push_back(g3);
    // G4: 引き分けの AI エラー。失敗は帰属できないため両者の unattributed に数える
    games.push_back(make_metrics_record(
        "C", "B", LeagueGameOutcome::Draw, 32, 32, LeagueFailureReason::AiError, 6, tp1));
    // G5: 盤面 8・時間設定 tp2 の対局。盤面 6 の絞り込みからは外れる
    games.push_back(make_metrics_record(
        "A", "B", LeagueGameOutcome::BlackWin, 33, 31, LeagueFailureReason::RetryLimitForfeit, 8, tp2));
    // G6: v1 の記録を想定し、失敗の理由が Unknown。黒 C が勝つ
    games.push_back(make_metrics_record(
        "C", "A", LeagueGameOutcome::BlackWin, 30, 34, LeagueFailureReason::Unknown, 6, tp1));

    // 盤面 6 と時間設定 tp1 で絞る（G1-G4, G6）
    LeagueMetricsOptions options;
    options.filter.board_size = 6;
    options.filter.time_profile_fingerprint = tp1;
    options.resources["A"].model_bytes = 4096;
    const LeagueMetricsSummary summary = summarize_league_games(games, options);

    KADOKA_REQUIRE(summary.input_games == 6);
    KADOKA_REQUIRE(summary.used_games == 5);
    KADOKA_REQUIRE(summary.pool.games == 5);
    KADOKA_REQUIRE(summary.pool.black_wins == 2);
    KADOKA_REQUIRE(summary.pool.white_wins == 2);
    KADOKA_REQUIRE(summary.pool.draws == 1);
    KADOKA_REQUIRE(summary.pool.timeouts == 1);
    KADOKA_REQUIRE(summary.pool.ai_errors == 1);
    KADOKA_REQUIRE(summary.pool.unknown_failure_games == 1);
    KADOKA_REQUIRE(summary.pool.total_black_discs == 132);
    KADOKA_REQUIRE(summary.pool.total_white_discs == 164);
    KADOKA_REQUIRE(summary.pool.invalid_attempts_per_ai_call.has_value());
    KADOKA_REQUIRE(std::fabs(*summary.pool.invalid_attempts_per_ai_call - 2.0 / 13.0) < kEpsilon);

    // 参加者は ID の順。A は 4 局、B は 3 局、C は 3 局
    KADOKA_REQUIRE(summary.participants.size() == 3);
    const LeagueParticipantMetrics& a = summary.participants[0];
    const LeagueParticipantMetrics& b = summary.participants[1];
    const LeagueParticipantMetrics& c = summary.participants[2];
    KADOKA_REQUIRE(a.participant_id == "A" && b.participant_id == "B" && c.participant_id == "C");

    // A: 勝ち 2・負け 2。色別は黒 1-1、白 1-1。石差 16+24-20+4 = 24
    KADOKA_REQUIRE(a.games == 4);
    KADOKA_REQUIRE(a.overall.wins == 2 && a.overall.losses == 2 && a.overall.draws == 0);
    KADOKA_REQUIRE(a.as_black.wins == 1 && a.as_black.losses == 1);
    KADOKA_REQUIRE(a.as_white.wins == 1 && a.as_white.losses == 1);
    KADOKA_REQUIRE(std::fabs(a.score - 0.5) < kEpsilon);
    KADOKA_REQUIRE(a.disc_difference == 24);
    KADOKA_REQUIRE(std::fabs(a.mean_disc_difference - 6.0) < kEpsilon);
    KADOKA_REQUIRE(a.timeouts == 1);
    KADOKA_REQUIRE(std::fabs(a.timeout_rate - 0.25) < kEpsilon);
    KADOKA_REQUIRE(a.games_with_ai_metrics == 2);
    KADOKA_REQUIRE(a.ai_calls == 13);
    KADOKA_REQUIRE(std::fabs(a.think_total_us - 400.0) < kEpsilon);
    KADOKA_REQUIRE(a.think_mean_us.has_value());
    KADOKA_REQUIRE(std::fabs(*a.think_mean_us - 400.0 / 13.0) < kEpsilon);
    KADOKA_REQUIRE(a.nodes.reports == 10);
    KADOKA_REQUIRE(std::fabs(a.nodes.total - 500.0) < kEpsilon);
    KADOKA_REQUIRE(a.resources.model_bytes.has_value() && *a.resources.model_bytes == 4096);
    KADOKA_REQUIRE(!a.resources.peak_memory_bytes.has_value());
    // 報告の無い指標は未設定として残す（0 とは区別する）
    KADOKA_REQUIRE(!a.latency_p50_us.has_value() && !a.latency_p95_us.has_value());

    // B: 負け 2・引き分け 1。石差 -16-24+0 = -40。引き分けの失敗は unattributed に入る
    KADOKA_REQUIRE(b.games == 3);
    KADOKA_REQUIRE(b.overall.wins == 0 && b.overall.losses == 2 && b.overall.draws == 1);
    KADOKA_REQUIRE(b.disc_difference == -40);
    KADOKA_REQUIRE(b.unattributed_failures == 1);
    KADOKA_REQUIRE(b.ai_errors == 0);
    // B の AI 集計は白の 1 局だけ。平均は報告から出し、nodes は報告なしで未設定
    KADOKA_REQUIRE(b.games_with_ai_metrics == 1);
    KADOKA_REQUIRE(b.think_mean_us.has_value() && std::fabs(*b.think_mean_us - 10.0) < kEpsilon);
    KADOKA_REQUIRE(b.nodes.reports == 0);
    KADOKA_REQUIRE(!b.max_depth.has_value());

    // C: 勝ち 2・引き分け 1。AI 集計は無し、平均は未設定
    KADOKA_REQUIRE(c.overall.wins == 2 && c.overall.draws == 1);
    KADOKA_REQUIRE(c.disc_difference == 16);
    KADOKA_REQUIRE(c.unattributed_failures == 1);
    KADOKA_REQUIRE(c.games_with_ai_metrics == 0);
    KADOKA_REQUIRE(!c.think_mean_us.has_value());

    // 組: A-B は 2 局とも A の勝ち、A-C は 2 局とも A の負け、B-C は引き分け 1 局
    KADOKA_REQUIRE(summary.pairs.size() == 3);
    KADOKA_REQUIRE(summary.pairs[0].first_participant_id == "A" && summary.pairs[0].second_participant_id == "B");
    KADOKA_REQUIRE(summary.pairs[0].games == 2 && summary.pairs[0].first.wins == 2 && summary.pairs[0].first.losses == 0);
    KADOKA_REQUIRE(summary.pairs[0].first_disc_difference == 40);
    KADOKA_REQUIRE(summary.pairs[1].first.wins == 0 && summary.pairs[1].first.losses == 2);
    KADOKA_REQUIRE(summary.pairs[1].first_disc_difference == -16);
    KADOKA_REQUIRE(summary.pairs[2].first.draws == 1 && summary.pairs[2].games == 1);

    // 盤面 8 だけで絞ると、再試行の上限による投了 1 局だけになる
    LeagueMetricsOptions board8;
    board8.filter.board_size = 8;
    const LeagueMetricsSummary eight = summarize_league_games(games, board8);
    KADOKA_REQUIRE(eight.used_games == 1);
    KADOKA_REQUIRE(eight.pool.retry_limit_forfeits == 1);
    KADOKA_REQUIRE(!eight.pool.invalid_attempts_per_ai_call.has_value());
    const LeagueParticipantMetrics& b8 = eight.participants[1];
    KADOKA_REQUIRE(b8.retry_limit_forfeits == 1);
    KADOKA_REQUIRE(std::fabs(b8.forfeit_rate - 1.0) < kEpsilon);

    // 時間設定 tp2 も同じ 1 局。どちらの絞り込みにも合わない条件では 0 局になる
    LeagueMetricsOptions none;
    none.filter.time_profile_fingerprint = "missing";
    const LeagueMetricsSummary empty = summarize_league_games(games, none);
    KADOKA_REQUIRE(empty.used_games == 0);
    KADOKA_REQUIRE(empty.participants.empty());
    KADOKA_REQUIRE(empty.pairs.empty());

    // 成果物は同じ集計から同じバイト列になり、記録の順に依らない
    std::ostringstream first_json;
    std::ostringstream second_json;
    write_league_summary_json(first_json, summary, "fnv1a64:0000000000000001");
    std::vector<LeagueGameRecord> reversed(games.rbegin(), games.rend());
    write_league_summary_json(
        second_json,
        summarize_league_games(reversed, options),
        "fnv1a64:0000000000000001");
    KADOKA_REQUIRE(first_json.str() == second_json.str());
    KADOKA_REQUIRE(first_json.str().find("\"format\":\"kadoka.league_summary.v1\"") != std::string::npos);
    KADOKA_REQUIRE(first_json.str().find("\"invalid_attempts_per_ai_call\":0.153846") != std::string::npos);
    KADOKA_REQUIRE(first_json.str().find("\"think_us\":{\"total\":0.000000,\"max\":0.000000,\"mean\":null") != std::string::npos);
    KADOKA_REQUIRE(first_json.str().find("\"nodes\":{\"reports\":0,\"total\":null}") != std::string::npos);
}

/*
{
  "責務": { "test_league_metrics_detail": "標本からの p50・p95、局面の段階（slice）、手番側への不正な提案の帰属を手計算と比べて検査する（#197）" },
  "処理": [
    "最近傍順位のパーセンタイルと、石数から段階への割り当ての境界を確かめる",
    "標本と帰属の記録がある対局から、p50・p95・段階別の件数・平均・不正の割合を手で計算した値と比べる",
    "旧形式（標本の記録なし）の対局は、標本から作る指標を増やさず、件数だけに含めないことを確かめる"
  ]
}
*/
void test_league_metrics_detail() {
    constexpr double kEpsilon = 1e-9;

    // 最近傍順位。空は未設定、1 件は常にその値、10 件の 50% は 5 番目
    KADOKA_REQUIRE(!nearest_rank_percentile({}, 50).has_value());
    KADOKA_REQUIRE(*nearest_rank_percentile({5.0}, 95) == 5.0);
    std::vector<double> ten;
    for (int i = 10; i >= 1; --i) {
        ten.push_back(static_cast<double>(i));
    }
    KADOKA_REQUIRE(*nearest_rank_percentile(ten, 50) == 5.0);
    KADOKA_REQUIRE(*nearest_rank_percentile(ten, 95) == 10.0);
    KADOKA_REQUIRE(*nearest_rank_percentile({1.0, 2.0, 3.0, 4.0}, 50) == 2.0);

    // 段階の境界。8 の盤面は 64 マス: 21 石まで Opening、22 から Middle、43 から Ending
    KADOKA_REQUIRE(league_slice_for_discs(21, 8) == LeagueSlice::Opening);
    KADOKA_REQUIRE(league_slice_for_discs(22, 8) == LeagueSlice::Middle);
    KADOKA_REQUIRE(league_slice_for_discs(42, 8) == LeagueSlice::Middle);
    KADOKA_REQUIRE(league_slice_for_discs(43, 8) == LeagueSlice::Ending);

    // 黒 A の1局目: 思考時間 10・20・30・40 us。石数 4・10・20・30（6 の盤面で段階は Opening・Opening・Middle・Ending）
    // 不正な提案は石数 4（Opening）と 15（Middle）の2回
    LeagueGameRecord with_detail = make_metrics_record(
        "A", "B", LeagueGameOutcome::BlackWin, 40, 24, LeagueFailureReason::None, 6, "tp");
    HeadlessAIMetrics black = make_side_metrics(4, 100.0, 0, 0);
    black.detail_recorded = true;
    black.call_samples = {{10.0, 4}, {20.0, 10}, {30.0, 20}, {40.0, 30}};
    black.invalid_discs = {4, 15};
    with_detail.black_ai_metrics = black;
    with_detail.white_ai_metrics = make_side_metrics(0, 0.0, 0, 0);

    // 同じ参加者の旧形式の1局。標本も帰属も無いので、件数に入らない
    LeagueGameRecord legacy = make_metrics_record(
        "A", "C", LeagueGameOutcome::WhiteWin, 20, 44, LeagueFailureReason::None, 6, "tp");
    legacy.black_ai_metrics = make_side_metrics(3, 300.0, 0, 0);

    const LeagueMetricsSummary summary = summarize_league_games({with_detail, legacy});
    const LeagueParticipantMetrics* a = nullptr;
    for (const LeagueParticipantMetrics& p : summary.participants) {
        if (p.participant_id == "A") {
            a = &p;
        }
    }
    KADOKA_REQUIRE(a != nullptr);
    KADOKA_REQUIRE(a->games_with_ai_metrics == 2);
    KADOKA_REQUIRE(a->detail_games == 1);
    KADOKA_REQUIRE(a->latency_samples == 4);
    // p50 は順位 2（20 us）、p95 は順位 4（40 us）
    KADOKA_REQUIRE(a->latency_p50_us.has_value() && std::fabs(*a->latency_p50_us - 20.0) < kEpsilon);
    KADOKA_REQUIRE(a->latency_p95_us.has_value() && std::fabs(*a->latency_p95_us - 40.0) < kEpsilon);
    // 不正な提案 2 件、標本 4 件（0.5）
    KADOKA_REQUIRE(a->invalid_attempts == 2);
    KADOKA_REQUIRE(a->invalid_attempts_per_ai_call.has_value());
    KADOKA_REQUIRE(std::fabs(*a->invalid_attempts_per_ai_call - 0.5) < kEpsilon);
    // 段階別: Opening は呼び出し 2（平均 15 us）と不正 1、Middle は呼び出し 1（30 us）と不正 1、Ending は呼び出し 1（40 us）
    KADOKA_REQUIRE(a->slices.has_value());
    KADOKA_REQUIRE(a->slices->opening.calls == 2);
    KADOKA_REQUIRE(a->slices->opening.invalid_attempts == 1);
    KADOKA_REQUIRE(a->slices->opening.think_mean_us.has_value() &&
                   std::fabs(*a->slices->opening.think_mean_us - 15.0) < kEpsilon);
    KADOKA_REQUIRE(a->slices->middle.calls == 1);
    KADOKA_REQUIRE(a->slices->middle.invalid_attempts == 1);
    KADOKA_REQUIRE(a->slices->ending.calls == 1);
    KADOKA_REQUIRE(a->slices->ending.invalid_attempts == 0);
    KADOKA_REQUIRE(a->slices->ending.think_mean_us.has_value() &&
                   std::fabs(*a->slices->ending.think_mean_us - 40.0) < kEpsilon);

    // 標本が無い参加者（旧形式だけの B）は、p50・p95・段階・割合を未設定にし、件数は 0 にする
    LeagueGameRecord legacy_only = make_metrics_record(
        "B", "C", LeagueGameOutcome::Draw, 32, 32, LeagueFailureReason::None, 6, "tp");
    legacy_only.black_ai_metrics = make_side_metrics(3, 30.0, 0, 0);
    const LeagueMetricsSummary old_only = summarize_league_games({legacy_only});
    KADOKA_REQUIRE(old_only.participants.size() == 2);
    for (const LeagueParticipantMetrics& p : old_only.participants) {
        if (p.participant_id != "B") {
            continue;
        }
        KADOKA_REQUIRE(p.detail_games == 0);
        KADOKA_REQUIRE(!p.latency_p50_us.has_value());
        KADOKA_REQUIRE(!p.latency_p95_us.has_value());
        KADOKA_REQUIRE(!p.slices.has_value());
        KADOKA_REQUIRE(!p.invalid_attempts_per_ai_call.has_value());
        KADOKA_REQUIRE(p.invalid_attempts == 0);
    }

    // 成果物には新しい項目が入り、未設定は null で書かれる
    std::ostringstream json;
    write_league_summary_json(json, old_only, "fnv1a64:0000000000000001");
    KADOKA_REQUIRE(json.str().find("\"detail_games\":0") != std::string::npos);
    KADOKA_REQUIRE(json.str().find("\"slices\":null") != std::string::npos);
    std::ostringstream detail_json;
    write_league_summary_json(detail_json, summary, "fnv1a64:0000000000000001");
    KADOKA_REQUIRE(detail_json.str().find("\"latency_samples\":4") != std::string::npos);
    KADOKA_REQUIRE(detail_json.str().find("\"opening\":{\"calls\":2,\"invalid_attempts\":1") != std::string::npos);
}

/*
{
  "責務": { "test_league_metrics_end_to_end": "実際の対局の game log から集計の成果物を作り、同じ入力から同じ成果物になることを確かめる（#196）" },
  "処理": [
    "round robin で対局し、game log を読み直す。v2 の手番側の AI 集計が読めることを確かめる",
    "同じ game log からもう一度作った成果物が、バイト単位で同じことを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" }
}
*/
void test_league_metrics_end_to_end(const std::string& manifest_path) {
    LeagueParticipantConfig first_config;
    first_config.manifest_path = manifest_path;
    first_config.board_size = 6;
    first_config.seed = 3101;
    first_config.config_hash = "metrics-a";
    LeagueParticipantConfig second_config = first_config;
    second_config.seed = 3102;
    second_config.config_hash = "metrics-b";

    const std::vector<LeagueParticipant> participants{
        load_league_participant(first_config),
        load_league_participant(second_config)};

    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 3103;
    run_config.collect_metrics = true;

    std::ostringstream game_log;
    static_cast<void>(run_round_robin_league(participants, run_config, &game_log, nullptr));

    std::vector<LeagueGameRecord> games;
    std::istringstream lines(game_log.str());
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty()) games.push_back(parse_league_game_record(line));
    }
    KADOKA_REQUIRE(games.size() == 2);
    for (const LeagueGameRecord& game : games) {
        // 両手番とも集計を持つ（collect_metrics が有効な実行）
        KADOKA_REQUIRE(game.black_ai_metrics.has_value());
        KADOKA_REQUIRE(game.white_ai_metrics.has_value());
    }

    const LeagueMetricsSummary summary = summarize_league_games(games);
    KADOKA_REQUIRE(summary.pool.games == 2);
    KADOKA_REQUIRE(summary.participants.size() == 2);
    for (const LeagueParticipantMetrics& p : summary.participants) {
        KADOKA_REQUIRE(p.games == 2);
        KADOKA_REQUIRE(p.games_with_ai_metrics == 2);
        KADOKA_REQUIRE(p.ai_calls > 0);
        KADOKA_REQUIRE(p.think_mean_us.has_value());
        // 実対局の標本は呼び出しごとに残り、p50・p95 と slice の合計が呼び出し数と一致する（#197）
        KADOKA_REQUIRE(p.detail_games == 2);
        KADOKA_REQUIRE(p.latency_samples == p.ai_calls);
        KADOKA_REQUIRE(p.latency_p50_us.has_value() && p.latency_p95_us.has_value());
        KADOKA_REQUIRE(*p.latency_p50_us <= *p.latency_p95_us);
        KADOKA_REQUIRE(p.slices.has_value());
        KADOKA_REQUIRE(p.slices->opening.calls + p.slices->middle.calls + p.slices->ending.calls == p.ai_calls);
    }

    std::ostringstream first_json;
    std::ostringstream second_json;
    write_league_summary_json(first_json, summary, "fnv1a64:0000000000000002");
    write_league_summary_json(
        second_json,
        summarize_league_games(
            std::vector<LeagueGameRecord>(games.begin(), games.end())),
        "fnv1a64:0000000000000002");
    KADOKA_REQUIRE(first_json.str() == second_json.str());
}

/*
{
  "責務": { "test_champion_hall_of_fame_regression": "現チャンピオンと Hall of Fame の回帰の組・報告・欠落の扱いを確かめる（#197）" },
  "処理": [
    "固定参加者（champion・hall_of_fame）だけが組に入り、Standard の参加者は入らないことを確かめる",
    "チャンピオンか Hall of Fame が無い時は、空の回帰を通さないことを確かめる",
    "同じ対局記録から、同じバイト列の報告ができることを確かめる",
    "manifest が無い行は読めない行として残り、回帰を始めさせないことを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" }
}
*/
void test_champion_hall_of_fame_regression(const std::string& manifest_path) {
    LeagueRegistry registry;
    registry.register_entry(make_entry(
        manifest_path, 7001, "champion-r", LeagueParticipantRole::Champion,
        "current-champion", 6));
    registry.register_entry(make_entry(
        manifest_path, 7002, "hof-r", LeagueParticipantRole::HallOfFame,
        "previous-champion", 6));
    registry.register_entry(make_entry(
        manifest_path, 7003, "hof-r", LeagueParticipantRole::HallOfFame,
        "classical-baseline", 6));
    registry.register_entry(make_entry(
        manifest_path, 7004, "standard-r", LeagueParticipantRole::Standard, {}, 6));

    const std::vector<LeagueRegistryPairing> pairings =
        schedule_champion_hall_of_fame(registry, 6);
    KADOKA_REQUIRE(pairings.size() == 2);
    for (const LeagueRegistryPairing pairing : pairings) {
        KADOKA_REQUIRE(registry.entries()[pairing.first_entry].role ==
                       LeagueParticipantRole::Champion);
        KADOKA_REQUIRE(registry.entries()[pairing.second_entry].role ==
                       LeagueParticipantRole::HallOfFame);
    }

    // チャンピオンが無い・Hall of Fame が無い時は回帰を通さない
    bool rejected_without_champion = false;
    try {
        LeagueRegistry without_champion;
        without_champion.register_entry(make_entry(
            manifest_path, 7005, "hof-r", LeagueParticipantRole::HallOfFame, "x", 6));
        static_cast<void>(schedule_champion_hall_of_fame(without_champion, 6));
    } catch (const std::invalid_argument&) {
        rejected_without_champion = true;
    }
    KADOKA_REQUIRE(rejected_without_champion);

    bool rejected_without_hall_of_fame = false;
    try {
        LeagueRegistry without_hall_of_fame;
        without_hall_of_fame.register_entry(make_entry(
            manifest_path, 7006, "champion-r", LeagueParticipantRole::Champion, "x", 6));
        static_cast<void>(schedule_champion_hall_of_fame(without_hall_of_fame, 6));
    } catch (const std::invalid_argument&) {
        rejected_without_hall_of_fame = true;
    }
    KADOKA_REQUIRE(rejected_without_hall_of_fame);

    LeagueRunConfig config;
    config.games_per_color = 1;
    config.seed = 99;
    config.collect_metrics = true;
    const LeagueRunResult result =
        run_registry_schedule(registry, 6, pairings, config);
    KADOKA_REQUIRE(result.games.size() == 4);

    const LeagueRegressionReport report =
        build_league_regression_report(registry, 6, pairings, result);
    KADOKA_REQUIRE(report.rating_pool == "pool.v1:b6:standard:benchmark:r1");
    KADOKA_REQUIRE(report.rows.size() == 2);
    std::size_t total_games = 0;
    for (const LeagueRegressionRow& row : report.rows) {
        KADOKA_REQUIRE(row.champion_participant_id !=
                       row.opponent_participant_id);
        KADOKA_REQUIRE(row.games == 2);
        KADOKA_REQUIRE(row.games == row.wins + row.losses + row.draws);
        KADOKA_REQUIRE(row.score >= 0.0 && row.score <= 1.0);
        total_games += row.games;
    }
    KADOKA_REQUIRE(total_games == result.games.size());
    KADOKA_REQUIRE(report.rows[0].opponent_checkpoint_id == "previous-champion" ||
                   report.rows[0].opponent_checkpoint_id == "classical-baseline");

    std::ostringstream first;
    std::ostringstream second;
    write_league_regression_json(report, first);
    write_league_regression_json(
        build_league_regression_report(registry, 6, pairings, result), second);
    KADOKA_REQUIRE(first.str() == second.str());
    KADOKA_REQUIRE(first.str().find("\"format\":\"kadoka.league_regression.v1\"") !=
                   std::string::npos);

    // manifest が無くなった参加者は読めない行として残し、回帰を始めさせない
    const std::string missing_path = "/nonexistent/kadoka-regression/manifest.json";
    const std::string champion_line =
        league_registry_entry_to_json(registry.entries()[0]);
    std::string missing_line =
        league_registry_entry_to_json(registry.entries()[1]);
    const std::string original_path = registry.entries()[1].participant.config.manifest_path;
    const std::size_t path_pos = missing_line.find(original_path);
    KADOKA_REQUIRE(path_pos != std::string::npos);
    missing_line.replace(path_pos, original_path.size(), missing_path);

    std::istringstream input(champion_line + "\n" + missing_line + "\n");
    const LeagueRegistryLoadResult loaded = read_league_registry_jsonl_checked(input);
    KADOKA_REQUIRE(loaded.registry.entries().size() == 1);
    KADOKA_REQUIRE(loaded.unavailable.size() == 1);
    KADOKA_REQUIRE(loaded.unavailable[0].line_number == 2);
    KADOKA_REQUIRE(loaded.unavailable[0].participant_id ==
                   registry.entries()[1].participant.participant_id);
    KADOKA_REQUIRE(loaded.unavailable[0].role == LeagueParticipantRole::HallOfFame);
    KADOKA_REQUIRE(!loaded.unavailable[0].reason.empty());

    bool blocked = false;
    try {
        require_league_registry_complete(loaded);
    } catch (const std::runtime_error&) {
        blocked = true;
    }
    KADOKA_REQUIRE(blocked);
}

/*
{
  "責務": { "make_timed_entry": "時間制御プロファイルを持つ参加者を、登録用の Registry エントリとして作る（#193）" },
  "引数": {
    "manifest_path": "テスト用 manifest の場所",
    "seed": "参加者 seed",
    "time_profile": "時間制御プロファイル。空は未指定",
    "role": "Registry 上の役割",
    "board_size": "参加者の盤面サイズ"
  },
  "戻り値": "読み込んだ参加者と役割を持つ Registry エントリ"
}
*/
LeagueRegistryEntry make_timed_entry(
    const std::string& manifest_path,
    std::uint64_t seed,
    std::string time_profile,
    LeagueParticipantRole role,
    std::size_t board_size) {
    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = board_size;
    config.seed = seed;
    config.time_profile = std::move(time_profile);

    LeagueRegistryEntry entry;
    entry.participant =
        load_league_participant(std::move(config));
    entry.role = role;
    return entry;
}

/*
{
  "責務": { "test_schedule_time_profile_separation": "時間制御プロファイルごとに schedule の組を分け、混ざった schedule を拒否することを確かめる（#193）" },
  "処理": [
    "同じ盤面で時間制御が5sec・1min・未指定の参加者を登録する",
    "各 scheduler は指定の時間制御の組だけを返すことを確かめる",
    "未指定の参加者は時間制御つきの組に入らないことを確かめる",
    "時間制御が混ざった pairing の実行は、対局の前に invalid_argument で拒否されることを確かめる",
    "時間制御の有無で参加者 ID が変わること、未指定の項目は保存しないことを確かめる"
  ]
}
*/
void test_schedule_time_profile_separation(const std::string& manifest_path) {
    LeagueRegistry registry;
    registry.register_entry(make_timed_entry(
        manifest_path, 7001, "5sec", LeagueParticipantRole::Candidate, 8));
    registry.register_entry(make_timed_entry(
        manifest_path, 7002, "5sec", LeagueParticipantRole::Champion, 8));
    registry.register_entry(make_timed_entry(
        manifest_path, 7003, "1min", LeagueParticipantRole::Candidate, 8));
    registry.register_entry(make_timed_entry(
        manifest_path, 7004, "1min", LeagueParticipantRole::Champion, 8));
    registry.register_entry(make_timed_entry(
        manifest_path, 7005, "", LeagueParticipantRole::Candidate, 8));

    auto profile_of = [&](std::size_t index) {
        return registry.entries()[index].participant.config.time_profile;
    };
    auto require_same_group = [&](
        const std::vector<LeagueRegistryPairing>& pairs,
        const std::string& profile) {
        KADOKA_REQUIRE(!pairs.empty());
        for (const LeagueRegistryPairing pair : pairs) {
            KADOKA_REQUIRE(profile_of(pair.first_entry) == profile);
            KADOKA_REQUIRE(profile_of(pair.second_entry) == profile);
        }
    };

    // 各 scheduler は指定の時間制御の組だけを返す
    const auto fast_round = schedule_round_robin(registry, 8, "5sec");
    KADOKA_REQUIRE(fast_round.size() == 1);
    require_same_group(fast_round, "5sec");
    const auto slow_round = schedule_round_robin(registry, 8, "1min");
    KADOKA_REQUIRE(slow_round.size() == 1);
    require_same_group(slow_round, "1min");
    require_same_group(
        schedule_candidate_champion(registry, 8, "5sec"), "5sec");
    require_same_group(
        schedule_candidate_champion(registry, 8, "1min"), "1min");
    require_same_group(
        schedule_random_matches(registry, 8, 6, 9, "1min"), "1min");
    require_same_group(
        schedule_rating_band(registry, 8, 6, 1e9, 9, "5sec"), "5sec");

    // 未指定の参加者は1人だけなので、未指定の組は作れない
    bool unset_rejected = false;
    try {
        static_cast<void>(schedule_round_robin(registry, 8));
    } catch (const std::invalid_argument&) {
        unset_rejected = true;
    }
    KADOKA_REQUIRE(unset_rejected);

    // 時間制御が混ざった pairing は、対局の前に拒否する
    bool mixed_rejected = false;
    const std::vector<LeagueRegistryPairing> mixed{{0, 2}};
    try {
        static_cast<void>(
            run_registry_schedule(registry, 8, mixed, LeagueRunConfig{}));
    } catch (const std::invalid_argument& error) {
        mixed_rejected =
            std::string(error.what()).find("time profiles") !=
            std::string::npos;
    }
    KADOKA_REQUIRE(mixed_rejected);

    // 時間制御の有無で参加者 ID が変わり、未指定は保存に項目を書かない
    const LeagueRegistryEntry with_profile = make_timed_entry(
        manifest_path, 7101, "5sec", LeagueParticipantRole::Candidate, 8);
    const LeagueRegistryEntry without_profile = make_timed_entry(
        manifest_path, 7101, "", LeagueParticipantRole::Candidate, 8);
    KADOKA_REQUIRE(
        with_profile.participant.participant_id !=
        without_profile.participant.participant_id);

    const std::string json =
        league_registry_entry_to_json(registry.entries()[0]);
    KADOKA_REQUIRE(json.find("\"time_profile\":\"5sec\"") !=
                   std::string::npos);
    const LeagueRegistryEntry restored = parse_league_registry_entry_json(json);
    KADOKA_REQUIRE(restored.participant.config.time_profile == "5sec");
    KADOKA_REQUIRE(
        restored.participant.participant_id ==
        registry.entries()[0].participant.participant_id);
    const std::string unset_json =
        league_registry_entry_to_json(registry.entries()[4]);
    KADOKA_REQUIRE(unset_json.find("time_profile") == std::string::npos);
    const LeagueRegistryEntry legacy = parse_league_registry_entry_json(unset_json);
    KADOKA_REQUIRE(legacy.participant.config.time_profile.empty());
}

/*
{
  "責務": { "test_time_profile_rating_pool": "時間制御プロファイルで Rating
の単位（pool）と表示の表が分かれることを確かめる（#195）" }, "処理": [ "pool の文字列:
未指定は従来と同じ文字列、時間制御があれば末尾に :time-<profile> を付ける", "不正な時間制御（空白・':'・引用符）は pool
の文字列を作らず拒否する", "同じ時間制御の対局は記録に時間制御を書き、読み直しても同じ pool になる",
    "時間制御が違う二人の対局は、対局の前に拒否する",
    "記録から作った Rating は、時間制御の違う pool の key に混ざらない",
    "Registry の表は盤面と時間制御ごとに分かれ、rating の高い順に並ぶ"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" }
}
*/
void test_time_profile_rating_pool(const std::string& manifest_path) {
    // 未指定の pool の文字列は従来と同じ（既存の Rating の key を変えない）
    const RatingPoolKey untimed{6, GameVariant::Standard, AIRole::Benchmark, 1};
    KADOKA_REQUIRE(rating_pool_key_text(untimed) == "pool.v1:b6:standard:benchmark:r1");
    RatingPoolKey timed = untimed;
    timed.time_profile = "5sec";
    KADOKA_REQUIRE(rating_pool_key_text(timed) == "pool.v1:b6:standard:benchmark:r1:time-5sec");
    KADOKA_REQUIRE(rating_pool_key_text(timed) != rating_pool_key_text(untimed));

    // 盤面 6・8・10 は、同じ参加者 ID でも別の Rating の key になる（10 は対局せず key だけで確かめる）
    const std::string shared_id = "participant-x";
    std::set<std::string> board_keys;
    for (const std::size_t board : {std::size_t{6}, std::size_t{8}, std::size_t{10}}) {
        const RatingPoolKey board_pool{board, GameVariant::Standard, AIRole::Benchmark, 1};
        board_keys.insert(league_rating_key(board_pool, shared_id));
    }
    KADOKA_REQUIRE(board_keys.size() == 3);
    KADOKA_REQUIRE(rating_pool_key_text(RatingPoolKey{10, GameVariant::Standard, AIRole::Benchmark, 1}) ==
                   "pool.v1:b10:standard:benchmark:r1");

    // 区切り文字や引用符を含む時間制御は、pool の文字列にせず拒否する
    for (const std::string bad : {std::string("5 sec"), std::string("a:b"), std::string("a\"b"), std::string("a|b")}) {
        RatingPoolKey broken = untimed;
        broken.time_profile = bad;
        bool rejected = false;
        try {
            (void)rating_pool_key_text(broken);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = 4101;
    config.config_hash = "timed-a";
    config.time_profile = "5sec";
    const LeagueParticipant first = load_league_participant(config);
    config.seed = 4102;
    config.config_hash = "timed-b";
    const LeagueParticipant second = load_league_participant(config);
    LeagueParticipantConfig untimed_config = config;
    untimed_config.seed = 4103;
    untimed_config.time_profile.clear();
    const LeagueParticipant untimed_player = load_league_participant(untimed_config);

    // 時間制御が違う二人は、対局の前に拒否される
    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 4104;
    bool mixed_rejected = false;
    try {
        (void)run_round_robin_league(std::vector<LeagueParticipant>{first, untimed_player}, run_config);
    } catch (const std::invalid_argument&) {
        mixed_rejected = true;
    }
    KADOKA_REQUIRE(mixed_rejected);

    // 同じ時間制御の対局は pool に時間制御を持ち、記録を読み直しても同じ pool になる
    std::ostringstream game_log;
    const LeagueRunResult result =
        run_round_robin_league(std::vector<LeagueParticipant>{first, second}, run_config, &game_log, nullptr);
    KADOKA_REQUIRE(result.games.size() == 2);
    for (const LeagueGameRecord& game : result.games) {
        KADOKA_REQUIRE(game.rating_pool.time_profile == "5sec");
        KADOKA_REQUIRE(rating_pool_key_text(game.rating_pool) == "pool.v1:b6:standard:benchmark:r1:time-5sec");
    }
    std::string line;
    std::istringstream lines(game_log.str());
    std::getline(lines, line);
    const LeagueGameRecord parsed = parse_league_game_record(line);
    KADOKA_REQUIRE(parsed.rating_pool.time_profile == "5sec");
    KADOKA_REQUIRE(rating_pool_key_text(parsed.rating_pool) == rating_pool_key_text(result.games.front().rating_pool));

    // 記録から作った Rating は、時間制御つきの pool の key にだけ入る
    const std::map<std::string, LeagueRating> replayed = replay_league_ratings({}, result.games);
    KADOKA_REQUIRE(replayed.count(league_rating_key(timed, first.participant_id)) == 1);
    KADOKA_REQUIRE(replayed.count(league_rating_key(untimed, first.participant_id)) == 0);
    KADOKA_REQUIRE(replayed.size() == 2);

    // Registry の表は盤面と時間制御ごとに分け、rating の高い順に並べる
    LeagueRegistry registry;
    registry.register_entry(make_timed_entry(manifest_path, 7101, "5sec", LeagueParticipantRole::Candidate, 6));
    registry.register_entry(make_timed_entry(manifest_path, 7102, "5sec", LeagueParticipantRole::Champion, 6));
    registry.register_entry(make_timed_entry(manifest_path, 7103, "1min", LeagueParticipantRole::Candidate, 6));
    registry.register_entry(make_timed_entry(manifest_path, 7104, "", LeagueParticipantRole::Candidate, 6));
    registry.register_entry(make_timed_entry(manifest_path, 7105, "5sec", LeagueParticipantRole::Candidate, 8));
    set_test_rating(registry, 0, 1600.0);
    set_test_rating(registry, 1, 1500.0);
    set_test_rating(registry, 4, 1450.0);

    const std::vector<LeagueRatingView> views = league_rating_views(registry);
    KADOKA_REQUIRE(views.size() == 4);
    // 並びは盤面の昇順、同じ盤面は時間制御の文字列の昇順（未指定が先）
    KADOKA_REQUIRE(views[0].board_size == 6 && views[0].time_profile.empty());
    KADOKA_REQUIRE(views[0].pool == "pool.v1:b6:standard:benchmark:r1");
    KADOKA_REQUIRE(views[1].board_size == 6 && views[1].time_profile == "1min");
    KADOKA_REQUIRE(views[2].board_size == 6 && views[2].time_profile == "5sec");
    KADOKA_REQUIRE(views[2].pool == "pool.v1:b6:standard:benchmark:r1:time-5sec");
    KADOKA_REQUIRE(views[3].board_size == 8 && views[3].time_profile == "5sec");
    KADOKA_REQUIRE(views[2].rows.size() == 2);
    KADOKA_REQUIRE(views[2].rows[0].participant_id == registry.entries()[0].participant.participant_id);
    KADOKA_REQUIRE(views[2].rows[0].rating.rating == 1600.0);
    KADOKA_REQUIRE(views[2].rows[1].rating.rating == 1500.0);

    std::ostringstream text;
    write_league_rating_view_text(views[2], text);
    KADOKA_REQUIRE(text.str().find("# pool=pool.v1:b6:standard:benchmark:r1:time-5sec\n") == 0);
    KADOKA_REQUIRE(text.str().find("participant_id\trole\trating") != std::string::npos);
}

// Rating の pool は、盤面・規則・版・役割・時間制御のどれが違っても混ぜず、移行は明示のみ（#415）
void test_rating_pools_are_separated_and_migration_is_explicit() {
    RatingPoolKey standard;
    standard.board_size = 8;
    standard.variant = GameVariant::Standard;
    standard.rules_version = 1;
    check_rating_pool_match(standard, standard);
    RatingPoolKey misere = standard;
    misere.variant = GameVariant::Misere;
    RatingPoolKey small = standard;
    small.board_size = 6;
    RatingPoolKey timed = standard;
    timed.time_profile = "5sec";
    expect_invalid_argument([&] { check_rating_pool_match(standard, misere); });
    expect_invalid_argument([&] { check_rating_pool_match(standard, small); });
    expect_invalid_argument([&] { check_rating_pool_match(standard, timed); });
    // 移行は明示された時だけ許す。同じ pool への「移行」は何もしない
    expect_invalid_argument([&] { require_explicit_pool_migration(standard, misere, false); });
    require_explicit_pool_migration(standard, misere, true);
    require_explicit_pool_migration(standard, standard, false);
}

/*
{
  "責務": { "test_league_enforces_manifest_time_control": "リーグの対局で、マニフェストの time_control が対局者ごとに強制されることを確かめる" },
  "処理": [
    "読むたびに100ミリ秒進む fake clock を使い、一手時間制 50ms・超過で負けの time_control を片方の参加者だけに付ける",
    "時間制御を付けた参加者は、黒でも白でも時間切れの負けになることを確かめる",
    "時間制御を付けない参加者は超過せず、時間制御なしの対局は従来どおり結果が決まることを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" }
}
*/
void test_league_enforces_manifest_time_control(const std::string& manifest_path) {
    LeagueParticipantConfig first_config;
    first_config.manifest_path = manifest_path;
    first_config.board_size = 6;
    first_config.seed = 8101;
    first_config.config_hash = "timed";
    // 強制される時間制御があるのでラベルが要る。同じ pool の二人は同じ時間制御にそろえる
    first_config.time_profile = "50ms";
    LeagueParticipantConfig second_config = first_config;
    second_config.seed = 8102;
    second_config.config_hash = "untimed";
    LeagueParticipant timed = load_league_participant(first_config);
    const LeagueParticipant untimed = load_league_participant(second_config);
    // マニフェストに time_control が無い間は、時計を注入しても結果は変わらない
    const auto ticks = std::make_shared<std::int64_t>(0);
    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 4321;
    run_config.clock = [ticks]() {
        *ticks += 100;
        return SearchDeadline::Clock::time_point(std::chrono::milliseconds(*ticks));
    };
    const LeagueRunResult baseline = run_round_robin_league(
        std::vector<LeagueParticipant>{timed, untimed}, run_config);
    KADOKA_REQUIRE(baseline.games.size() == 2);
    KADOKA_REQUIRE(*ticks == 0);
    for (const LeagueGameRecord& game : baseline.games) {
        KADOKA_REQUIRE(game.metrics.timeouts == 0);
    }

    // 同じ pool の二人は同じ時間制御を強制される。どちらの色でも、最初に指す黒が時間切れで負ける
    const TimeControl control = make_time_control(50, std::nullopt, TimeoutPolicy::Loss);
    timed.manifest.time_control = control;
    LeagueParticipant also_timed = untimed;
    also_timed.manifest.time_control = control;
    const LeagueRunResult result = run_round_robin_league(
        std::vector<LeagueParticipant>{timed, also_timed}, run_config);
    KADOKA_REQUIRE(result.games.size() == 2);
    KADOKA_REQUIRE(*ticks > 0);
    for (const LeagueGameRecord& game : result.games) {
        KADOKA_REQUIRE(game.metrics.timeouts == 1);
        KADOKA_REQUIRE(game.outcome == LeagueGameOutcome::WhiteWin);
    }
}

/*
{
  "責務": { "test_time_profile_matches_enforced_time_control": "time_profile のラベルと強制される時間制御の一致検査を確かめる" },
  "処理": [
    "時間制御が無い参加者だけ（ラベルが空）は従来どおり通ることを確かめる",
    "同じラベルで時間制御が揃っていれば通ることを確かめる",
    "同じ pool で時間制御が違う時、時間制御があるのにラベルが空の時は、対局とスケジュール作成の前に invalid_argument になることを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 manifest の場所" }
}
*/
void test_time_profile_matches_enforced_time_control(const std::string& manifest_path) {
    auto make = [&](std::uint64_t seed, const std::string& label,
                    std::optional<TimeControl> control) {
        LeagueParticipantConfig config;
        config.manifest_path = manifest_path;
        config.board_size = 6;
        config.seed = seed;
        config.time_profile = label;
        LeagueParticipant participant = load_league_participant(config);
        participant.manifest.time_control = control;
        return participant;
    };
    auto rejected = [](const std::function<void()>& action) {
        try {
            action();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 99;
    const TimeControl fifty = make_time_control(50, std::nullopt, TimeoutPolicy::Loss);
    const TimeControl hundred = make_time_control(100, std::nullopt, TimeoutPolicy::Loss);

    // 時間制御が無い参加者だけなら、ラベルは空のまま今までどおり動く
    const LeagueParticipant plain_a = make(9101, "", std::nullopt);
    const LeagueParticipant plain_b = make(9102, "", std::nullopt);
    KADOKA_REQUIRE(
        run_round_robin_league(std::vector<LeagueParticipant>{plain_a, plain_b}, run_config)
            .games.size() == 2);

    // 同じラベルで時間制御が揃っていれば通る
    const LeagueParticipant same_a = make(9103, "50ms", fifty);
    const LeagueParticipant same_b = make(9104, "50ms", fifty);
    KADOKA_REQUIRE(
        run_round_robin_league(std::vector<LeagueParticipant>{same_a, same_b}, run_config)
            .games.size() == 2);

    // 同じラベルで時間制御が違うと拒否する
    const LeagueParticipant diff_b = make(9105, "50ms", hundred);
    KADOKA_REQUIRE(rejected([&] {
        static_cast<void>(run_round_robin_league(
            std::vector<LeagueParticipant>{same_a, diff_b}, run_config));
    }));
    const LeagueParticipant unlimited_b = make(9106, "50ms", std::nullopt);
    KADOKA_REQUIRE(rejected([&] {
        static_cast<void>(run_round_robin_league(
            std::vector<LeagueParticipant>{same_a, unlimited_b}, run_config));
    }));

    // 時間制御があるのにラベルが空なら拒否する
    const LeagueParticipant unlabeled = make(9107, "", fifty);
    KADOKA_REQUIRE(rejected([&] {
        static_cast<void>(run_round_robin_league(
            std::vector<LeagueParticipant>{unlabeled, plain_a}, run_config));
    }));

    // スケジュール作成の入口（registry）でも、対局の前に拒否する
    LeagueRegistry registry;
    for (const LeagueParticipant* p : {&same_a, &diff_b, &unlabeled, &same_b, &plain_a}) {
        LeagueRegistryEntry entry;
        entry.participant = *p;
        registry.register_entry(std::move(entry));
    }
    KADOKA_REQUIRE(rejected([&] {
        static_cast<void>(run_registry_schedule(registry, 6, {{0, 1}}, run_config));
    }));
    KADOKA_REQUIRE(rejected([&] {
        static_cast<void>(run_registry_schedule(registry, 6, {{2, 4}}, run_config));
    }));
    KADOKA_REQUIRE(
        run_registry_schedule(registry, 6, {{0, 3}}, run_config).games.size() == 2);
}

/*
{
  "責務": { "test_runtime_artifacts_change_participant_identity": "推論の実行コードの内容が変わると参加者 ID が変わり、場所や無関係なファイルでは変わらないことを確かめる（#48）" },
  "処理": [
    "python の entry を持つ package を一時フォルダに作り、ID を取る",
    "entry の内容を変えると ID が変わり、元に戻すと元の ID に戻る",
    "同じ内容を別のフォルダへ置いても ID は変わらない（配置場所に依らない）",
    "推論に関係しないファイルを足しても ID は変わらない",
    "script evaluator asset が参照する script の内容が変わると ID が変わる",
    "native_in_process evaluator asset が参照する library の内容が変わると ID が変わり、戻すと元に戻る（#48）",
    "保存した registry の行は、実行コードを差し替えると再読込で no longer matches として拒否される（#48）"
  ],
  "補足": ["一時フォルダは最後に削除する"]
}
*/
void test_runtime_artifacts_change_participant_identity() {
    namespace fs = std::filesystem;
    const fs::path root = kadoka::othello::test::temp_root() / "kadoka_league_runtime_artifact_test";
    fs::remove_all(root);

    // ファイルを内容つきで書く
    const auto write_file = [](const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream out(path, std::ios::binary);
        out << text;
    };
    // 参加者 ID を、その manifest から作る
    const auto id_of = [](const fs::path& manifest_dir) {
        LeagueParticipantConfig config;
        config.manifest_path = (manifest_dir / "manifest.json").string();
        config.board_size = 6;
        config.seed = 4801;
        config.config_hash = "runtime-artifact";
        return load_league_participant(config).participant_id;
    };
    const std::string manifest_text =
        "{\"id\":\"kadoka.runtime_test\",\"name\":\"Runtime test\",\"version\":\"0.1.0\","
        "\"protocol_version\":1,\"board_sizes\":[6,8,10],\"interface\":\"python\","
        "\"entry\":\"agent.py\",\"capabilities\":[\"move\"]}";

    const fs::path a = root / "a";
    write_file(a / "manifest.json", manifest_text);
    write_file(a / "agent.py", "def move():\n    return 1\n");
    const std::string base = id_of(a);

    // entry の内容が変わると ID が変わる（pathだけ同じでも検出する）
    write_file(a / "agent.py", "def move():\n    return 2\n");
    KADOKA_REQUIRE(id_of(a) != base);
    // 元に戻せば元の ID に戻る
    write_file(a / "agent.py", "def move():\n    return 1\n");
    KADOKA_REQUIRE(id_of(a) == base);

    // 同じ内容を別の場所へ置いても ID は変わらない
    const fs::path b = root / "b";
    write_file(b / "manifest.json", manifest_text);
    write_file(b / "agent.py", "def move():\n    return 1\n");
    KADOKA_REQUIRE(id_of(b) == base);

    // 推論に関係しないファイルを足しても ID は変わらない
    write_file(a / "notes.txt", "memo\n");
    KADOKA_REQUIRE(id_of(a) == base);

    // script evaluator の参照先（script）の内容が変わると ID が変わる
    const fs::path c = root / "c";
    write_file(c / "manifest.json",
        "{\"id\":\"kadoka.runtime_test\",\"name\":\"Runtime test\",\"version\":\"0.1.0\","
        "\"protocol_version\":1,\"board_sizes\":[6,8,10],\"interface\":\"python\","
        "\"entry\":\"agent.py\",\"model\":\"model.json\",\"capabilities\":[\"move\"]}");
    write_file(c / "agent.py", "def move():\n    return 1\n");
    write_file(c / "model.json",
        "{\"format\":\"kadoka.model.v1\",\"model_id\":\"kadoka.runtime_test\","
        "\"model_kind\":\"test\",\"engine\":\"external\",\"assets\":["
        "{\"id\":\"script\",\"type\":\"kadoka.script_evaluator.v1\","
        "\"path\":\"script_evaluator.json\",\"required\":true}]}");
    write_file(c / "script_evaluator.json",
        "{\"runtime\":\"python_process\",\"script\":\"evaluator.py\"}");
    write_file(c / "evaluator.py", "print(1)\n");
    const std::string script_base = id_of(c);
    write_file(c / "evaluator.py", "print(2)\n");
    KADOKA_REQUIRE(id_of(c) != script_base);

    // native_in_process evaluator の参照先（library）の内容が変わると ID が変わる（#48）
    const fs::path d = root / "d";
    write_file(d / "manifest.json",
        "{\"id\":\"kadoka.runtime_test\",\"name\":\"Runtime test\",\"version\":\"0.1.0\","
        "\"protocol_version\":1,\"board_sizes\":[6,8,10],\"interface\":\"python\","
        "\"entry\":\"agent.py\",\"model\":\"model.json\",\"capabilities\":[\"move\"]}");
    write_file(d / "agent.py", "def move():\n    return 1\n");
    write_file(d / "model.json",
        "{\"format\":\"kadoka.model.v1\",\"model_id\":\"kadoka.runtime_test\","
        "\"model_kind\":\"test\",\"engine\":\"external\",\"assets\":["
        "{\"id\":\"script\",\"type\":\"kadoka.script_evaluator.v1\","
        "\"path\":\"script_evaluator.json\",\"required\":true}]}");
    write_file(d / "script_evaluator.json",
        "{\"runtime\":\"native_in_process\",\"library\":\"evaluator.so\"}");
    write_file(d / "evaluator.so", "library-v1");
    const std::string library_base = id_of(d);
    write_file(d / "evaluator.so", "library-v2");
    KADOKA_REQUIRE(id_of(d) != library_base);
    // 同じ内容へ戻せば元の ID に戻る（再読込で同じ値が再計算される）
    write_file(d / "evaluator.so", "library-v1");
    KADOKA_REQUIRE(id_of(d) == library_base);

    // registry 再読込では、保存された ID と再計算した ID を比べ、実行コードが変わった参加者を拒否する（#48）
    LeagueParticipantConfig reload_config;
    reload_config.manifest_path = (a / "manifest.json").string();
    reload_config.board_size = 6;
    reload_config.seed = 4801;
    reload_config.config_hash = "runtime-artifact";
    LeagueRegistryEntry saved;
    saved.participant = load_league_participant(reload_config);
    saved.role = LeagueParticipantRole::Standard;
    saved.checkpoint_id = "runtime-artifact";
    const std::string saved_json = league_registry_entry_to_json(saved);
    KADOKA_REQUIRE(parse_league_registry_entry_json(saved_json).participant.participant_id ==
                   saved.participant.participant_id);
    // 実行コードだけを差し替える（manifest・model・ID の保存値は同じ）
    write_file(a / "agent.py", "def move():\n    return 3\n");
    bool reload_rejected = false;
    try {
        static_cast<void>(parse_league_registry_entry_json(saved_json));
    } catch (const std::invalid_argument& error) {
        reload_rejected =
            std::string(error.what()).find("no longer matches") != std::string::npos;
    }
    KADOKA_REQUIRE(reload_rejected);

    fs::remove_all(root);
}

/*
{
  "責務": { "test_rating_values_must_be_finite": "NaN・無限大・非正の deviation を、直接の API（検証・登録・JSON・run 開始）で拒否することを確かめる（#32）" },
  "処理": [
    "validate_league_rating の正常値と不正値を確かめる",
    "registry 登録と JSON 出力で不正値を拒否し、登録されないことを確かめる",
    "run_league_schedule が初期値の不正を一手も打つ前に拒否することを確かめる"
  ],
  "引数": { "manifest_path": "テスト用 AI マニフェストのパス" },
  "戻り値": [],
  "エラー": { "KADOKA_REQUIRE 失敗": "いずれかの拒否条件が成り立たない時" }
}
*/
void test_rating_values_must_be_finite(const std::string& manifest_path) {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    const auto rating_of = [](double rating, double deviation) {
        LeagueRating value;
        value.rating = rating;
        value.deviation = deviation;
        return value;
    };

    // 検証関数: 正常値は通り、不正値は拒否する
    validate_league_rating(rating_of(1500.0, 350.0));
    const std::vector<LeagueRating> invalid_ratings = {
        rating_of(nan, 350.0), rating_of(inf, 350.0), rating_of(-inf, 350.0),
        rating_of(1500.0, nan), rating_of(1500.0, inf), rating_of(1500.0, 0.0),
        rating_of(1500.0, -1.0),
    };
    for (const LeagueRating& value : invalid_ratings) {
        bool rejected = false;
        try {
            validate_league_rating(value);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        KADOKA_REQUIRE(rejected);
    }

    LeagueParticipantConfig config;
    config.manifest_path = manifest_path;
    config.board_size = 6;
    config.seed = 4101;
    config.config_hash = "finite-rating";
    const LeagueParticipant first = load_league_participant(config);
    config.seed = 4102;
    const LeagueParticipant second = load_league_participant(config);

    // 登録・JSON 出力: 不正な値は登録も JSON 化もされない
    const auto entry_with = [&](const LeagueRating& value) {
        LeagueRegistryEntry entry;
        entry.participant = first;
        entry.role = LeagueParticipantRole::Standard;
        entry.checkpoint_id = "finite-check";
        entry.rating = value;
        return entry;
    };
    for (const LeagueRating& value : invalid_ratings) {
        LeagueRegistry registry;
        bool register_rejected = false;
        try {
            registry.register_entry(entry_with(value));
        } catch (const std::invalid_argument&) {
            register_rejected = true;
        }
        KADOKA_REQUIRE(register_rejected);
        KADOKA_REQUIRE(registry.entries().empty());

        bool json_rejected = false;
        try {
            static_cast<void>(league_registry_entry_to_json(entry_with(value)));
        } catch (const std::invalid_argument&) {
            json_rejected = true;
        }
        KADOKA_REQUIRE(json_rejected);
    }

    // run 開始: 初期値に NaN があれば、一手も打たずに拒否する
    LeagueRunConfig run_config;
    run_config.games_per_color = 1;
    run_config.seed = 77;
    std::vector<LeagueRating> initial(2);
    initial[0].rating = nan;
    bool run_rejected = false;
    std::string message;
    try {
        static_cast<void>(run_league_schedule(
            {first, second}, initial, {LeaguePairing{0, 1}}, run_config));
    } catch (const std::invalid_argument& error) {
        run_rejected = true;
        message = error.what();
    }
    KADOKA_REQUIRE(run_rejected);
    KADOKA_REQUIRE(message.find("league rating") != std::string::npos);

    // run 開始: deviation が無限大の初期値も拒否する
    initial[0] = rating_of(1500.0, inf);
    run_rejected = false;
    try {
        static_cast<void>(run_league_schedule(
            {first, second}, initial, {LeaguePairing{0, 1}}, run_config));
    } catch (const std::invalid_argument&) {
        run_rejected = true;
    }
    KADOKA_REQUIRE(run_rejected);
}

int main(int argc, char** argv) {
    KADOKA_REQUIRE(argc == 2);
    const std::string manifest_path = argv[1];

    test_round_robin_compatibility(manifest_path);
    test_failure_reasons_are_independent_results();
    test_game_record_v2_and_legacy(manifest_path);
    test_rating_pools_are_separated_and_migration_is_explicit();
    test_registry_schedulers_and_persistence(manifest_path);
    test_incompatible_capability_is_rejected_before_play(manifest_path);
    test_identity_registry_validation_and_round_trip(manifest_path);
    test_schedule_board_sizes_duplicates_and_balance(manifest_path);
    test_schedule_time_profile_separation(manifest_path);
    test_time_profile_rating_pool(manifest_path);
    test_paired_color_swap_and_fixed_seed_replay(manifest_path);
    test_glicko2_reference_and_properties();
    test_league_replay_and_pool_separation(manifest_path);
    test_registry_rating_versioning(manifest_path);
    test_registry_mutation_goes_through_checked_api(manifest_path);
    test_league_metrics_aggregation();
    test_league_metrics_detail();
    test_league_metrics_end_to_end(manifest_path);
    test_champion_hall_of_fame_regression(manifest_path);
    test_league_enforces_manifest_time_control(manifest_path);
    test_time_profile_matches_enforced_time_control(manifest_path);
    test_runtime_artifacts_change_participant_identity();
    test_rating_values_must_be_finite(manifest_path);
    return 0;
}
