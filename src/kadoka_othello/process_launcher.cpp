#include "kadoka_othello/process_launcher.hpp"

#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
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
  "責務": { "run_process_and_wait": "実行ファイルと引数の配列を shell を介さず直接起動し、終了を待って終了コードを返す（#27）" },
  "処理": [
    "POSIX では fork の前に argv を組み立て、子で execvp する。exec に失敗した子は 127 で終了する",
    "Windows では実行ファイルと各引数を個別に引用して CreateProcessA へ渡す",
    "親は子の終了を待ち、終了コードを返す"
  ],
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

    WaitForSingleObject(process_info.hProcess, INFINITE);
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

    // EINTR で中断されたら待機を続ける
    int status = 0;
    while (::waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) throw std::runtime_error("failed to wait for process");
    }
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 127;
#endif
}

}  // namespace kadoka::othello
