// PGN 棋譜から残り空きマスが範囲内の局面を抜き出し、対局単位で holdout と train に分ける開発用ツール。
// データのパスは引数で受け、リポジトリ内のデータは参照しない。出力は BoardState JSONL。

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/holdout_eval.hpp"
#include "kadoka_othello/pgn_import.hpp"

namespace pgn = kadoka::othello::pgn;
namespace holdout = kadoka::othello::holdout;
using kadoka::othello::BoardStateRecord;

namespace {

/*
{
  "責務": { "usage": "使い方を標準エラーへ書く" },
  "処理": ["オプションと、PGN ファイルの指定方法を示す"],
  "引数": { "program": "実行ファイル名" }
}
*/
void usage(const char* program) {
    std::cerr << "使い方: " << program
              << " [--empties MIN-MAX] [--holdout-permille P] [--seed S]"
              << " [--holdout-out PATH] [--train-out PATH] PGN_FILE...\n"
              << "  --empties MIN-MAX      残り空きマス数の範囲（両端を含む。既定 1-16）\n"
              << "  --holdout-permille P   holdout に入れる対局の割合（1000分率。既定 100）\n"
              << "  --seed S               対局の分割の鍵（既定 1）\n"
              << "  --holdout-out PATH     holdout の BoardState JSONL の出力先（省略時は書かない）\n"
              << "  --train-out PATH       train の BoardState JSONL の出力先（省略時は書かない）\n";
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

/*
{
  "責務": { "parse_empty_range": "MIN-MAX の形式の文字列を残り空きマスの範囲にする" },
  "引数": { "text": "例: 1-16" },
  "戻り値": { "EmptyRange": "両端を含む範囲" },
  "エラー": { "std::invalid_argument": "形式が不正、または MIN が MAX を超える" }
}
*/
holdout::EmptyRange parse_empty_range(const std::string& text) {
    const std::size_t dash = text.find('-');
    if (dash == std::string::npos) {
        throw std::invalid_argument("--empties は MIN-MAX の形式で指定してください");
    }
    holdout::EmptyRange range;
    range.min_empties = static_cast<std::size_t>(std::stoull(text.substr(0, dash)));
    range.max_empties = static_cast<std::size_t>(std::stoull(text.substr(dash + 1)));
    if (range.min_empties > range.max_empties) {
        throw std::invalid_argument("--empties の MIN が MAX を超えています");
    }
    return range;
}

/*
{
  "責務": { "ExtractCounts": "抽出の件数を、側ごとと残り空きマス数ごとに保持する" },
  "フィールド": {
    "games_read": "読んだ局数",
    "games_converted": "GameRecord にできた局数（未終局・非合法・解釈不能は除く）",
    "positions": "範囲内の局面数（側ごと）",
    "games": "範囲内の局面を1つ以上持つ局数（側ごと）",
    "holdout_by_empties": "holdout の局面数を残り空きマス数ごとに数える"
  }
}
*/
struct ExtractCounts {
    std::size_t games_read{};
    std::size_t games_converted{};
    std::size_t train_positions{};
    std::size_t holdout_positions{};
    std::size_t train_games{};
    std::size_t holdout_games{};
    std::map<std::size_t, std::size_t> holdout_by_empties;
};

/*
{
  "責務": { "extract_file": "1つの PGN ファイルを読み、範囲内の局面を側ごとに書き出す" },
  "処理": [
    "各局を変換し、GameRecord にできた局だけを使う",
    "局ごとに対局IDで側を決め、範囲内の局面をその側の出力へ書く（局面単位では振り分けない）",
    "出力先が空なら書かず、件数だけを数える"
  ],
  "引数": {
    "path": "PGN ファイルのパス",
    "range": "残り空きマス数の範囲",
    "rule": "対局単位の分割規則",
    "holdout_out": "holdout の出力先。空なら書かない",
    "train_out": "train の出力先。空なら書かない",
    "counts": "件数の集計"
  },
  "副作用": { "holdout_out・train_out": "局面の JSONL 行が追記される（ファイルは呼び出し側が開く）" }
}
*/
void extract_file(
    const std::string& path,
    holdout::EmptyRange range,
    const holdout::HoldoutSplitRule& rule,
    std::ostream* holdout_out,
    std::ostream* train_out,
    ExtractCounts& counts) {
    const std::string text = read_file(path);
    // 識別子はファイル名（拡張子なし）と局の順番から作る。対局者などの情報は使わない
    const std::string stem = std::filesystem::path(path).stem().string();
    const std::vector<pgn::PgnGame> games = pgn::parse_pgn_games(text);
    const pgn::PgnConversionOptions options{};

    for (std::size_t index = 0; index < games.size(); ++index) {
        ++counts.games_read;
        const std::string id = "pgn-" + stem + "-" + std::to_string(index + 1);
        const pgn::PgnConversion conversion = pgn::convert_pgn_game(games[index], id, options);
        if (conversion.status != pgn::PgnConversionStatus::Converted || !conversion.record) {
            continue;
        }
        ++counts.games_converted;

        const holdout::HoldoutSide side = holdout::assign_game_split(id, rule);
        std::ostream* output = side == holdout::HoldoutSide::Holdout ? holdout_out : train_out;
        std::size_t in_range = 0;
        for (const BoardStateRecord& state : holdout::replay_game_states(*conversion.record)) {
            if (!holdout::in_empty_range(state.state, range)) {
                continue;
            }
            ++in_range;
            if (side == holdout::HoldoutSide::Holdout) {
                ++counts.holdout_positions;
                ++counts.holdout_by_empties[holdout::count_empties(state.state)];
            } else {
                ++counts.train_positions;
            }
            if (output != nullptr) {
                *output << kadoka::othello::board_state_record_to_json(state) << '\n';
            }
        }
        if (in_range > 0) {
            if (side == holdout::HoldoutSide::Holdout) {
                ++counts.holdout_games;
            } else {
                ++counts.train_games;
            }
        }
    }
}

}  // namespace

/*
{
  "責務": { "main": "PGN を読み、残り空きマスの範囲内の局面を対局単位で holdout と train に分けて書き出す" },
  "処理": [
    "引数を読み、範囲・分割規則・出力先を決める",
    "各 PGN ファイルを extract_file で処理する",
    "件数を key=value の行で標準出力へ書く"
  ],
  "引数": { "argc": "引数の数", "argv": "引数の並び（PGN_FILE を1つ以上）" },
  "戻り値": { "int": "成功なら 0。使い方の誤りや読めないファイルがあれば 1" },
  "副作用": { "標準出力": "件数を書く。出力先のファイルを作成・上書きする" }
}
*/
int main(int argc, char** argv) {
    holdout::EmptyRange range{1, 16};
    holdout::HoldoutSplitRule rule;
    std::string holdout_path;
    std::string train_path;
    std::vector<std::string> paths;

    try {
        for (int index = 1; index < argc; ++index) {
            const std::string arg = argv[index];
            if (arg == "--empties" && index + 1 < argc) {
                range = parse_empty_range(argv[++index]);
            } else if (arg == "--holdout-permille" && index + 1 < argc) {
                rule.holdout_permille = static_cast<std::uint32_t>(std::stoul(argv[++index]));
            } else if (arg == "--seed" && index + 1 < argc) {
                rule.seed = std::stoull(argv[++index]);
            } else if (arg == "--holdout-out" && index + 1 < argc) {
                holdout_path = argv[++index];
            } else if (arg == "--train-out" && index + 1 < argc) {
                train_path = argv[++index];
            } else if (arg.rfind("--", 0) == 0) {
                usage(argv[0]);
                return 1;
            } else {
                paths.push_back(arg);
            }
        }
    } catch (const std::exception& error) {
        std::cerr << "エラー: " << error.what() << '\n';
        return 1;
    }
    if (paths.empty() || rule.holdout_permille > 1000) {
        usage(argv[0]);
        return 1;
    }

    std::ofstream holdout_file;
    std::ofstream train_file;
    std::ostream* holdout_out = nullptr;
    std::ostream* train_out = nullptr;
    if (!holdout_path.empty()) {
        holdout_file.open(holdout_path, std::ios::trunc);
        if (!holdout_file) {
            std::cerr << "出力を開けません: " << holdout_path << '\n';
            return 1;
        }
        holdout_out = &holdout_file;
    }
    if (!train_path.empty()) {
        train_file.open(train_path, std::ios::trunc);
        if (!train_file) {
            std::cerr << "出力を開けません: " << train_path << '\n';
            return 1;
        }
        train_out = &train_file;
    }

    ExtractCounts counts;
    try {
        for (const std::string& path : paths) {
            extract_file(path, range, rule, holdout_out, train_out, counts);
        }
    } catch (const std::exception& error) {
        std::cerr << "エラー: " << error.what() << '\n';
        return 1;
    }

    std::cout << "files=" << paths.size() << '\n'
              << "empties_min=" << range.min_empties << '\n'
              << "empties_max=" << range.max_empties << '\n'
              << "holdout_permille=" << rule.holdout_permille << '\n'
              << "seed=" << rule.seed << '\n'
              << "games_read=" << counts.games_read << '\n'
              << "games_converted=" << counts.games_converted << '\n'
              << "train_games=" << counts.train_games << '\n'
              << "train_positions=" << counts.train_positions << '\n'
              << "holdout_games=" << counts.holdout_games << '\n'
              << "holdout_positions=" << counts.holdout_positions << '\n';
    for (const auto& [empties, count] : counts.holdout_by_empties) {
        std::cout << "holdout_empties_" << empties << "=" << count << '\n';
    }
    return 0;
}
