#include "kadoka_othello/process_launcher.hpp"

#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace kadoka::othello {
namespace {

#ifdef _WIN32

/*
{
  "責務": { "quote_windows_arg": "1つの引数を CreateProcessA のコマンドライン用に引用する（#27）" },
  "処理": [
    "空、または空白・タブ・引用符を含まない引数はそのまま返す",
    "引用符の直前の \\ を2倍にし、引用符自体は \\\" にする",
    "末尾の \\ は閉じ引用符の前で2倍にする"
  ],
  "引数": { "value": "引用する引数の値" },
  "戻り値": { "quoted": "CreateProcessA のコマンドラインへ連結できる引用済みの文字列" },
  "補足": ["MSVCRT の argv 解析規則に従う。shell（cmd.exe）は経由しない"]
}
*/
std::string quote_windows_arg(const std::string& value) {
    if (!value.empty() && value.find_first_of(" \t\"") == std::string::npos) return value;
    std::string result = "\"";
    std::size_t backslashes = 0;
    for (const char ch : value) {
        if (ch == '\\') {
            // 次の文字が引用符・末尾のときに備えて、連続する \ を数えておく
            ++backslashes;
            continue;
        }
        if (ch == '"') {
            // 引用符の前の \ は2倍にし、引用符自体は \" として残す
            result.append(backslashes * 2 + 1, '\\');
            result.push_back('"');
            backslashes = 0;
            continue;
        }
        result.append(backslashes, '\\');
        backslashes = 0;
        result.push_back(ch);
    }
    // 末尾の \ は閉じ引用符を壊さないよう2倍にする
    result.append(backslashes * 2, '\\');
    result.push_back('"');
    return result;
}

#endif

}  // namespace

/*
{
  "責務": { "run_process_and_wait_with_timeout": "実行ファイルと引数の配列を shell を介さず直接起動し、制限時間内に終わらなければ強制終了して回収する（#27, #55）" },
  "処理": [
    "POSIX では fork の前に argv を組み立て、子で execvp する。exec に失敗した子は 127 で終了する",
    "制限時間が 0 以下なら blocking の waitpid で終了を待つ",
    "制限時間があれば waitpid(WNOHANG) を 5ms 間隔で確かめ、期限切れなら SIGKILL を送って blocking の waitpid で回収する",
    "Windows では実行ファイルと各引数を個別に引用して CreateProcessA へ渡す",
    "Windows では WaitForSingleObject に制限時間を渡し、期限切れなら TerminateProcess のうえで有限時間の待機をして回収する"
  ],
  "引数": {
    "executable": "起動する実行ファイルのパス",
    "arguments": "実行ファイルへ渡す引数。各要素が1つの引数になる",
    "timeout": "子プロセスに許す最大の実行時間。0 以下は無制限"
  },
  "戻り値": { "exit_code": "子プロセスの終了コード。シグナル終了は 128 + シグナル番号。起動不能は 127" },
  "副作用": "子プロセスを1つ起動する。期限切れの時は子プロセスを強制終了し、回収する",
  "エラー": {
    "ProcessTimeoutError": "制限時間内に終わらなかった時（子プロセスは強制終了・回収済み）",
    "std::runtime_error": "fork・wait・強制終了等の OS 呼び出しが失敗した時"
  },
  "補足": [
    "強制終了は直接の子プロセスだけに行い、その孫プロセスは対象外",
    "期限切れ後の回収が失敗しても、ProcessTimeoutError を優先して投げる"
  ]
}
*/
int run_process_and_wait_with_timeout(
    const std::string& executable,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds timeout) {
#ifdef _WIN32
    std::string command = quote_windows_arg(executable);
    for (const std::string& argument : arguments) {
        command += ' ';
        command += quote_windows_arg(argument);
    }
    std::vector<char> command_buffer(command.begin(), command.end());
    command_buffer.push_back('\0');

    STARTUPINFOA startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process_info{};
    // lpApplicationName を NULL にして、コマンドライン先頭の引用済み実行ファイルを使う
    const BOOL created = CreateProcessA(
        nullptr,
        command_buffer.data(),
        nullptr,
        nullptr,
        FALSE,
        0,
        nullptr,
        nullptr,
        &startup,
        &process_info);
    if (!created) return 127;

    // 制限時間が無い時は INFINITE で待つ。DWORD の上限を超える値は上限に丸める
    DWORD wait_ms = INFINITE;
    if (timeout.count() > 0) {
        const auto clamped = timeout.count() < static_cast<long long>(INFINITE)
            ? timeout.count()
            : static_cast<long long>(INFINITE) - 1;
        wait_ms = static_cast<DWORD>(clamped);
    }
    const DWORD waited = WaitForSingleObject(process_info.hProcess, wait_ms);
    if (waited == WAIT_TIMEOUT) {
        // 期限切れの子は強制終了し、有限時間だけ終了を待って回収する
        TerminateProcess(process_info.hProcess, 1);
        WaitForSingleObject(process_info.hProcess, 5000);
        CloseHandle(process_info.hThread);
        CloseHandle(process_info.hProcess);
        throw ProcessTimeoutError("process exceeded its time limit and was terminated");
    }
    if (waited != WAIT_OBJECT_0) {
        CloseHandle(process_info.hThread);
        CloseHandle(process_info.hProcess);
        throw std::runtime_error("failed to wait for process");
    }
    DWORD exit_code = 127;
    GetExitCodeProcess(process_info.hProcess, &exit_code);
    CloseHandle(process_info.hThread);
    CloseHandle(process_info.hProcess);
    return static_cast<int>(exit_code);
#else
    // argv は fork の前に作る。子プロセスで割り当てを行わないため
    std::vector<std::string> storage;
    storage.reserve(arguments.size() + 1);
    storage.push_back(executable);
    storage.insert(storage.end(), arguments.begin(), arguments.end());
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (std::string& item : storage) argv.push_back(item.data());
    argv.push_back(nullptr);

    const pid_t child = ::fork();
    if (child < 0) throw std::runtime_error("failed to fork process");
    if (child == 0) {
        ::execvp(executable.c_str(), argv.data());
        // exec に失敗した時は、親へ「起動できなかった」ことを 127 で伝える
        ::_exit(127);
    }

    int status = 0;
    if (timeout.count() <= 0) {
        // 制限なし: EINTR で中断されたら待機を続ける
        while (::waitpid(child, &status, 0) < 0) {
            if (errno != EINTR) throw std::runtime_error("failed to wait for process");
        }
    } else {
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        for (;;) {
            const pid_t result = ::waitpid(child, &status, WNOHANG);
            if (result == child) break;
            if (result < 0) {
                if (errno == EINTR) continue;
                throw std::runtime_error("failed to wait for process");
            }
            if (std::chrono::steady_clock::now() >= deadline) {
                // 期限切れ: 強制終了し、必ず回収してから例外にする（残留・ゾンビ化を防ぐ）
                ::kill(child, SIGKILL);
                while (::waitpid(child, &status, 0) < 0 && errno == EINTR) {
                }
                throw ProcessTimeoutError("process exceeded its time limit and was terminated");
            }
            // 終了確認の間隔。制限時間に対して十分短く、CPU を消費しない程度の長さ
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 127;
#endif
}

/*
{
  "責務": { "run_process_and_wait": "実行ファイルと引数の配列を shell を介さず直接起動し、制限時間なしで終了を待って終了コードを返す（#27）" },
  "処理": ["run_process_and_wait_with_timeout を制限時間 0（無制限）で呼ぶ"],
  "引数": {
    "executable": "起動する実行ファイルのパス",
    "arguments": "実行ファイルへ渡す引数。各要素が1つの引数になる"
  },
  "戻り値": { "exit_code": "子プロセスの終了コード。シグナル終了は 128 + シグナル番号。起動不能は 127" },
  "副作用": "子プロセスを1つ起動し、終了するまで待つ",
  "エラー": { "std::runtime_error": "fork・wait・パイプ等の OS 呼び出しが失敗した時" }
}
*/
int run_process_and_wait(
    const std::string& executable,
    const std::vector<std::string>& arguments) {
    return run_process_and_wait_with_timeout(executable, arguments, std::chrono::milliseconds(0));
}

}  // namespace kadoka::othello
