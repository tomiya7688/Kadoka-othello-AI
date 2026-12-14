// PGN 棋譜を GameRecord へ変換し、件数・合法性・未終局の件数を集計する開発用ツール。
// データのパスは引数で受け、リポジトリ内のデータは参照しない。

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/pgn_import.hpp"

namespace pgn = kadoka::othello::pgn;

namespace {

/*
{
  "責務": { "usage": "使い方を標準エラーへ書く" },
  "処理": ["オプションと、PGN ファイルの指定方法を示す"],
  "引数": { "program": "実行ファイル名" }
}
*/
void usage(const char* program) {
    std::cerr << "使い方: " << program << " [--include-unfinished] [--details N] PGN_FILE...\n"
              << "  --include-unfinished  未終局の局も記録として数える（集計の既定は捨てる）\n"
              << "  --details N           捨てた局の理由を先頭 N 件まで表示する（既定 0）\n";
}

/*
{
  "責務": { "read_file": "ファイル全体をテキストとして読む" },
  "引数": { "path": "読むファイルのパス" },
  "戻り値": { "string": "ファイルの内容" },
  "エラー": { "std::runtime_error": "ファイルを開けない" }
}
*/
std::string read_file(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("ファイルを開けません: " + path);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

}  // namespace

/*
{
  "責務": { "main": "PGN ファイルを順に変換し、件数の集計を標準出力へ書く" },
  "処理": [
    "引数を読み、未終局の扱いと表示件数を決める",
    "各ファイルを読み、局ごとに変換して内訳へ足す",
    "変換できた記録は validate_game_record で検査し、失敗を数える",
    "集計を key=value の行で出す"
  ],
  "引数": { "argc": "引数の数", "argv": "引数の並び（PGN_FILE を1つ以上）" },
  "戻り値": { "int": "成功なら 0。使い方の誤りや読めないファイルがあれば 1" },
  "副作用": { "標準出力": "集計と、表示件数までの捨てた局の理由を書く" }
}
*/
int main(int argc, char** argv) {
    pgn::PgnConversionOptions options;
    std::size_t detail_limit = 0;
    std::vector<std::string> paths;

    for (int index = 1; index < argc; ++index) {
        const std::string arg = argv[index];
        if (arg == "--include-unfinished") {
            options.include_unfinished = true;
        } else if (arg == "--details" && index + 1 < argc) {
            detail_limit = static_cast<std::size_t>(std::stoull(argv[++index]));
        } else if (arg.rfind("--", 0) == 0) {
            usage(argv[0]);
            return 1;
        } else {
            paths.push_back(arg);
        }
    }
    if (paths.empty()) {
        usage(argv[0]);
        return 1;
    }

    pgn::PgnImportSummary summary;
    std::size_t validation_failed = 0;
    std::size_t shown = 0;
    try {
        for (const std::string& path : paths) {
            const std::string text = read_file(path);
            // 識別子はファイル名（拡張子なし）と局の順番から作る。対局者などの情報は使わない
            const std::string stem = std::filesystem::path(path).stem().string();
            const std::vector<pgn::PgnGame> games = pgn::parse_pgn_games(text);
            for (std::size_t index = 0; index < games.size(); ++index) {
                const std::string id = "pgn-" + stem + "-" + std::to_string(index + 1);
                const pgn::PgnConversion conversion = pgn::convert_pgn_game(games[index], id, options);
                summary.add(conversion);
                if (conversion.record && !kadoka::othello::validate_game_record(*conversion.record)) {
                    ++validation_failed;
                }
                if (conversion.status != pgn::PgnConversionStatus::Converted && shown < detail_limit) {
                    std::cout << "detail file=" << stem << " game=" << (index + 1) << " " << conversion.detail << '\n';
                    ++shown;
                }
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "エラー: " << error.what() << '\n';
        return 1;
    }

    std::cout << "files=" << paths.size() << '\n'
              << "games=" << summary.games << '\n'
              << "converted=" << summary.converted << '\n'
              << "unfinished=" << summary.unfinished << '\n'
              << "illegal=" << summary.illegal << '\n'
              << "malformed=" << summary.malformed << '\n'
              << "validation_failed=" << validation_failed << '\n'
              << "moves=" << summary.moves << '\n'
              << "passes=" << summary.passes << '\n'
              << "result_match=" << summary.result_match << '\n'
              << "result_mismatch=" << summary.result_mismatch << '\n'
              << "result_absent=" << summary.result_absent << '\n';
    return 0;
}
