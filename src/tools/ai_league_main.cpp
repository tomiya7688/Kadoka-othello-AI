#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/cli_number.hpp"
#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/league_metrics.hpp"
#include "kadoka_othello/league_regression.hpp"
#include "kadoka_othello/league_scheduler.hpp"

namespace {

using namespace kadoka::othello;

void print_usage() {
    std::cout
        << "Kadoka Othello AI League\n"
        << "Legacy round-robin:\n"
        << "  kadoka_ai_league <board-size> <games-per-color> <seed> "
        << "<game-log.jsonl|-> <position-dataset.jsonl|-> "
        << "<manifest.json> [...]\n\n"
        << "Persistent registry:\n"
        << "  kadoka_ai_league registry-add <registry.jsonl> "
        << "<standard|champion|candidate|hall_of_fame> "
        << "<board-size> <seed> <config-hash|-> <checkpoint-id|-> "
        << "<manifest.json>\n"
        << "  kadoka_ai_league registry-table <registry.jsonl>\n"
        << "  kadoka_ai_league registry-run <registry.jsonl> "
        << "<round_robin|random|rating_band|candidate_champion|candidate_hof> "
        << "<board-size> <games-per-color> <seed> "
        << "<game-log.jsonl|-> <board-state.jsonl|-> <game-aux.jsonl|-> "
        << "[pair-count] [max-rating-gap]\n"
        << "Regression (Champion vs Hall of Fame):\n"
        << "  kadoka_ai_league registry-check <registry.jsonl>\n"
        << "  kadoka_ai_league registry-regress <registry.jsonl> "
        << "<board-size> <games-per-color> <seed> "
        << "<game-log.jsonl|-> <regression-report.json|->\n"
        << "Summary artifact:\n"
        << "  kadoka_ai_league summarize <game-log.jsonl> <summary.json|-> "
        << "[--board <n>] [--time-profile <fingerprint>]\n";
}

LeagueRegistry load_registry_file(
    const std::string& path,
    bool allow_missing) {
    if (allow_missing &&
        !std::filesystem::exists(path)) {
        return {};
    }

    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error(
            "failed to open league registry: " + path);
    }
    return read_league_registry_jsonl(input);
}

void save_registry_file(
    const LeagueRegistry& registry,
    const std::string& path) {
    const std::filesystem::path target(path);
    const std::filesystem::path temporary =
        target.string() + ".tmp";

    {
        std::ofstream output(
            temporary,
            std::ios::out | std::ios::trunc);
        if (!output) {
            throw std::runtime_error(
                "failed to create league registry temp file");
        }
        write_league_registry_jsonl(registry, output);
    }

    std::error_code error;
    std::filesystem::remove(target, error);
    error.clear();
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::filesystem::remove(temporary);
        throw std::runtime_error(
            "failed to replace league registry: " +
            error.message());
    }
}

void print_table(
    const std::vector<LeagueTableEntry>& table) {
    std::cout << std::fixed << std::setprecision(2);
    for (std::size_t rank = 0;
         rank < table.size();
         ++rank) {
        const auto& entry = table[rank];
        std::cout << "rank=" << (rank + 1)
                  << " participant="
                  << entry.participant.participant_id
                  << " rating=" << entry.rating.rating
                  << " rd=" << entry.rating.deviation
                  << " games=" << entry.rating.games
                  << " wins=" << entry.rating.wins
                  << " losses=" << entry.rating.losses
                  << " draws=" << entry.rating.draws
                  << '\n';
    }
}

int command_registry_add(int argc, char** argv) {
    if (argc != 9) {
        print_usage();
        return 2;
    }

    const std::string registry_path = argv[2];
    LeagueRegistry registry =
        load_registry_file(registry_path, true);

    LeagueParticipantConfig config;
    // 数値引数は厳密に parse する。abc・12junk・負数は 0 や巨大値へ化けさせず拒否する（#53）
    config.board_size = cli::parse_size_strict("board-size", argv[4], 1, cli::kSizeMax);
    config.seed = cli::parse_unsigned_strict("seed", argv[5], 0, cli::kUnsignedMax);
    if (std::string(argv[6]) != "-") {
        config.config_hash = argv[6];
    }
    config.manifest_path = argv[8];

    LeagueRegistryEntry entry;
    entry.participant =
        load_league_participant(std::move(config));
    entry.role =
        parse_league_participant_role(argv[3]);
    if (std::string(argv[7]) != "-") {
        entry.checkpoint_id = argv[7];
    }

    const std::string participant_id =
        entry.participant.participant_id;
    registry.register_entry(std::move(entry));
    save_registry_file(registry, registry_path);

    std::cout << "registered participant="
              << participant_id
              << " registry=" << registry_path << '\n';
    return 0;
}

/*
{
  "責務": { "command_summarize": "game log から集計の成果物（kadoka.league_summary.v1）を作る（#196）" },
  "処理": [
    "game log を1行ずつ読み、絞り込みに合う対局だけを集計する",
    "入力ファイル全体の fingerprint を成果物に書き、同じ入力から同じ成果物を作れるようにする"
  ],
  "引数": { "argv": "summarize と入力・出力の場所、任意の --board と --time-profile" },
  "戻り値": "終了コード。使い方の誤りは 2、読み書きの失敗は例外で 1",
  "補足": ["出力が - の時は標準出力へ書く"]
}
*/
int command_summarize(int argc, char** argv) {
    if (argc < 4) {
        print_usage();
        return 2;
    }

    LeagueMetricsOptions options;
    for (int index = 4; index < argc; index += 2) {
        const std::string option = argv[index];
        if (index + 1 >= argc) {
            print_usage();
            return 2;
        }
        if (option == "--board") {
            options.filter.board_size =
                cli::parse_size_strict("--board", argv[index + 1], 1, cli::kSizeMax);
        } else if (option == "--time-profile") {
            options.filter.time_profile_fingerprint = argv[index + 1];
        } else {
            print_usage();
            return 2;
        }
    }

    std::ifstream input(argv[2], std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open game log: " + std::string(argv[2]));
    }
    const std::string content(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>());
    const std::string input_fingerprint = fingerprint_bytes(content);

    std::vector<LeagueGameRecord> games;
    std::size_t start = 0;
    while (start < content.size()) {
        std::size_t end = content.find('\n', start);
        if (end == std::string::npos) end = content.size();
        const std::string line = content.substr(start, end - start);
        if (!line.empty()) {
            games.push_back(parse_league_game_record(line));
        }
        start = end + 1;
    }

    const LeagueMetricsSummary summary = summarize_league_games(games, options);
    if (std::string(argv[3]) == "-") {
        write_league_summary_json(std::cout, summary, input_fingerprint);
    } else {
        std::ofstream output(argv[3], std::ios::binary);
        if (!output) {
            throw std::runtime_error("cannot write summary: " + std::string(argv[3]));
        }
        write_league_summary_json(output, summary, input_fingerprint);
    }
    return 0;
}

int command_registry_table(int argc, char** argv) {
    if (argc != 3) {
        print_usage();
        return 2;
    }

    const LeagueRegistry registry =
        load_registry_file(argv[2], false);
    std::cout << std::fixed << std::setprecision(2);
    for (const auto& entry : registry.entries()) {
        std::cout
            << "participant="
            << entry.participant.participant_id
            << " role="
            << league_participant_role_name(entry.role)
            << " checkpoint=" << entry.checkpoint_id
            << " board_size="
            << entry.participant.config.board_size
            << " rating=" << entry.rating.rating
            << " rd=" << entry.rating.deviation
            << " games=" << entry.rating.games
            << '\n';
    }
    return 0;
}

std::vector<LeagueRegistryPairing> make_registry_schedule(
    const LeagueRegistry& registry,
    const std::string& scheduler,
    std::size_t board_size,
    std::uint64_t seed,
    int argc,
    char** argv) {
    if (scheduler == "round_robin") {
        if (argc != 10) {
            throw std::invalid_argument(
                "round_robin scheduler takes no extra arguments");
        }
        return schedule_round_robin(registry, board_size);
    }
    if (scheduler == "random") {
        if (argc != 11) {
            throw std::invalid_argument(
                "random scheduler requires pair-count");
        }
        return schedule_random_matches(
            registry,
            board_size,
            cli::parse_size_strict("pair-count", argv[10], 1, cli::kSizeMax),
            seed);
    }
    if (scheduler == "rating_band") {
        if (argc != 12) {
            throw std::invalid_argument(
                "rating_band scheduler requires pair-count and max-rating-gap");
        }
        return schedule_rating_band(
            registry,
            board_size,
            cli::parse_size_strict("pair-count", argv[10], 1, cli::kSizeMax),
            cli::parse_finite_double_strict("max-rating-gap", argv[11], 0.0, 1000000.0),
            seed);
    }
    if (scheduler == "candidate_champion") {
        if (argc != 10) {
            throw std::invalid_argument(
                "candidate_champion scheduler takes no extra arguments");
        }
        return schedule_candidate_champion(
            registry,
            board_size);
    }
    if (scheduler == "candidate_hof") {
        if (argc != 10) {
            throw std::invalid_argument(
                "candidate_hof scheduler takes no extra arguments");
        }
        return schedule_candidate_hall_of_fame(
            registry,
            board_size);
    }
    throw std::invalid_argument(
        "unknown league scheduler: " + scheduler);
}

int command_registry_run(int argc, char** argv) {
    if (argc < 10 || argc > 12) {
        print_usage();
        return 2;
    }

    const std::string registry_path = argv[2];
    const std::string scheduler = argv[3];
    const std::size_t board_size =
        cli::parse_size_strict("board-size", argv[4], 1, cli::kSizeMax);

    LeagueRunConfig config;
    config.games_per_color =
        cli::parse_size_strict("games-per-color", argv[5], 1, cli::kSizeMax);
    config.seed = cli::parse_unsigned_strict("seed", argv[6], 0, cli::kUnsignedMax);
    config.collect_metrics = true;

    LeagueRegistry registry =
        load_registry_file(registry_path, false);
    const auto pairings = make_registry_schedule(
        registry,
        scheduler,
        board_size,
        config.seed,
        argc,
        argv);

    std::ofstream game_log_file;
    std::ofstream board_state_file;
    std::ofstream game_aux_file;
    LeagueRunOutputs outputs;

    if (std::string(argv[7]) != "-") {
        game_log_file.open(
            argv[7],
            std::ios::out | std::ios::trunc);
        if (!game_log_file) {
            throw std::runtime_error(
                "failed to open league game log");
        }
        outputs.game_log = &game_log_file;
    }

    const bool board_enabled =
        std::string(argv[8]) != "-";
    const bool aux_enabled =
        std::string(argv[9]) != "-";
    if (board_enabled != aux_enabled) {
        throw std::invalid_argument(
            "BoardState and GameAux outputs must be enabled together");
    }
    if (board_enabled) {
        board_state_file.open(
            argv[8],
            std::ios::out | std::ios::trunc);
        game_aux_file.open(
            argv[9],
            std::ios::out | std::ios::trunc);
        if (!board_state_file || !game_aux_file) {
            throw std::runtime_error(
                "failed to open league Game Record output");
        }
        outputs.board_state_output =
            &board_state_file;
        outputs.game_aux_output =
            &game_aux_file;
    }

    const LeagueRunResult result =
        run_registry_schedule(
            registry,
            board_size,
            pairings,
            config,
            outputs);
    save_registry_file(registry, registry_path);

    std::cout << "scheduler=" << scheduler
              << " pairings=" << pairings.size()
              << " games=" << result.games.size()
              << '\n';
    print_table(result.table);
    return 0;
}

int legacy_round_robin(int argc, char** argv) {
    if (argc < 8) {
        print_usage();
        return 2;
    }

    // 数値引数は厳密に parse する。不正値は対局前に拒否する（#53）
    const std::size_t board_size =
        cli::parse_size_strict("board-size", argv[1], 1, cli::kSizeMax);
    LeagueRunConfig run_config;
    run_config.games_per_color =
        cli::parse_size_strict("games-per-color", argv[2], 1, cli::kSizeMax);
    run_config.seed =
        cli::parse_unsigned_strict("seed", argv[3], 0, cli::kUnsignedMax);
    run_config.collect_metrics = true;

    std::ofstream game_log_file;
    std::ofstream dataset_file;
    std::ostream* game_log = nullptr;
    std::ostream* dataset = nullptr;

    if (std::string(argv[4]) != "-") {
        game_log_file.open(
            argv[4],
            std::ios::out | std::ios::trunc);
        if (!game_log_file) {
            throw std::runtime_error(
                "failed to open league game log");
        }
        game_log = &game_log_file;
    }
    if (std::string(argv[5]) != "-") {
        dataset_file.open(
            argv[5],
            std::ios::out | std::ios::trunc);
        if (!dataset_file) {
            throw std::runtime_error(
                "failed to open league position dataset");
        }
        dataset = &dataset_file;
    }

    std::vector<LeagueParticipant> participants;
    participants.reserve(
        static_cast<std::size_t>(argc - 6));
    for (int i = 6; i < argc; ++i) {
        LeagueParticipantConfig participant;
        participant.manifest_path = argv[i];
        participant.board_size = board_size;
        participant.seed =
            run_config.seed +
            static_cast<std::uint64_t>(i - 5);
        participants.push_back(
            load_league_participant(
                std::move(participant)));
    }

    const LeagueRunResult result =
        run_round_robin_league(
            participants,
            run_config,
            game_log,
            dataset);

    std::cout << "games="
              << result.games.size() << '\n';
    print_table(result.table);
    return 0;
}

/*
{
  "責務": { "command_registry_check": "Registry の各行を検査し、読めない行（manifest の欠落・fingerprint の不一致など）を一覧にする（#197）" },
  "処理": [
    "read_league_registry_jsonl_checked で読み、読めた行数と読めない行を表示する",
    "読めない行があれば終了コード 1 を返す。Registry は書き換えない"
  ],
  "引数": { "argv": "registry-check と Registry の場所" },
  "戻り値": "終了コード。すべて読めれば 0、読めない行があれば 1、使い方の誤りは 2"
}
*/
int command_registry_check(int argc, char** argv) {
    if (argc != 3) {
        print_usage();
        return 2;
    }
    std::ifstream input(argv[2]);
    if (!input) {
        throw std::runtime_error(
            "failed to open league registry: " + std::string(argv[2]));
    }
    const LeagueRegistryLoadResult loaded =
        read_league_registry_jsonl_checked(input);
    for (const LeagueRegistryUnavailable& item : loaded.unavailable) {
        std::cout << "unavailable line=" << item.line_number
                  << " participant=" << item.participant_id
                  << " reason=" << item.reason << '\n';
    }
    std::cout << "available=" << loaded.registry.entries().size()
              << " unavailable=" << loaded.unavailable.size() << '\n';
    return loaded.unavailable.empty() ? 0 : 1;
}

/*
{
  "責務": { "command_registry_regress": "現チャンピオンと Hall of Fame の回帰を実行し、結果と報告を書く（#197）" },
  "処理": [
    "Registry を検査付きで読み、読めない行が一つでもあれば何も対局せずに失敗する（fail closed）",
    "champion と hall_of_fame の組を作り、run_registry_schedule で対局する",
    "対局記録を game log へ、報告を kadoka.league_regression.v1 として書き、更新した Rating を Registry へ保存する"
  ],
  "引数": { "argv": "registry-regress と Registry・盤面・games-per-color・seed・game log・報告の場所" },
  "戻り値": "終了コード。使い方の誤りは 2、読み書きや欠落の失敗は例外で 1"
}
*/
int command_registry_regress(int argc, char** argv) {
    if (argc != 8) {
        print_usage();
        return 2;
    }

    const std::string registry_path = argv[2];
    const std::size_t board_size =
        cli::parse_size_strict("board-size", argv[3], 1, cli::kSizeMax);

    LeagueRunConfig config;
    config.games_per_color =
        cli::parse_size_strict("games-per-color", argv[4], 1, cli::kSizeMax);
    config.seed = cli::parse_unsigned_strict("seed", argv[5], 0, cli::kUnsignedMax);
    config.collect_metrics = true;

    LeagueRegistryLoadResult loaded;
    {
        // 読み終えたら閉じてから保存する（Windows では開いたままの registry を置き換えられない）
        std::ifstream registry_input(registry_path);
        if (!registry_input) {
            throw std::runtime_error(
                "failed to open league registry: " + registry_path);
        }
        loaded = read_league_registry_jsonl_checked(registry_input);
    }
    require_league_registry_complete(loaded);

    const std::vector<LeagueRegistryPairing> pairings =
        schedule_champion_hall_of_fame(loaded.registry, board_size);

    std::ofstream game_log_file;
    LeagueRunOutputs outputs;
    if (std::string(argv[6]) != "-") {
        game_log_file.open(argv[6], std::ios::out | std::ios::trunc);
        if (!game_log_file) {
            throw std::runtime_error("failed to open league game log");
        }
        outputs.game_log = &game_log_file;
    }

    const LeagueRunResult result = run_registry_schedule(
        loaded.registry,
        board_size,
        pairings,
        config,
        outputs);
    const LeagueRegressionReport report =
        build_league_regression_report(
            loaded.registry,
            board_size,
            pairings,
            result);

    if (std::string(argv[7]) == "-") {
        write_league_regression_json(report, std::cout);
    } else {
        std::ofstream report_file(argv[7], std::ios::out | std::ios::trunc);
        if (!report_file) {
            throw std::runtime_error("failed to open league regression report");
        }
        write_league_regression_json(report, report_file);
    }
    save_registry_file(loaded.registry, registry_path);

    std::cout << "games=" << result.games.size()
              << " opponents=" << report.rows.size() << '\n';
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            print_usage();
            return 0;
        }

        const std::string command = argv[1];
        if (command == "registry-add") {
            return command_registry_add(argc, argv);
        }
        if (command == "summarize") {
            return command_summarize(argc, argv);
        }
        if (command == "registry-table") {
            return command_registry_table(argc, argv);
        }
        if (command == "registry-run") {
            return command_registry_run(argc, argv);
        }
        if (command == "registry-check") {
            return command_registry_check(argc, argv);
        }
        if (command == "registry-regress") {
            return command_registry_regress(argc, argv);
        }
        return legacy_round_robin(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "AI League error: "
                  << error.what() << '\n';
        return 1;
    }
}
