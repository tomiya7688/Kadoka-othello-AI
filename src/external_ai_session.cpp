#include "kadoka_othello/external_ai_session.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <ctime>
#include <poll.h>
#include <pthread.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::othello {

/*
{
  "責務": { "build_decision_frame": "V2 の think または inspect の frame を作る" },
  "処理": [
    "ヘッダに command・request ID・game ID を載せる",
    "deadline_ms に応答の制限時間を載せる（AI が時間を見積もるための情報）",
    "状態は CoreState v2 で送る"
  ],
  "引数": {
    "command": "think または inspect",
    "request_id": "応答と照合する要求の ID",
    "game_id": "対局の識別子",
    "deadline": "この判断に許される制限時間",
    "input": "送る盤面の状態"
  },
  "戻り値": { "string": "frame の全行" },
  "例外": { "std::invalid_argument": "盤面が無い場合" }
}
*/
std::string build_decision_frame(
    std::string_view command,
    std::size_t request_id,
    std::string_view game_id,
    std::chrono::milliseconds deadline,
    const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("external AI session requires board input");
    }

    std::ostringstream out;
    out << command << ' ' << request_id << ' ' << game_id << '\n';
    out << "deadline_ms " << deadline.count() << '\n';
    out << "state " << core_state_v2_to_json(input) << '\n';
    out << "end\n";
    return out.str();
}

namespace {

/*
{
  "責務": { "validate_game_id": "対局の識別子が frame に載せられる形かを検査する" },
  "処理": ["空でないことを確かめる", "空白と制御文字を含まないことを確かめる"],
  "引数": { "game_id": "検査する対局の識別子" },
  "例外": { "std::invalid_argument": "形式が不正な場合" }
}
*/
void validate_game_id(std::string_view game_id) {
    if (game_id.empty()) {
        throw std::invalid_argument("external AI game id must not be empty");
    }
    for (const char ch : game_id) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte <= 0x20 || byte == 0x7f) {
            throw std::invalid_argument("external AI game id must not contain spaces or control characters");
        }
    }
}

/*
{
  "責務": { "validate_session_config": "設定の組み合わせが成り立つかを、子プロセスを起動する前に検査する" },
  "処理": [
    "実行ファイルが空でないことを確かめる",
    "ReusableWithReset は V2 でなければ拒否する（ACK によるリセットの確認が必要なため）"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "ExternalAISessionConfig": "検査を通った設定の写し" },
  "例外": { "std::invalid_argument": "設定が成り立たない場合" }
}
*/
ExternalAISessionConfig validate_session_config(const ExternalAISessionConfig& config) {
    if (config.executable.empty()) {
        throw std::invalid_argument("external AI executable must not be empty");
    }
    if (config.session_mode == ExternalAISessionMode::ReusableWithReset &&
        config.protocol != ExternalAIProtocolVersion::V2) {
        throw std::invalid_argument("reusable_with_reset requires protocol v2");
    }
    return config;
}

/*
{
  "責務": { "build_request": "V1 の request frame を作る" },
  "引数": {
    "request_id": "応答と照合する要求の ID",
    "input": "送る盤面の状態"
  },
  "戻り値": { "string": "request、state、end の3行からなる frame" },
  "例外": { "std::invalid_argument": "盤面が無い場合" }
}
*/
std::string build_request(std::size_t request_id, const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("external AI session requires board input");
    }

    std::ostringstream out;
    out << "request " << request_id << '\n';
    out << "state " << core_state_protocol_json(input) << '\n';
    out << "end\n";
    return out.str();
}

/*
{
  "責務": { "build_lifecycle_frame": "start_game または end_game の frame を作る" },
  "引数": {
    "command": "start_game または end_game",
    "request_id": "ACK と照合する要求の ID",
    "game_id": "対局の識別子"
  },
  "戻り値": { "string": "command ID game、end の2行からなる frame" }
}
*/
std::string build_lifecycle_frame(std::string_view command, std::size_t request_id, std::string_view game_id) {
    std::ostringstream out;
    out << command << ' ' << request_id << ' ' << game_id << '\n';
    out << "end\n";
    return out.str();
}

/*
{
  "責務": { "is_stale_header": "先頭の行が、時間切れで捨てた要求の遅れた応答（期待より小さい ID の result・ack）かを判定する" },
  "処理": [
    "行が result または ack で始まり、続く ID が期待する要求の ID より小さい時だけ真にする",
    "ID が数として読めない行、同じ ID・より大きい ID の行は偽にする（不正な応答として呼び出し側で扱う）"
  ],
  "引数": {
    "line": "応答の先頭の行",
    "request_id": "期待する要求の ID"
  },
  "戻り値": { "bool": "遅れた応答なら真" },
  "副作用": "なし"
}
*/
bool is_stale_header(const std::string& line, std::size_t request_id) {
    std::istringstream parser(line);
    std::string kind;
    std::size_t id = 0;
    std::string extra;
    if (!(parser >> kind >> id) || (parser >> extra)) return false;
    if (kind != "result" && kind != "ack") return false;
    return id < request_id;
}

/*
{
  "責務": { "expect_ack": "ACK の応答が要求の ID と一致し、余計な行が無いかを検査する" },
  "処理": ["最初の行が ack と要求の ID であることを確かめる", "ACK は ack 行だけで、他の行を持たないことを確かめる"],
  "引数": {
    "lines": "読み切った応答の行（end を含まない）",
    "request_id": "期待する要求の ID"
  },
  "例外": { "ExternalAIProtocolError": "ACK の内容が規約に合わない場合" }
}
*/
void expect_ack(const std::vector<std::string>& lines, std::size_t request_id) {
    if (lines.size() != 1 || lines.front() != "ack " + std::to_string(request_id)) {
        throw ExternalAIProtocolError("external AI did not acknowledge the lifecycle command");
    }
}

/*
{
  "責務": { "parse_finite_number": "10進の数として読めるトークンを、有限の数に限って読む" },
  "処理": [
    "トークン全体が数として読めることを確かめる（前後の余剰文字・nan・inf・16進は受理しない）",
    "読めた値が有限であることを確かめる"
  ],
  "引数": {
    "token": "読む文字列（空白を含まない1語）",
    "value": "読めた値の出力先"
  },
  "戻り値": { "bool": "有限の数として読めれば true" },
  "副作用": "なし"
}
*/
bool parse_finite_number(const std::string& token, double& value) {
    std::istringstream number(token);
    number >> value;
    // 全体を読み切れていない（余剰文字がある）場合は数として扱わない
    if (number.fail() || !number.eof()) return false;
    return std::isfinite(value);
}

/*
{
  "責務": { "read_coordinate": "応答の行から、符号と小数を含まない10進の座標を1つ読む" },
  "処理": [
    "次のトークンが数字だけで書かれていることを確かめる（符号・小数・空は拒否する）",
    "値が盤面の大きさより小さいことを確かめる（範囲外は拒否する）"
  ],
  "引数": {
    "parser": "読んでいる行",
    "board_size": "盤面の1辺の大きさ",
    "value": "読めた座標の出力先"
  },
  "戻り値": { "bool": "規約どおりに読めれば true" },
  "副作用": "parser の読み位置を1トークン進める"
}
*/
bool read_coordinate(std::istringstream& parser, std::size_t board_size, std::size_t& value) {
    std::string token;
    if (!(parser >> token)) return false;
    if (token.empty() || token.find_first_not_of("0123456789") != std::string::npos) return false;
    const char* first = token.data();
    const char* last = token.data() + token.size();
    const auto result = std::from_chars(first, last, value, 10);
    if (result.ec != std::errc{} || result.ptr != last) return false;
    return value < board_size;
}

/*
{
  "責務": { "expect_no_more_fields": "行の末尾に余剰の項目が無いことを確かめる" },
  "処理": ["読み位置より後に、まだトークンが残っていれば protocol error にする"],
  "引数": {
    "parser": "読み終えた行",
    "message": "余剰の項目があった時のエラー文"
  },
  "例外": { "ExternalAIProtocolError": "余剰の項目がある場合" },
  "副作用": "parser の読み位置を進める"
}
*/
void expect_no_more_fields(std::istringstream& parser, const std::string& message) {
    std::string extra;
    if (parser >> extra) {
        throw ExternalAIProtocolError(message);
    }
}

/*
{
  "責務": { "parse_response": "外部 AI の result 応答を AIInspection に読む。候補と診断を集めるかは呼び出しごとに決める（#148）" },
  "処理": [
    "先頭行の request ID を確認し、余剰の項目を拒否する",
    "判断は move・pass・error のどれか1つだけを許す（重複・判断の無い応答は拒否する）",
    "move と candidate の座標は、10進の数字だけで盤面の範囲内のものを受理する",
    "candidate は row col value policy を必須とし、末尾の q は省略または有限数1個だけを許す",
    "diag は key=value の1項目だけを許し、key と value の空を拒否する",
    "標準の計測値は collect_inspection に関係なく output へ反映する",
    "候補と診断は collect_inspection が真の時だけ配列へ保持する。偽の時も構文と値は検証する"
  ],
  "引数": {
    "expected_request_id": "期待する要求の ID",
    "lines": "応答の行（先頭は result 行）",
    "collect_inspection": "真なら候補と診断を保持する（inspect）、偽なら保持しない（think）",
    "board_size": "盤面の1辺の大きさ（座標の範囲の検査に使う）"
  },
  "戻り値": { "AIInspection": "判断と計測値。collect_inspection が真の時だけ候補と診断を含む" },
  "例外": "形式・ID・判断の数・座標・候補の値・余剰の項目が不正なら ExternalAIProtocolError",
  "副作用": "なし"
}
*/
AIInspection parse_response(
    std::size_t expected_request_id,
    const std::vector<std::string>& lines,
    bool collect_inspection,
    std::size_t board_size) {
    if (lines.empty()) {
        throw ExternalAIProtocolError("external AI returned an empty response");
    }

    {
        std::istringstream first(lines.front());
        std::string kind;
        std::size_t request_id = 0;
        first >> kind >> request_id;
        if (kind != "result" || request_id != expected_request_id) {
            throw ExternalAIProtocolError("external AI response has invalid request id");
        }
        expect_no_more_fields(first, "external AI response has extra fields in result");
    }

    AIInspection inspection;
    // 判断は move・pass・error のどれか1つだけを許す（v2 の応答の決まり）
    bool has_decision = false;
    const auto set_decision = [&inspection, &has_decision](AIDecision decision) {
        if (has_decision) {
            throw ExternalAIProtocolError("external AI response contains more than one decision");
        }
        inspection.output.decision = std::move(decision);
        has_decision = true;
    };
    for (std::size_t index = 1; index < lines.size(); ++index) {
        std::istringstream parser(lines[index]);
        std::string kind;
        parser >> kind;
        if (kind.empty()) continue;

        if (kind == "move") {
            Position move{};
            if (!read_coordinate(parser, board_size, move.row) ||
                !read_coordinate(parser, board_size, move.col)) {
                throw ExternalAIProtocolError("external AI response contains malformed move");
            }
            expect_no_more_fields(parser, "external AI response contains extra fields in move");
            // 手は判断結果の Move として持つ
            set_decision(decision_from_move(move));
        } else if (kind == "pass") {
            expect_no_more_fields(parser, "external AI response contains extra fields in pass");
            set_decision(decision_pass());
        } else if (kind == "error") {
            std::string code;
            if (!(parser >> code)) {
                throw ExternalAIProtocolError("external AI response contains malformed error");
            }
            expect_no_more_fields(parser, "external AI response contains extra fields in error");
            set_decision(decision_error(code, "external AI reported error: " + code));
        } else if (kind == "diag") {
            std::string pair;
            parser >> pair;
            const std::size_t equals = pair.find('=');
            // key と value は空であってはならない（key=value の形だけを受理する）
            if (equals == std::string::npos || equals == 0 || equals + 1 == pair.size()) {
                throw ExternalAIProtocolError("external AI response contains malformed diagnostic");
            }
            expect_no_more_fields(parser, "external AI response contains extra fields in diagnostic");
            const std::string key = pair.substr(0, equals);
            const std::string value = pair.substr(equals + 1);
            // 標準の計測値の値が不正なら、応答の内容の違反として扱う（未知の診断は保持するだけ）
            try {
                apply_standard_ai_metric(inspection.output, key, value);
            } catch (const std::logic_error&) {
                throw ExternalAIProtocolError("external AI response contains malformed metric: " + key);
            }
            // think では診断の配列を作らない（#148）
            if (collect_inspection) {
                inspection.diagnostics.push_back({key, value});
            }
        } else if (kind == "candidate") {
            AICandidate candidate;
            if (!read_coordinate(parser, board_size, candidate.move.row) ||
                !read_coordinate(parser, board_size, candidate.move.col)) {
                throw ExternalAIProtocolError("external AI response contains malformed candidate");
            }
            std::string value_token;
            std::string policy_token;
            if (!(parser >> value_token) || !parse_finite_number(value_token, candidate.value) ||
                !(parser >> policy_token) || !parse_finite_number(policy_token, candidate.policy)) {
                throw ExternalAIProtocolError("external AI response contains malformed candidate");
            }
            // q は省略できるが、書いた時は有限の数1個だけを許す
            std::string q_token;
            if (parser >> q_token) {
                double q = 0.0;
                if (!parse_finite_number(q_token, q)) {
                    throw ExternalAIProtocolError("external AI response contains malformed candidate q");
                }
                candidate.q = q;
                expect_no_more_fields(parser, "external AI response contains extra fields in candidate");
            }
            if (!validate_ai_candidate(candidate)) {
                throw ExternalAIProtocolError("external AI response contains invalid candidate score");
            }
            // think では候補の配列を作らない（#148）。値の検証は inspect と同じく行う
            if (collect_inspection) {
                inspection.candidates.push_back(candidate);
            }
        } else {
            throw ExternalAIProtocolError("external AI response contains unknown record: " + kind);
        }
    }

    if (!has_decision) {
        throw ExternalAIProtocolError("external AI response does not contain decision");
    }
    return inspection;
}

#ifdef _WIN32

std::string quote_windows_arg(const std::string& value) {
    if (value.find_first_of(" \t\"") == std::string::npos) return value;
    std::string result = "\"";
    std::size_t backslashes = 0;
    for (const char ch : value) {
        if (ch == '\\') {
            ++backslashes;
            continue;
        }
        if (ch == '"') {
            result.append(backslashes * 2 + 1, '\\');
            result.push_back('"');
            backslashes = 0;
            continue;
        }
        result.append(backslashes, '\\');
        backslashes = 0;
        result.push_back(ch);
    }
    result.append(backslashes * 2, '\\');
    result.push_back('"');
    return result;
}

#else

ssize_t write_without_sigpipe(int fd, const void* data, std::size_t size) {
    sigset_t blocked{};
    sigset_t old_mask{};
    sigset_t pending{};
    sigemptyset(&blocked);
    sigaddset(&blocked, SIGPIPE);

    const int mask_result = pthread_sigmask(SIG_BLOCK, &blocked, &old_mask);
    bool sigpipe_was_pending = false;
    if (mask_result == 0 && sigpending(&pending) == 0) {
        sigpipe_was_pending = sigismember(&pending, SIGPIPE) == 1;
    }

    const ssize_t result = ::write(fd, data, size);
    const int saved_errno = errno;

    if (result < 0 && saved_errno == EPIPE && mask_result == 0 && !sigpipe_was_pending) {
        timespec no_wait{};
        while (::sigtimedwait(&blocked, nullptr, &no_wait) < 0 && errno == EINTR) {
        }
    }

    if (mask_result == 0) {
        (void)pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
    }
    errno = saved_errno;
    return result;
}

#endif

}  // namespace

class ExternalAISession::Impl {
public:
    explicit Impl(ExternalAISessionConfig config)
        : config_(std::move(config)) {
        if (config_.executable.empty()) {
            throw std::invalid_argument("external AI executable must not be empty");
        }
        start();
    }

    ~Impl() {
        stop();
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    /*
    {
      "責務": { "write_request": "要求の frame を子プロセスの stdin へ送る。上限超過で止めた子プロセスへは送らない" },
      "引数": { "request": "送る frame の全文" },
      "副作用": "子プロセスの stdin へ書き込む",
      "エラー": { "ExternalAIProcessExitError": "上限超過で子プロセスを止めた後の要求" }
    }
    */
    void write_request(const std::string& request) {
        // 上限超過で止めた子プロセスには書かない（閉じた fd への書き込みと区別して伝える）
        if (child_stopped_) {
            throw ExternalAIProcessExitError("external AI process was stopped after exceeding a response limit");
        }
        write_all(request);
    }

    /*
    {
      "責務": { "read_response": "期待するヘッダの行で始まる応答を end まで読み切る。時間切れで捨てた要求の遅れた応答は読み捨てる" },
      "処理": [
        "先頭の行が期待するヘッダと一致すれば、その応答を読む",
        "先頭の行が、期待より小さい要求 ID の result・ack なら、時間切れで捨てた要求の遅れた応答とみなし、end まで読み捨てて先頭から読み直す",
        "それ以外の先頭の行は protocol error にする",
        "end まで行を集める。行数が上限を超えたら protocol error にする"
      ],
      "引数": {
        "expected_header": "期待するヘッダ行（例: result 3、ack 2）",
        "request_id": "期待する要求の ID。これより小さい ID の応答は遅れた応答として読み捨てる",
        "wait": "応答全体（最初の行から end まで）の合計時間の上限。決定期限があれば残り時間と response_timeout の小さい方、無ければ response_timeout"
      },
      "戻り値": { "vector<string>": "ヘッダを含む応答の行（end は含まない）" },
      "副作用": "遅れた応答の行を読み捨てる。読み捨てた行は応答に含めない",
      "例外": {
        "ExternalAITimeoutError": "wait の合計時間内に応答を読み切れなかった場合（残り時間が 0 以下になった時点で読まずに送出する）",
        "ExternalAIProcessExitError": "読み切る前に子プロセスが終了した場合",
        "ExternalAIProtocolError": "ヘッダが違う（遅れた応答でもない）、または行数が上限を超えた場合"
      },
      "補足": [
        "遅れた応答は、次の要求を送った後に届く。要求 ID で照合するので、捨てた応答が次の応答として誤って読まれない",
        "読み捨てても行数の上限は同じく数える。際限なく遅れた応答を流されても上限で止まる",
        "締切は応答の冒頭で1つ決め、遅れた応答の読み捨てを含めた全ての行で同じ締切を使う。1行ごとに数え直さないので、子プロセスが行を少しずつ送り続けても wait を超えない（#454）"
      ]
    }
    */
    std::vector<std::string> read_response(
        const std::string& expected_header,
        std::size_t request_id,
        std::chrono::milliseconds wait) {
        std::vector<std::string> lines;
        std::size_t discarded_lines = 0;
        // この応答で読んだバイト数を数え直す（前の応答の分を含めない）
        response_bytes_ = 0;
        // 応答全体の締切（応答の冒頭で1回だけ決める。行ごとに数え直さない）
        const auto deadline = std::chrono::steady_clock::now() + wait;
        std::string first = read_line(deadline);
        while (is_stale_header(first, request_id)) {
            // 遅れた応答を end まで読み捨てる（行数は上限で数える）
            while (read_line(deadline) != "end") {
                if (++discarded_lines > kExternalAIMaxResponseLines) {
                    fail_limit("external AI stale response exceeds line limit");
                }
            }
            first = read_line(deadline);
        }
        if (first != expected_header) {
            throw ExternalAIProtocolError("external AI response does not begin with expected frame");
        }
        lines.push_back(first);

        while (true) {
            const std::string line = read_line(deadline);
            if (line == "end") break;
            if (lines.size() >= kExternalAIMaxResponseLines) {
                fail_limit("external AI response exceeds line limit");
            }
            lines.push_back(line);
        }
        return lines;
    }

    /*
    {
      "責務": { "response_timeout": "1回の応答の制限時間を返す。V2 の deadline_ms に使う" },
      "戻り値": { "milliseconds": "設定された制限時間" }
    }
    */
    std::chrono::milliseconds response_timeout() const {
        return config_.response_timeout;
    }

    /*
    {
      "責務": { "close_child": "子プロセスの入力を閉じ、終了を待つ（ProcessPerMatch の end_game 用）" },
      "副作用": "stdin と stdout を閉じ、子プロセスを終了させる"
    }
    */
    void close_child() noexcept {
        stop();
    }

private:
    void start() {
#ifdef _WIN32
        SECURITY_ATTRIBUTES security{};
        security.nLength = sizeof(security);
        security.bInheritHandle = TRUE;

        HANDLE child_stdin_read = nullptr;
        HANDLE child_stdout_write = nullptr;
        if (!CreatePipe(&child_stdin_read, &stdin_write_, &security, 0)) {
            throw std::runtime_error("failed to create external AI stdin pipe");
        }
        if (!SetHandleInformation(stdin_write_, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            throw std::runtime_error("failed to configure external AI stdin pipe");
        }
        if (!CreatePipe(&stdout_read_, &child_stdout_write, &security, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            throw std::runtime_error("failed to create external AI stdout pipe");
        }
        if (!SetHandleInformation(stdout_read_, HANDLE_FLAG_INHERIT, 0)) {
            CloseHandle(child_stdin_read);
            CloseHandle(stdin_write_);
            CloseHandle(stdout_read_);
            CloseHandle(child_stdout_write);
            throw std::runtime_error("failed to configure external AI stdout pipe");
        }

        std::string command = quote_windows_arg(config_.executable);
        for (const std::string& argument : config_.arguments) {
            command += ' ';
            command += quote_windows_arg(argument);
        }
        std::vector<char> command_buffer(command.begin(), command.end());
        command_buffer.push_back('\0');

        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = child_stdin_read;
        startup.hStdOutput = child_stdout_write;
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);

        PROCESS_INFORMATION process_info{};
        const BOOL created = CreateProcessA(
            nullptr,
            command_buffer.data(),
            nullptr,
            nullptr,
            TRUE,
            CREATE_NO_WINDOW,
            nullptr,
            nullptr,
            &startup,
            &process_info);

        CloseHandle(child_stdin_read);
        CloseHandle(child_stdout_write);
        if (!created) {
            CloseHandle(stdin_write_);
            CloseHandle(stdout_read_);
            stdin_write_ = nullptr;
            stdout_read_ = nullptr;
            throw std::runtime_error("failed to start external AI process");
        }

        process_ = process_info.hProcess;
        CloseHandle(process_info.hThread);
#else
        int child_stdin[2]{};
        int child_stdout[2]{};
        if (::pipe(child_stdin) != 0) {
            throw std::runtime_error("failed to create external AI stdin pipe");
        }
        if (::pipe(child_stdout) != 0) {
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            throw std::runtime_error("failed to create external AI stdout pipe");
        }

        const pid_t child = ::fork();
        if (child < 0) {
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            ::close(child_stdout[0]);
            ::close(child_stdout[1]);
            throw std::runtime_error("failed to fork external AI process");
        }

        if (child == 0) {
            ::dup2(child_stdin[0], STDIN_FILENO);
            ::dup2(child_stdout[1], STDOUT_FILENO);
            ::close(child_stdin[0]);
            ::close(child_stdin[1]);
            ::close(child_stdout[0]);
            ::close(child_stdout[1]);

            std::vector<std::string> storage;
            storage.reserve(config_.arguments.size() + 1);
            storage.push_back(config_.executable);
            storage.insert(storage.end(), config_.arguments.begin(), config_.arguments.end());
            std::vector<char*> argv;
            argv.reserve(storage.size() + 1);
            for (std::string& item : storage) argv.push_back(item.data());
            argv.push_back(nullptr);
            ::execvp(config_.executable.c_str(), argv.data());
            ::_exit(127);
        }

        pid_ = child;
        stdin_fd_ = child_stdin[1];
        stdout_fd_ = child_stdout[0];
        ::close(child_stdin[0]);
        ::close(child_stdout[1]);
#endif
    }

#ifndef _WIN32
    /*
    {
      "責務": { "wait_child_for": "子プロセスの終了を制限時間まで確かめ、終了して回収できたら true を返す（POSIX）" },
      "処理": [
        "waitpid(WNOHANG) で終了を確かめ、終了していれば回収して pid_ を -1 にし true を返す",
        "まだ終了していなければ 10ms 待って確かめ直し、制限時間を過ぎたら false を返す"
      ],
      "引数": {
        "limit": "子プロセスの終了を待つ最大の時間。0 以下なら1回だけ確かめる"
      },
      "戻り値": { "bool": "子が終了して回収できた時 true。制限時間内に終わらなかった時 false（回収はしない）" },
      "副作用": "終了して回収できた時だけ pid_ を -1 にする",
      "補足": [
        "waitpid が ECHILD（既に回収済み）を返した時は回収済みとみなして true を返す",
        "EINTR で失敗した時は次の確認で再試行する",
        "制限時間の精度は 10ms 程度"
      ]
    }
    */
    bool wait_child_for(std::chrono::milliseconds limit) noexcept {
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (true) {
            int status = 0;
            const pid_t result = ::waitpid(pid_, &status, WNOHANG);
            if (result == pid_ || (result < 0 && errno == ECHILD)) {
                pid_ = -1;
                return true;
            }
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    /*
    {
      "責務": { "reap_child_blocking": "SIGKILL 後の子プロセスを終了まで待って回収する（POSIX）" },
      "処理": [
        "waitpid(pid_, 0) を、EINTR 以外で戻るまで繰り返す",
        "戻ったら pid_ を -1 にする"
      ],
      "副作用": "子プロセスを回収し、zombie を残さない。pid_ を -1 にする",
      "補足": [
        "SIGKILL で終わらせた後にだけ呼ぶ。SIGKILL は無視できないので、この待ちは有限時間で戻る"
      ]
    }
    */
    void reap_child_blocking() noexcept {
        int status = 0;
        while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR) {
        }
        pid_ = -1;
    }
#endif

    /*
    {
      "責務": { "fail_limit": "応答の上限を超えたことを伝える。子プロセスを止めてから ExternalAIProtocolError を送出する" },
      "処理": [
        "stop で子プロセスを止めて回収する（stdin を閉じ、通常終了を待ち、必要なら SIGTERM・SIGKILL で止める。待ちは有限）",
        "child_stopped_ を真にし、以後の要求を受け付けないようにする",
        "ExternalAIProtocolError を送出する"
      ],
      "引数": { "message": "上限超過の理由（ExternalAIProtocolError の文言）" },
      "副作用": "子プロセスを止め、stdin と stdout を閉じる。child_stopped_ を真にする",
      "エラー": { "ExternalAIProtocolError": "常に送出する" }
    }
    */
    [[noreturn]] void fail_limit(const char* message) {
        stop();
        child_stopped_ = true;
        throw ExternalAIProtocolError(message);
    }

    void stop() noexcept {
#ifdef _WIN32
        if (stdin_write_ != nullptr) {
            CloseHandle(stdin_write_);
            stdin_write_ = nullptr;
        }
        if (process_ != nullptr) {
            // POSIX の SIGTERM 前後と同じ段取り（doc/external-ai-session.md の「子プロセスの停止時間」）。
            // 通常終了を 100ms、強制終了の前に 1000ms 待ち、TerminateProcess の後に 1000ms 待つ。
            // 待たずに強制終了すると、SIGTERM を無視する子と Windows の停止時間が揃わない
            if (WaitForSingleObject(process_, 100) == WAIT_TIMEOUT &&
                WaitForSingleObject(process_, 1000) == WAIT_TIMEOUT) {
                TerminateProcess(process_, 1);
                WaitForSingleObject(process_, 1000);
            }
            CloseHandle(process_);
            process_ = nullptr;
        }
        if (stdout_read_ != nullptr) {
            CloseHandle(stdout_read_);
            stdout_read_ = nullptr;
        }
#else
        if (stdin_fd_ >= 0) {
            ::close(stdin_fd_);
            stdin_fd_ = -1;
        }
        if (pid_ > 0) {
            // 通常終了を短く待ち、終わらなければ SIGTERM、それでも終わらなければ SIGKILL で必ず回収する
            if (!wait_child_for(kStopNormalGrace)) {
                ::kill(pid_, SIGTERM);
                if (!wait_child_for(kStopTerminateGrace)) {
                    ::kill(pid_, SIGKILL);
                    reap_child_blocking();
                }
            }
        }
        if (stdout_fd_ >= 0) {
            ::close(stdout_fd_);
            stdout_fd_ = -1;
        }
#endif
    }

    void write_all(const std::string& data) {
#ifdef _WIN32
        std::size_t offset = 0;
        while (offset < data.size()) {
            DWORD written = 0;
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(data.size() - offset, 1U << 20));
            if (!WriteFile(stdin_write_, data.data() + offset, chunk, &written, nullptr)) {
                // 子プロセスが終わって読み手が無くなると ERROR_BROKEN_PIPE / ERROR_NO_DATA になる。
                // POSIX の EPIPE と同じく ProcessExit として伝える
                const DWORD error = GetLastError();
                if (error == ERROR_BROKEN_PIPE || error == ERROR_NO_DATA) {
                    throw ExternalAIProcessExitError("external AI process closed stdin");
                }
                throw std::runtime_error("failed to write external AI request");
            }
            if (written == 0) throw std::runtime_error("external AI stdin closed");
            offset += written;
        }
#else
        std::size_t offset = 0;
        while (offset < data.size()) {
            const ssize_t written = write_without_sigpipe(stdin_fd_, data.data() + offset, data.size() - offset);
            if (written < 0) {
                if (errno == EINTR) continue;
                if (errno == EPIPE) throw ExternalAIProcessExitError("external AI process closed stdin");
                throw std::runtime_error("failed to write external AI request");
            }
            if (written == 0) throw std::runtime_error("external AI stdin closed");
            offset += static_cast<std::size_t>(written);
        }
#endif
    }

    /*
    {
      "責務": { "read_line": "stdout から1行読む。応答全体の締切までに行が揃わなければ時間切れにする" },
      "処理": [
        "締切の残り時間が 0 以下なら、読まずに ExternalAITimeoutError を送出する",
        "バッファに改行があれば、その行を返す",
        "締切を過ぎていれば ExternalAITimeoutError を送出する",
        "締切までの残り時間を上限に poll で待ち、届いた分をバッファへ足して読み直す"
      ],
      "引数": {
        "deadline": "この行を含む応答全体の締切（steady_clock の時刻）。行ごとに作り直さない"
      },
      "戻り値": { "string": "改行を除いた1行（CR があれば除く）" },
      "副作用": "stdout から読んだ分を read_buffer_ に溜める。行を返すと、その行を read_buffer_ から取り除く",
      "例外": {
        "ExternalAITimeoutError": "締切までに改行が届かなかった場合、または締切の時点で既に残り時間が無い場合",
        "ExternalAIProcessExitError": "読み切る前に子プロセスの stdout が閉じた場合",
        "ExternalAIProtocolError": "1行の長さ（改行を除く）または応答全体のバイト数（改行を含む）が上限を超えた場合。子プロセスは止める"
      },
      "補足": [
        "締切は呼び出し元（read_response）が応答の冒頭で決める。ここでは残り時間を計算するだけで、締切を延ばさない",
        "残り時間が 0 以下のときは、バッファに行があっても読まずに時間切れとする（締切を過ぎた応答は受け付けない）"
      ]
    }
    */
    std::string read_line(std::chrono::steady_clock::time_point deadline) {
        // 締切の時点で残り時間が無ければ、読まずに時間切れにする
        if (std::chrono::steady_clock::now() >= deadline) {
            throw ExternalAITimeoutError();
        }
        while (true) {
            const std::size_t newline = read_buffer_.find('\n');
            if (newline != std::string::npos) {
                // 1行の長さ（改行を除く）が上限を超えたら、壊れた応答として子プロセスを止める
                if (newline > kExternalAIMaxLineBytes) {
                    fail_limit("external AI response line exceeds length limit");
                }
                // 応答全体のバイト数（改行を含む）が上限を超えるなら、この行を返さずに止める
                if (response_bytes_ + newline + 1 > kExternalAIMaxResponseBytes) {
                    fail_limit("external AI response exceeds byte limit");
                }
                response_bytes_ += newline + 1;
                std::string line = read_buffer_.substr(0, newline);
                read_buffer_.erase(0, newline + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return line;
            }

            // 改行の無い行が大きくなりすぎたら、壊れた応答として打ち切る
            if (read_buffer_.size() > kExternalAIMaxLineBytes) {
                fail_limit("external AI response line exceeds length limit");
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                throw ExternalAITimeoutError();
            }

#ifdef _WIN32
            DWORD available = 0;
            if (!PeekNamedPipe(stdout_read_, nullptr, 0, nullptr, &available, nullptr)) {
                // 子プロセスが終わると書き込み側が閉じ、ERROR_BROKEN_PIPE になる。
                // POSIX の read == 0 と同じく ProcessExit として伝える（PeekNamedPipe が先に失敗する競合がある）
                if (GetLastError() == ERROR_BROKEN_PIPE) {
                    throw ExternalAIProcessExitError("external AI process exited before response completed");
                }
                throw std::runtime_error("external AI stdout pipe closed");
            }
            if (available == 0) {
                if (WaitForSingleObject(process_, 0) == WAIT_OBJECT_0) {
                    throw ExternalAIProcessExitError("external AI process exited before response completed");
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                continue;
            }
            char buffer[4096];
            const DWORD wanted = std::min<DWORD>(available, static_cast<DWORD>(sizeof(buffer)));
            DWORD read = 0;
            if (!ReadFile(stdout_read_, buffer, wanted, &read, nullptr)) {
                if (GetLastError() == ERROR_BROKEN_PIPE) {
                    throw ExternalAIProcessExitError("external AI process exited before response completed");
                }
                throw std::runtime_error("failed to read external AI response");
            }
            // 読み込みが 0 のときは子プロセスが stdout を閉じた（終了した）ことを表す（POSIX と同じ）
            if (read == 0) {
                throw ExternalAIProcessExitError("external AI process exited before response completed");
            }
            read_buffer_.append(buffer, buffer + read);
#else
            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now);
            pollfd descriptor{};
            descriptor.fd = stdout_fd_;
            descriptor.events = POLLIN | POLLHUP;
            const int wait_ms = static_cast<int>(std::max<std::int64_t>(1, remaining.count()));
            const int result = ::poll(&descriptor, 1, wait_ms);
            if (result < 0) {
                if (errno == EINTR) continue;
                throw std::runtime_error("failed while waiting for external AI response");
            }
            if (result == 0) continue;

            char buffer[4096];
            const ssize_t read = ::read(stdout_fd_, buffer, sizeof(buffer));
            if (read < 0) {
                if (errno == EINTR) continue;
                throw std::runtime_error("failed to read external AI response");
            }
            // 読み込みが 0 のときは子プロセスが stdout を閉じた（終了した）ことを表す
            if (read == 0) {
                throw ExternalAIProcessExitError("external AI process exited before response completed");
            }
            read_buffer_.append(buffer, static_cast<std::size_t>(read));
#endif
        }
    }

    ExternalAISessionConfig config_;
    std::string read_buffer_;
    // 今の応答で読んだバイト数（改行を含む）。read_response が応答の冒頭で0に戻す
    std::size_t response_bytes_{0};
    // 上限超過で子プロセスを止めたか。真の間は要求を送らない
    bool child_stopped_{false};
#ifdef _WIN32
    HANDLE process_{nullptr};
    HANDLE stdin_write_{nullptr};
    HANDLE stdout_read_{nullptr};
#else
    /*
    {
      "責務": { "kStopNormalGrace": "stop() で子が stdin の EOF 後に自分で終わるのを待つ時間（POSIX）。Windows の WaitForSingleObject(100) と同じ" },
      "補足": ["doc/external-ai-session.md の「子プロセスの停止時間」を正とする"]
    }
    */
    static constexpr std::chrono::milliseconds kStopNormalGrace{100};

    /*
    {
      "責務": { "kStopTerminateGrace": "SIGTERM（Windows は TerminateProcess）の後に終了を待つ上限（POSIX）。超えたら SIGKILL で強制終了して回収する" },
      "補足": ["Windows の WaitForSingleObject(1000) と同じ。doc/external-ai-session.md の「子プロセスの停止時間」を正とする"]
    }
    */
    static constexpr std::chrono::milliseconds kStopTerminateGrace{1000};

    pid_t pid_{-1};
    int stdin_fd_{-1};
    int stdout_fd_{-1};
#endif
};

ExternalAISession::ExternalAISession(ExternalAISessionConfig config)
    : protocol_(config.protocol),
      session_mode_(config.session_mode),
      impl_(std::make_unique<Impl>(validate_session_config(config))) {}

ExternalAISession::~ExternalAISession() = default;
ExternalAISession::ExternalAISession(ExternalAISession&&) noexcept = default;
ExternalAISession& ExternalAISession::operator=(ExternalAISession&&) noexcept = default;

void ExternalAISession::start_game(std::string_view game_id) {
    // V1 には lifecycle が無いので、何もしない（従来の AI の挙動を変えない）
    if (protocol_ != ExternalAIProtocolVersion::V2) return;
    if (game_state_ == ExternalAIGameState::Active) {
        throw std::logic_error("external AI game is already active");
    }
    if (game_state_ == ExternalAIGameState::Finished) {
        throw std::logic_error("process_per_match session cannot start another game");
    }
    validate_game_id(game_id);

    const std::size_t request_id = next_request_id_++;
    impl_->write_request(build_lifecycle_frame("start_game", request_id, game_id));
    // 再利用する子プロセスでも、リセットの ACK を受けてから対局を始める
    expect_ack(impl_->read_response("ack " + std::to_string(request_id), request_id, impl_->response_timeout()), request_id);

    game_id_ = std::string(game_id);
    game_state_ = ExternalAIGameState::Active;
}

void ExternalAISession::end_game() {
    if (protocol_ != ExternalAIProtocolVersion::V2) return;
    if (game_state_ != ExternalAIGameState::Active) return;

    if (session_mode_ == ExternalAISessionMode::ProcessPerMatch) {
        // 1対局1プロセスなので、stdin を閉じて子プロセスを終わらせる
        impl_->close_child();
        game_state_ = ExternalAIGameState::Finished;
        return;
    }

    const std::size_t request_id = next_request_id_++;
    impl_->write_request(build_lifecycle_frame("end_game", request_id, game_id_));
    expect_ack(impl_->read_response("ack " + std::to_string(request_id), request_id, impl_->response_timeout()), request_id);
    game_id_.clear();
    game_state_ = ExternalAIGameState::NotStarted;
}

AIOutput ExternalAISession::think(const AIInput& input) {
    if (protocol_ == ExternalAIProtocolVersion::V1) {
        // V1 に軽い応答の frame は無いが、候補と診断は集めない（#148）
        return exchange_v1(input, false).output;
    }
    // 候補と診断は think では受け取らない（軽い応答）。標準の計測値と判断だけを返す
    return exchange_v2("think", input, impl_->response_timeout(), impl_->response_timeout()).output;
}

AIInspection ExternalAISession::inspect(const AIInput& input) {
    if (protocol_ == ExternalAIProtocolVersion::V1) {
        return exchange_v1(input, true);
    }
    return exchange_v2("inspect", input, impl_->response_timeout(), impl_->response_timeout());
}

AIInspection ExternalAISession::exchange_v1(const AIInput& input, bool collect_inspection) {
    const std::size_t request_id = next_request_id_++;
    impl_->write_request(build_request(request_id, input));
    return parse_response(
        request_id,
        impl_->read_response("result " + std::to_string(request_id), request_id, impl_->response_timeout()),
        collect_inspection,
        input.board == nullptr ? 0 : input.board->size());
}

AIInspection ExternalAISession::exchange_v2(
    std::string_view command,
    const AIInput& input,
    std::chrono::milliseconds deadline,
    std::chrono::milliseconds response_wait) {
    if (game_state_ != ExternalAIGameState::Active) {
        throw std::logic_error("start_game must be called before think or inspect");
    }
    const std::size_t request_id = next_request_id_++;
    impl_->write_request(build_decision_frame(command, request_id, game_id_, deadline, input));
    // 候補と診断は inspect の応答だけで集める（think は軽い応答）
    return parse_response(
        request_id,
        impl_->read_response("result " + std::to_string(request_id), request_id, response_wait),
        command == "inspect",
        input.board == nullptr ? 0 : input.board->size());
}

std::optional<std::chrono::milliseconds> external_decision_deadline_ms(
    std::chrono::milliseconds response_timeout,
    const SearchDeadline& deadline,
    SearchDeadline::Clock::time_point now) noexcept {
    // キャンセル済みは残り 0 と同じく、要求を送らない
    const auto remaining = remaining_time_for_deadline(deadline, now);
    if (!remaining.has_value()) {
        return response_timeout;
    }
    if (*remaining == 0) {
        return std::nullopt;
    }
    // 残り時間は Runtime の応答待ち（response_timeout）を超えて伝えない
    const auto cap = static_cast<std::uint64_t>(std::max<std::int64_t>(response_timeout.count(), 0));
    return std::chrono::milliseconds(static_cast<std::int64_t>(std::min(*remaining, cap)));
}

AIOutput ExternalAISession::think_with_deadline(const AIInput& input, const SearchDeadline& deadline, SearchDeadline::Clock::time_point now) {
    if (protocol_ == ExternalAIProtocolVersion::V1) {
        // V1 の frame には deadline_ms が無いので、期限の有無にかかわらず従来の経路を使う
        return think(input);
    }
    const auto ms = external_decision_deadline_ms(impl_->response_timeout(), deadline, now);
    if (!ms.has_value()) {
        // 期限切れ・キャンセル済みは外部 AI へ送らず、手の無い判断結果を返す
        AIOutput output;
        if (deadline.cancelled) {
            output.decision.kind = AIDecisionKind::Cancelled;
        } else {
            output.decision = decision_timeout();
        }
        return output;
    }
    if (game_state_ != ExternalAIGameState::Active) {
        throw std::logic_error("start_game must be called before think or inspect");
    }
    // 応答待ちの上限も送った deadline_ms と同じ値にし、期限を過ぎても外部 AI の応答を待ち続けない（#454）
    return exchange_v2("think", input, *ms, *ms).output;
}

ExternalMatchScope::ExternalMatchScope(ExternalAISession& session, std::string_view game_id) : session_(session) {
    session_.start_game(game_id);
}

ExternalMatchScope::~ExternalMatchScope() {
    if (!open_) return;
    try {
        session_.end_game();
    } catch (...) {
        // デストラクタからは例外を投げない。失敗を知りたい時は close を明示的に呼ぶ
    }
}

void ExternalMatchScope::close() {
    if (!open_) return;
    open_ = false;
    session_.end_game();
}

}  // namespace kadoka::othello
