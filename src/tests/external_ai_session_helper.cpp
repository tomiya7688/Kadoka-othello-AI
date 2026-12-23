#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/external_ai_session.hpp"
#include "kadoka_othello/rules.hpp"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

enum class Mode {
    Normal,
    Illegal,
    Malformed,
    Exit,
    Timeout,
    Pass,
    Error,
    BadPolicy,
    BadMetric,
    NoAck,
    Late,
    Drip,
    Stubborn,
    BytesExact,
    BytesOver,
    LinesExact,
    LinesOver,
    LineExact,
    LineOver,
};

Mode parse_mode(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--mode=illegal") return Mode::Illegal;
        if (arg == "--mode=malformed") return Mode::Malformed;
        if (arg == "--mode=exit") return Mode::Exit;
        if (arg == "--mode=timeout") return Mode::Timeout;
        if (arg == "--mode=pass") return Mode::Pass;
        if (arg == "--mode=error") return Mode::Error;
        if (arg == "--mode=badpolicy") return Mode::BadPolicy;
        if (arg == "--mode=badmetric") return Mode::BadMetric;
        if (arg == "--mode=noack") return Mode::NoAck;
        if (arg == "--mode=late") return Mode::Late;
        if (arg == "--mode=drip") return Mode::Drip;
        if (arg == "--mode=stubborn") return Mode::Stubborn;
        if (arg == "--mode=bytes-exact") return Mode::BytesExact;
        if (arg == "--mode=bytes-over") return Mode::BytesOver;
        if (arg == "--mode=lines-exact") return Mode::LinesExact;
        if (arg == "--mode=lines-over") return Mode::LinesOver;
        if (arg == "--mode=line-exact") return Mode::LineExact;
        if (arg == "--mode=line-over") return Mode::LineOver;
    }
    return Mode::Normal;
}

/*
{
  "責務": { "run_oneshot_fixture": "legacy_oneshot の応答（合法手の move 行 1 つ）を --kadoka-output へ書く（#148 の計測用）" },
  "処理": [
    "--kadoka-input の盤面を読み、合法手の先頭を選ぶ",
    "--kadoka-output が無い・盤面に合法手が無い時は失敗の終了コードを返す"
  ],
  "引数": { "argc・argv": "main の引数。--kadoka-input と --kadoka-output を探す" },
  "戻り値": { "int": "引数が無い時は -1（persistent の応答へ進む）。成功は 0、失敗は正の終了コード" },
  "例外": "盤面の JSON が読めない時は parse_core_state_json の例外をそのまま送出する",
  "副作用": "--kadoka-output のファイルを書く"
}
*/
int run_oneshot_fixture(int argc, char** argv) {
    using namespace kadoka::othello;
    std::string input_path;
    std::string output_path;
    for (int i = 1; i + 1 < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--kadoka-input") input_path = argv[i + 1];
        if (arg == "--kadoka-output") output_path = argv[i + 1];
    }
    if (input_path.empty() && output_path.empty()) return -1;
    if (input_path.empty() || output_path.empty()) return 19;

    std::ifstream input(input_path);
    if (!input) return 21;
    const std::string json((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    const CoreState state = parse_core_state_json(json);
    const Board board = board_from_core_state(state);
    const auto legal_moves = rules::legal_moves(board, state.side_to_move);
    if (legal_moves.empty()) return 20;

    std::ofstream output(output_path);
    if (!output) return 22;
    output << "move " << legal_moves.front().row << ' ' << legal_moves.front().col << '\n';
    return output ? 0 : 23;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace kadoka::othello;

#ifdef _WIN32
    // 標準出力をバイナリにする。テキストモードだと LF が CRLF になり、応答のバイト数の上限の検査がずれる（#502）
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    // legacy_oneshot の応答（--kadoka-input / --kadoka-output）は stdin を読まずに返して終わる（#148）
    if (const int code = run_oneshot_fixture(argc, argv); code >= 0) return code;

    const Mode mode = parse_mode(argc, argv);
    // Stubborn は SIGTERM を無視し、stdin が閉じても終わらない（停止時の強制終了の検査用）
    if (mode == Mode::Stubborn) std::signal(SIGTERM, SIG_IGN);
    // --kadoka-raw=<本文> は判断の応答の本文を「|」区切りの行として返す（応答の形の検査用）
    std::string raw_body;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg.rfind("--kadoka-raw=", 0) == 0) raw_body = arg.substr(std::string("--kadoka-raw=").size());
    }
    std::size_t request_count = 0;
    std::string line;

    while (std::getline(std::cin, line)) {
        // ヘッダ行: request（V1）、think・inspect（V2）、start_game・end_game（V2 の lifecycle）
        const bool lifecycle = line.rfind("start_game ", 0) == 0 || line.rfind("end_game ", 0) == 0;
        const bool decision = line.rfind("request ", 0) == 0 || line.rfind("think ", 0) == 0 ||
                              line.rfind("inspect ", 0) == 0;
        if (!lifecycle && !decision) continue;

        // 本文の読み込みで line が変わるので、ヘッダは先に写しておく
        const std::string header = line;
        std::size_t request_id = 0;
        {
            std::istringstream parser(header);
            std::string kind;
            parser >> kind >> request_id;
        }

        std::string state_json;
        while (std::getline(std::cin, line) && line != "end") {
            if (line.rfind("state ", 0) == 0) {
                state_json = line.substr(6);
            }
        }

        if (lifecycle) {
            // NoAck は start_game に ACK を返さない（ACK 必須の検査用）
            if (mode == Mode::NoAck && header.rfind("start_game ", 0) == 0) continue;
            std::cout << "ack " << request_id << "\nend\n" << std::flush;
            continue;
        }
        if (state_json.empty()) return 18;
        const CoreState state = parse_core_state_json(state_json);
        const Board board = board_from_core_state(state);
        const auto legal_moves = rules::legal_moves(board, state.side_to_move);

        ++request_count;
        if (mode == Mode::Exit) return 17;
        if (mode == Mode::Timeout) {
            std::this_thread::sleep_for(std::chrono::seconds(2));
        }
        // Late は最初の判断だけ遅れて応答する（時間切れで捨てられる応答の再現）
        if (mode == Mode::Late && request_count == 1) {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
        }

        // Drip は判断の応答を1行ずつ少しずつ送る（応答全体の合計時間の上限の検査用）。
        // 1行の間隔は上限より十分短いので、行ごとに数え直す方式では最後まで届いてしまう
        if (mode == Mode::Drip) {
            std::cout << "result " << request_id << '\n' << std::flush;
            for (int i = 0; i < 30; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(80));
                std::cout << "diag drip=" << i << '\n' << std::flush;
            }
            std::cout << "end\n" << std::flush;
            continue;
        }
        // 上限の境界値の検査: 応答の総バイト数・行数・1行の長さを、ちょうどの上限か上限超過にする
        const bool limit_mode = mode == Mode::BytesExact || mode == Mode::BytesOver ||
                                mode == Mode::LinesExact || mode == Mode::LinesOver ||
                                mode == Mode::LineExact || mode == Mode::LineOver;
        if (limit_mode) {
            const auto first_move = legal_moves.front();
            const std::string prefix = "result " + std::to_string(request_id) + "\nmove " +
                                       std::to_string(first_move.row) + " " +
                                       std::to_string(first_move.col) + "\n";
            const std::string suffix = "end\n";
            std::string out = prefix;
            if (mode == Mode::BytesExact || mode == Mode::BytesOver) {
                // 改行を含めた総バイト数を、上限（超過は +1）に合わせて diag の行で埋める
                const std::size_t total = kExternalAIMaxResponseBytes + (mode == Mode::BytesOver ? 1 : 0);
                std::size_t remaining = total - prefix.size() - suffix.size();
                while (remaining > 0) {
                    std::size_t chunk = std::min<std::size_t>(remaining, 4096);
                    // 残りが 10 バイト未満になる行は作れないので、この行を 10 バイト減らす
                    if (remaining > chunk && remaining - chunk < 10) chunk -= 10;
                    out += "diag pad=" + std::string(chunk - 10, 'x') + "\n";
                    remaining -= chunk;
                }
            } else if (mode == Mode::LinesExact || mode == Mode::LinesOver) {
                // header と move を数えた行数が上限ちょうど（超過は +1）になるよう diag を並べる
                const std::size_t data_lines = kExternalAIMaxResponseLines - 2 + (mode == Mode::LinesOver ? 1 : 0);
                for (std::size_t i = 0; i < data_lines; ++i) {
                    out += "diag n=" + std::to_string(i) + "\n";
                }
            } else {
                // 1行の長さ（改行を除く）が上限ちょうど（超過は +1）の diag 行
                const std::size_t content = kExternalAIMaxLineBytes + (mode == Mode::LineOver ? 1 : 0);
                out += "diag pad=" + std::string(content - 9, 'x') + "\n";
            }
            out += suffix;
            std::cout << out << std::flush;
            continue;
        }
        std::cout << "result " << request_id << '\n';
        if (!raw_body.empty()) {
            std::istringstream body(raw_body);
            std::string body_line;
            while (std::getline(body, body_line, '|')) std::cout << body_line << '\n';
            std::cout << "end\n" << std::flush;
            continue;
        }
        if (mode == Mode::Pass) {
            std::cout << "pass\nend\n" << std::flush;
            continue;
        }
        if (mode == Mode::Error) {
            std::cout << "error model_unavailable\nend\n" << std::flush;
            continue;
        }
        if (mode == Mode::Malformed) {
            std::cout << "this_is_not_valid\nend\n" << std::flush;
            continue;
        }

        if (mode == Mode::Illegal || legal_moves.empty()) {
            std::cout << "move 0 0\n";
        } else {
            std::cout << "move " << legal_moves.front().row << ' '
                      << legal_moves.front().col << '\n';
            // BadPolicy は確率の範囲外の policy（候補の4番目の数値）を返す（契約違反の検査用）
            const char* policy = mode == Mode::BadPolicy ? "1.5" : "0.60";
            std::cout << "candidate "
                      << legal_moves.front().row << ' '
                      << legal_moves.front().col
                      << " 0.75 " << policy << " 0.55\n";
        }
        std::cout << "diag request_count=" << request_count << '\n';
        // BadMetric は標準の計測値に数として読めない値を返す（契約違反の検査用）
        std::cout << "diag nodes=" << (mode == Mode::BadMetric ? "-1" : "1234") << '\n';
        std::cout << "diag simulations=56\n";
        std::cout << "diag depth=7\n";
        std::cout << "diag search_effort=1.5\n";
        std::cout << "end\n" << std::flush;
    }

    // Stubborn は stdin の EOF の後も終わらず、SIGTERM も無視する（SIGKILL でしか止まらない）
    if (mode == Mode::Stubborn) {
        while (true) std::this_thread::sleep_for(std::chrono::seconds(1));
    }

    return 0;
}
