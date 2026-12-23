#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/cli_number.hpp"
#include "kadoka_othello/league.hpp"
#include "kadoka_othello/league_registry.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/league_metrics.hpp"
#include "kadoka_othello/league_regression.hpp"
#include "kadoka_othello/promotion.hpp"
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
        << "Promotion (Champion vs Candidate, one run):\n"
        << "  kadoka_ai_league promotion-run <registry.jsonl> "
        << "<champion-ids> <candidate-ids> <games-per-color> <seed> "
        << "<decision.json|-> [--reproducible] [--min-score-rate <0-1>] "
        << "[--min-confidence-lower <0-1>]\n"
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

/*
{
  "責務": { "split_participant_ids": "カンマ区切りの participant_id 列を順に取り出す" },
  "処理": [
    "カンマで区切り、各要素を取り出す",
    "空の要素（空文字列・連続したカンマ・末尾のカンマ）があれば拒否する"
  ],
  "引数": { "text": "カンマ区切りの participant_id 列" },
  "戻り値": { "vector<string>": "取り出した participant_id の列（順序は入力どおり）" },
  "エラー": { "std::invalid_argument": "空の participant_id が一つでもある時" }
}
*/
std::vector<std::string> split_participant_ids(const std::string& text) {
    std::vector<std::string> ids;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = text.find(',', start);
        const std::string id = text.substr(
            start,
            comma == std::string::npos ? std::string::npos : comma - start);
        if (id.empty()) {
            throw std::invalid_argument("empty participant_id in list: " + text);
        }
        ids.push_back(id);
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return ids;
}

/*
{
  "責務": { "command_promotion_run": "Champion と Candidate を一度だけ評価し、昇格判定を適用して結果を書く（Issue #39・#5 の自動評価フローを CLI から通す）" },
  "処理": [
    "Registry を検査付きで読み、読めない行が一つでもあれば何も対局せずに失敗する（fail closed）",
    "champion-ids と candidate-ids を順に組にし、組ごとの盤面サイズが一致することを確かめる",
    "組の盤面サイズを Profile の盤面サイズとして一つの Profile（cli-promotion）を作る",
    "ChampionRegistry に Profile を登録し、Champion を bootstrap し、Candidate を登録する",
    "evaluate_candidate_generation で盤面サイズごとに対局し、decide_promotion で判定し、apply_decision で適用する",
    "判定（decision）を JSON で書き、更新した League Registry を保存する",
    "標準出力の最後の行に promoted=true/false を出す"
  ],
  "引数": {
    "argv": "promotion-run と Registry・champion-ids・candidate-ids・games-per-color・seed・decision の場所・任意のオプション",
    "--reproducible": "Candidate の再現性を確認済みとして扱う。付けない時は既定の Profile（require_reproducible）で棄却される（fail closed）",
    "--min-score-rate": "昇格に必要な候補の得点率の閾値（0 以上 1 以下）。省くと既定の 0.55",
    "--min-confidence-lower": "昇格に必要な信頼区間の下限の閾値（0 以上 1 以下）。省くと既定の 0.50"
  },
  "戻り値": "終了コード。使い方の誤りは 2、読み書きや欠落の失敗は例外で 1。判定の結果（昇格・棄却）は終了コードに含めない",
  "副作用": {
    "League Registry": "対局の Rating と、判定が一致した時の Champion・Candidate の役割を保存する",
    "decision の出力先": "判定 JSON を書く（- の時は標準出力）"
  },
  "補足": [
    "ChampionRegistry の状態は永続化していない。この実行の中だけで Champion を bootstrap し、役割は League Registry の役割として残す",
    "盤面サイズごとに champion と candidate の参加者を一人ずつ指定する"
  ]
}
*/
int command_promotion_run(int argc, char** argv) {
    if (argc < 8) {
        print_usage();
        return 2;
    }
    bool reproducible = false;
    std::optional<double> min_score_rate;
    std::optional<double> min_confidence_lower_bound;
    for (int i = 8; i < argc;) {
        const std::string option = argv[i];
        if (option == "--reproducible") {
            reproducible = true;
            ++i;
            continue;
        }
        if ((option == "--min-score-rate" ||
             option == "--min-confidence-lower") &&
            i + 1 < argc) {
            // 閾値は 0 以上 1 以下の有限な数だけ受け付ける。読めない値は使い方の誤りとして 2 を返す
            const std::string text = argv[i + 1];
            char* end = nullptr;
            const double value = std::strtod(text.c_str(), &end);
            if (end == text.c_str() || *end != '\0' ||
                !std::isfinite(value) || value < 0.0 || value > 1.0) {
                print_usage();
                return 2;
            }
            if (option == "--min-score-rate") {
                min_score_rate = value;
            } else {
                min_confidence_lower_bound = value;
            }
            i += 2;
            continue;
        }
        print_usage();
        return 2;
    }

    const std::string registry_path = argv[2];
    const std::vector<std::string> champion_ids = split_participant_ids(argv[3]);
    const std::vector<std::string> candidate_ids = split_participant_ids(argv[4]);
    const std::size_t games_per_color =
        cli::parse_size_strict("games-per-color", argv[5], 1, cli::kSizeMax);
    const std::uint64_t seed =
        cli::parse_unsigned_strict("seed", argv[6], 0, cli::kUnsignedMax);
    const std::string decision_path = argv[7];

    LeagueRegistryLoadResult loaded;
    {
        // 読み終えてから対局と保存を行う（Windows では開いたままの registry を置き換えられない）
        std::ifstream registry_input(registry_path);
        if (!registry_input) {
            throw std::runtime_error(
                "failed to open league registry: " + registry_path);
        }
        loaded = read_league_registry_jsonl_checked(registry_input);
    }
    require_league_registry_complete(loaded);
    LeagueRegistry& league = loaded.registry;

    if (champion_ids.size() != candidate_ids.size()) {
        throw std::invalid_argument(
            "champion-ids and candidate-ids must have the same length");
    }

    std::vector<std::size_t> board_sizes;
    for (std::size_t i = 0; i < champion_ids.size(); ++i) {
        const LeagueRegistryEntry* champion = league.find(champion_ids[i]);
        const LeagueRegistryEntry* candidate = league.find(candidate_ids[i]);
        if (champion == nullptr || candidate == nullptr) {
            throw std::invalid_argument(
                "promotion participant is missing from League Registry");
        }
        const std::size_t champion_size =
            champion->participant.config.board_size;
        if (champion_size != candidate->participant.config.board_size) {
            throw std::invalid_argument(
                "champion and candidate must use the same board size");
        }
        board_sizes.push_back(champion_size);
    }
    std::sort(board_sizes.begin(), board_sizes.end());
    board_sizes.erase(
        std::unique(board_sizes.begin(), board_sizes.end()),
        board_sizes.end());

    PromotionProfile profile;
    profile.profile_id = "cli-promotion";
    profile.board_sizes = board_sizes;
    profile.games_per_color = games_per_color;
    if (min_score_rate) {
        profile.thresholds.min_score_rate = *min_score_rate;
    }
    if (min_confidence_lower_bound) {
        profile.thresholds.min_confidence_lower_bound = *min_confidence_lower_bound;
    }

    ModelGeneration champion_generation;
    champion_generation.generation_id = generate_generation_id();
    champion_generation.profile_id = profile.profile_id;
    champion_generation.participant_ids = champion_ids;

    ModelGeneration candidate_generation;
    candidate_generation.generation_id = generate_generation_id();
    candidate_generation.profile_id = profile.profile_id;
    candidate_generation.participant_ids = candidate_ids;
    // 系譜: Candidate は初代 Champion の子（世代番号 1）（#216）
    candidate_generation.parent_generation_id = champion_generation.generation_id;
    candidate_generation.generation_index = champion_generation.generation_index + 1;
    candidate_generation.reproducibility.seed = seed;
    candidate_generation.reproducibility.reproducible = reproducible;

    ChampionRegistry promotions;
    promotions.register_profile(profile);
    promotions.bootstrap_champion(champion_generation, league);
    promotions.register_candidate(candidate_generation, league);

    const ModelGeneration champion_snapshot = *promotions.current_champion(profile.profile_id);
    const ModelGeneration candidate_snapshot = *promotions.find_generation(candidate_generation.generation_id);
    const PromotionEvaluation evaluation = evaluate_candidate_generation(
        league,
        profile,
        champion_snapshot,
        candidate_snapshot,
        PromotionSupplementalMetrics{},
        seed);
    const PromotionDecision judged = decide_promotion(
        profile,
        candidate_snapshot,
        evaluation);
    const PromotionDecision applied = promotions.apply_decision(judged, league);

    if (decision_path == "-") {
        std::cout << promotion_decision_to_json(applied) << '\n';
    } else {
        std::ofstream decision_file(decision_path, std::ios::out | std::ios::trunc);
        if (!decision_file) {
            throw std::runtime_error("failed to open promotion decision");
        }
        decision_file << promotion_decision_to_json(applied) << '\n';
    }
    save_registry_file(league, registry_path);

    std::cout << "promoted=" << (applied.promoted ? "true" : "false")
              << " decision_id=" << applied.decision_id << '\n';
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
        if (command == "promotion-run") {
            return command_promotion_run(argc, argv);
        }
        return legacy_round_robin(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "AI League error: "
                  << error.what() << '\n';
        return 1;
    }
}
