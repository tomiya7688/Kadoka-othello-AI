#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/cli_number.hpp"
#include "kadoka_othello/headless.hpp"
#include "kadoka_othello/package.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/time_control.hpp"

using namespace kadoka::othello;

namespace {

// 組み込みのランダム AI の id。manifest を省いた時の既定の対局者として使う
constexpr const char* kBuiltinRandomId = "kadoka.random";

/*
{
  "責務": { "admit_builtin_random": "manifest を省いた組み込みのランダム AI が、対局の要求で使えるかを確かめる（#311）" },
  "処理": [
    "組み込みのランダム AI と同じ宣言（v1 の対応盤面 6・8・10 からの移行）を作る",
    "製品上の許可一覧を含めて、要求で使えるかを判定する"
  ],
  "引数": { "request": "対局の要求" },
  "戻り値": { "CapabilityCheck": "判定結果と理由" }
}
*/
CapabilityCheck admit_builtin_random(const MatchRequest& request) {
    const CapabilityDescriptor capability =
        migrate_v1_capability(kBuiltinRandomId, std::vector<std::size_t>{6, 8, 10});
    return check_mode_selection(kBuiltinRandomId, capability, request);
}

/*
{
  "責務": { "report_rejection": "拒否の理由を、機械可読な 1 行として標準エラーへ出す（#311）" },
  "引数": {
    "side": "black または white",
    "ai_id": "拒否された AI の id",
    "role": "対局の役割の名前",
    "check": "拒否の判定結果"
  },
  "副作用": "標準エラーへ 1 行書く",
  "補足": ["対局の記録・出力ファイルは作らない。拒否は開始前に行う"]
}
*/
void report_rejection(
    const char* side,
    const std::string& ai_id,
    const MatchRequest& request,
    const std::string& role,
    const CapabilityCheck& check) {
    std::cerr << "reject=" << capability_error_name(check.error)
              << " side=" << side
              << " ai=" << ai_id
              << " board_size=" << request.board_size
              << " role=" << role << '\n';
}

}  // namespace

int main(int argc, char** argv) {
    HeadlessConfig config;
    std::string output_path;
    std::string black_manifest_path;
    std::string white_manifest_path;
    std::string board_state_path;
    std::string game_aux_path;
    std::string role_name = "player";

    // 数値引数は厳密に parse し、不正値（abc・12junk・負数・範囲外）は対局前に拒否する（#53）
    try {
        if (argc >= 2) config.games = cli::parse_size_strict("games", argv[1], 1, cli::kSizeMax);
        if (argc >= 3) config.board_size = cli::parse_size_strict("board_size", argv[2], 1, cli::kSizeMax);
        if (argc >= 5) config.seed = cli::parse_unsigned_strict("seed", argv[4], 0, cli::kUnsignedMax);
    } catch (const std::invalid_argument& error) {
        std::cerr << "invalid argument: " << error.what() << '\n';
        return 2;
    }
    if (argc >= 4 && std::string(argv[3]) != "-") output_path = argv[3];
    if (argc >= 6 && std::string(argv[5]) != "-") black_manifest_path = argv[5];
    if (argc >= 7 && std::string(argv[6]) != "-") white_manifest_path = argv[6];
    if (argc >= 8 && std::string(argv[7]) != "-") board_state_path = argv[7];
    if (argc >= 9 && std::string(argv[8]) != "-") game_aux_path = argv[8];
    // 第 9 引数は対局の役割。省略時は通常の対局（player）。内部用途は benchmark などを明示する（#311）
    if (argc >= 10 && std::string(argv[9]) != "-") role_name = argv[9];

    // 第 10 引数は時間制御（例: move=500,policy=auto_move）。'-' と省略は無制限。不正なら対局前に拒否する（#454）
    // 第 10 引数が有効なら CLI が優先で、両対局者に同じ値を適用する。無ければ各 manifest の time_control を使う
    const bool cli_time_control = argc >= 11 && std::string(argv[10]) != "-";
    if (cli_time_control) {
        try {
            config.time_control = parse_time_control_spec(argv[10]);
        } catch (const std::invalid_argument& error) {
            std::cerr << "invalid time control: " << error.what() << '\n';
            return 2;
        }
    }

    if (board_state_path.empty() != game_aux_path.empty()) {
        std::cerr << "BoardState and GameAux record paths must be supplied together\n";
        return 2;
    }

    const std::optional<AIRole> role = parse_ai_role_name(role_name);
    if (!role) {
        std::cerr << "unknown match role: " << role_name << '\n';
        return 2;
    }

    // 開始前の判定。拒否なら AI を読み込まず、出力ファイルも作らない（#311）
    const MatchRequest request{config.board_size, GameVariant::Standard, *role};
    std::optional<AIPackageManifest> black_manifest;
    std::optional<AIPackageManifest> white_manifest;
    try {
        if (black_manifest_path.empty() && white_manifest_path.empty()) {
            // 組み込みの両側は同じ宣言なので、判定は 1 回で足りる
            const CapabilityCheck check = admit_builtin_random(request);
            if (!check.ok) {
                report_rejection("black", kBuiltinRandomId, request, role_name, check);
                return 2;
            }
        } else {
            const std::string default_random_manifest = "official/packages/random/manifest.json";
            if (black_manifest_path.empty()) black_manifest_path = default_random_manifest;
            if (white_manifest_path.empty()) white_manifest_path = default_random_manifest;

            black_manifest = load_ai_manifest(black_manifest_path);
            white_manifest = load_ai_manifest(white_manifest_path);
            // 黒と白の両方を、開始前に確かめる。片方でも拒否なら対局を始めない
            const CapabilityCheck black_check = check_ai_admission(*black_manifest, request);
            if (!black_check.ok) {
                report_rejection("black", black_manifest->id, request, role_name, black_check);
                return 2;
            }
            const CapabilityCheck white_check = check_ai_admission(*white_manifest, request);
            if (!white_check.ok) {
                report_rejection("white", white_manifest->id, request, role_name, white_check);
                return 2;
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }

    std::ofstream output;
    std::ostream* dataset_stream = nullptr;
    if (!output_path.empty()) {
        output.open(output_path, std::ios::out | std::ios::trunc);
        if (!output) {
            std::cerr << "failed to open dataset output: " << output_path << '\n';
            return 1;
        }
        dataset_stream = &output;
    }

    std::ofstream board_state_output;
    std::ofstream game_aux_output;
    std::ostream* board_state_stream = nullptr;
    std::ostream* game_aux_stream = nullptr;
    if (!board_state_path.empty()) {
        board_state_output.open(board_state_path, std::ios::out | std::ios::trunc);
        game_aux_output.open(game_aux_path, std::ios::out | std::ios::trunc);
        if (!board_state_output || !game_aux_output) {
            std::cerr << "failed to open Game Record output\n";
            return 1;
        }
        board_state_stream = &board_state_output;
        game_aux_stream = &game_aux_output;
    }

    try {
        HeadlessSummary summary;
        if (!black_manifest || !white_manifest) {
            summary = run_random_games(
                config,
                dataset_stream,
                board_state_stream,
                game_aux_stream);
        } else {
            LoadedAIPackage black_package = load_ai_package(*black_manifest);
            LoadedAIPackage white_package = load_ai_package(*white_manifest);
            // 対局の実体は、この実行の中で 1 組だけ作る
            const auto black = black_package.create_match_instance(
                MatchAIContext{"", black_package.manifest.id, config.seed == 0 ? 1 : config.seed});
            const auto white = white_package.create_match_instance(
                MatchAIContext{"", white_package.manifest.id, config.seed == 0 ? 2 : config.seed + 1});

            // CLI の指定が無い時だけ、各対局者の manifest の time_control をその対局者に適用する（優先順位は関数に集約）
            apply_manifest_time_controls(
                config, cli_time_control, black_manifest->time_control, white_manifest->time_control);
            summary = run_games(
                config,
                AIPackage{black.get()},
                AIPackage{white.get()},
                dataset_stream,
                board_state_stream,
                game_aux_stream);
        }

        std::cout << "games=" << summary.games
                  << " black_wins=" << summary.black_wins
                  << " white_wins=" << summary.white_wins
                  << " draws=" << summary.draws
                  << " invalid_attempts=" << summary.invalid_move_attempts << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }

    return 0;
}
