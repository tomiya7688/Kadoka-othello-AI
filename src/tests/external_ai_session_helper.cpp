#include <chrono>
#include <csignal>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>

#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/rules.hpp"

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
    }
    return Mode::Normal;
}

}  // namespace

int main(int argc, char** argv) {
    using namespace kadoka::othello;

    const Mode mode = parse_mode(argc, argv);
    // Stubborn は SIGTERM を無視し、stdin が閉じても終わらない（停止時の強制終了の検査用）
    if (mode == Mode::Stubborn) std::signal(SIGTERM, SIG_IGN);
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
        std::cout << "result " << request_id << '\n';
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
