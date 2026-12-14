#include "kadoka_othello/external_engine_adapter.hpp"

#include "kadoka_othello/rules.hpp"

#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::othello {
namespace {

// 入出力ファイルの名前（work_dir の直下に置く）
constexpr const char* kInputFileName = "kadoka_external_input.txt";
constexpr const char* kOutputFileName = "kadoka_external_output.txt";

/*
{
  "責務": { "require_spec": "engine の設定が実行の前提を満たすか確認する" },
  "引数": { "spec": "確認する設定" },
  "エラー": "ライセンス未確認、または必須項目が空なら std::invalid_argument"
}
*/
void require_spec(const ExternalEngineSpec& spec) {
    // 安全側の既定: ライセンスが確認できていない engine は動かさない
    if (!spec.license_confirmed) {
        throw std::invalid_argument("外部 engine のライセンスが確認されていないため実行しません");
    }
    if (spec.id.empty() || spec.version.empty() || spec.command.empty() || spec.license_spdx.empty() ||
        spec.work_dir.empty()) {
        throw std::invalid_argument("外部 engine の id・version・command・license_spdx・work_dir は必須です");
    }
}

/*
{
  "責務": { "parse_result_line": "出力の1行を結果に変換する。形式と合法性を確かめる" },
  "引数": {
    "line": "出力の1行",
    "legal": "その局面の合法手",
    "line_no": "エラー表示用の行番号（1 始まり）"
  },
  "戻り値": { "ExternalEngineResult": "手と評価値" },
  "エラー": "形式が不正、手が合法でない、パスなのに合法手がある時は std::runtime_error"
}
*/
ExternalEngineResult parse_result_line(const std::string& line, const std::vector<Position>& legal,
                                       std::size_t line_no, std::size_t board_size) {
    std::istringstream in(line);
    std::string head;
    in >> head;
    ExternalEngineResult result;
    if (head == "pass") {
        std::string score_text;
        in >> score_text;
        if (!legal.empty()) {
            throw std::runtime_error("外部 engine がパスを返しましたが合法手があります（行 " +
                                     std::to_string(line_no) + "）");
        }
        result.score = std::stoll(score_text);
        return result;
    }
    // 手の形式: row col score。範囲の外や非数は拒否する
    std::string col_text;
    std::string score_text;
    in >> col_text >> score_text;
    std::size_t row = 0;
    std::size_t col = 0;
    try {
        row = static_cast<std::size_t>(std::stoull(head));
        col = static_cast<std::size_t>(std::stoull(col_text));
        result.score = std::stoll(score_text);
    } catch (const std::exception&) {
        throw std::runtime_error("外部 engine の出力の形式が不正です（行 " + std::to_string(line_no) + "）");
    }
    if (row >= board_size || col >= board_size) {
        throw std::runtime_error("外部 engine の手が盤の外です（行 " + std::to_string(line_no) + "）");
    }
    const Position move{row, col};
    bool is_legal = false;
    for (const Position& candidate : legal) {
        if (candidate == move) {
            is_legal = true;
            break;
        }
    }
    if (!is_legal) {
        throw std::runtime_error("外部 engine が合法でない手を返しました（行 " + std::to_string(line_no) + "）");
    }
    result.move = move;
    return result;
}

} // namespace

std::string encode_external_engine_request_line(const Board& board, Player side) {
    std::string line;
    const std::size_t n = board.size();
    line.reserve(n * n + 2);
    for (std::size_t row = 0; row < n; ++row) {
        for (std::size_t col = 0; col < n; ++col) {
            switch (board.at(Position{row, col})) {
            case Cell::Black:
                line.push_back('X');
                break;
            case Cell::White:
                line.push_back('O');
                break;
            case Cell::Empty:
                line.push_back('.');
                break;
            }
        }
    }
    line.push_back(' ');
    line.push_back(side == Player::Black ? 'X' : 'O');
    return line;
}

std::vector<ExternalEngineResult> run_external_engine_batch(
    const ExternalEngineSpec& spec,
    const std::vector<ExternalEngineRequest>& requests) {
    require_spec(spec);
    if (requests.empty()) {
        return {};
    }

    const std::string input_path = spec.work_dir + "/" + kInputFileName;
    const std::string output_path = spec.work_dir + "/" + kOutputFileName;
    {
        std::ofstream input(input_path, std::ios::binary | std::ios::trunc);
        if (!input) {
            throw std::runtime_error("外部 engine の入力ファイルを書けません: " + input_path);
        }
        for (const ExternalEngineRequest& request : requests) {
            input << encode_external_engine_request_line(request.board, request.side) << '\n';
        }
    }

    const std::string command = spec.command + " \"" + input_path + "\" > \"" + output_path + "\"";
    if (std::system(command.c_str()) != 0) {
        throw std::runtime_error("外部 engine の実行に失敗しました: " + spec.id);
    }

    std::ifstream output(output_path, std::ios::binary);
    if (!output) {
        throw std::runtime_error("外部 engine の出力ファイルを読めません: " + output_path);
    }
    std::vector<ExternalEngineResult> results;
    results.reserve(requests.size());
    std::string line;
    std::size_t line_no = 0;
    while (std::getline(output, line)) {
        ++line_no;
        if (line_no > requests.size()) {
            throw std::runtime_error("外部 engine の出力の行数が入力より多い");
        }
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const ExternalEngineRequest& request = requests[line_no - 1];
        const std::vector<Position> legal = rules::legal_moves(request.board, request.side);
        results.push_back(parse_result_line(line, legal, line_no, request.board.size()));
    }
    if (results.size() != requests.size()) {
        throw std::runtime_error("外部 engine の出力の行数が入力と一致しない");
    }
    return results;
}

} // namespace kadoka::othello
