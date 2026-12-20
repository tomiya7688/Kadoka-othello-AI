#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/ai.hpp"
#include "kadoka_othello/search_budget.hpp"

namespace kadoka::othello {

// 応答1回（最初の行から end まで）の上限。超えたら ExternalAIProtocolError にして子プロセスを止める（Issue #34）
// 総バイト数は改行を含み、end と遅れた応答の読み捨てた行も数える
inline constexpr std::size_t kExternalAIMaxResponseBytes = 1024 * 1024;
// 応答の行数の上限（end を除く。ヘッダも数える）
inline constexpr std::size_t kExternalAIMaxResponseLines = 4096;
// 1行の長さの上限（改行を除く）
inline constexpr std::size_t kExternalAIMaxLineBytes = 64 * 1024;

/*
{
  "責務": { "build_decision_frame": "V2 の think または inspect の frame を作る" },
  "処理": [
    "ヘッダに command・request ID・game ID を載せる",
    "deadline_ms には残り時間（ミリ秒）を載せる。壁時計の時刻は載せない（#454）",
    "状態は CoreState v2 で送る"
  ],
  "引数": {
    "command": "think または inspect",
    "request_id": "応答と照合する要求の ID",
    "game_id": "対局の識別子",
    "deadline": "この判断に許される残り時間",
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
    const AIInput& input);

/*
{
  "責務": { "external_decision_deadline_ms": "SearchDeadline から外部 AI へ送る deadline_ms（残り時間）を決める" },
  "処理": [
    "期限なし（無制限）なら response_timeout をそのまま返す",
    "期限ありなら、残り時間（is_expired と同じ >= 判定で 0 以下は 0）と response_timeout の小さい方を返す",
    "残り 0 またはキャンセル済みなら nullopt を返す（要求を送らない）"
  ],
  "引数": {
    "response_timeout": "Runtime の応答待ちの上限",
    "deadline": "期限とキャンセルの状態",
    "now": "判定時点の monotonic clock の時刻（テストでは fake clock）"
  },
  "戻り値": { "optional<milliseconds>": "送る残り時間。送らない時は nullopt" },
  "副作用": "なし"
}
*/
std::optional<std::chrono::milliseconds> external_decision_deadline_ms(
    std::chrono::milliseconds response_timeout,
    const SearchDeadline& deadline,
    SearchDeadline::Clock::time_point now) noexcept;

/*
{
  "責務": { "ExternalAIProcessExitError": "外部AIの子プロセスが応答の完了前に終了したことを、他の失敗と区別して伝える" },
  "補足": [
    "Runtime は process_exit の Error の判断結果に変換する",
    "std::runtime_error を継承するので、従来の捕捉はそのまま動く"
  ]
}
*/
class ExternalAIProcessExitError final : public std::runtime_error {
public:
    explicit ExternalAIProcessExitError(const std::string& message) : std::runtime_error(message) {}
};

/*
{
  "責務": { "ExternalAIProtocolVersion": "外部AIとの通信に使う framing の版を表す" },
  "補足": [
    "V1: 従来の request/result。move だけの AI も使える。lifecycle は無い",
    "V2: start_game・think・inspect・end_game の lifecycle と、DecisionResult v2 の応答"
  ]
}
*/
enum class ExternalAIProtocolVersion : std::uint8_t {
    V1 = 1,
    V2 = 2,
};

/*
{
  "責務": { "ExternalAISessionMode": "子プロセスの寿命を表す。1対局ごとに作り直すか、リセットして再利用するか" },
  "補足": [
    "ProcessPerMatch: 1対局1プロセス。end_game の後は使えず、プロセスは終了する",
    "ReusableWithReset: end_game の後もプロセスを残し、次の start_game の ACK でリセットを確かめる。V2 だけで使える"
  ]
}
*/
enum class ExternalAISessionMode : std::uint8_t {
    ProcessPerMatch,
    ReusableWithReset,
};

/*
{
  "責務": { "ExternalAIGameState": "V2 の対局の状態（開始前・進行中・終了）を表す" },
  "補足": ["start_game の ACK を受けたら Active になり、end_game の後は ReusableWithReset なら NotStarted、ProcessPerMatch なら Finished になる"]
}
*/
enum class ExternalAIGameState : std::uint8_t {
    NotStarted,
    Active,
    Finished,
};

/*
{
  "責務": { "ExternalAITimeoutError": "外部AIの応答が制限時間内に来なかったことを、他の失敗と区別して伝える" },
  "補足": ["std::runtime_error を継承するので、従来の捕捉はそのまま動く"]
}
*/
class ExternalAITimeoutError final : public std::runtime_error {
public:
    ExternalAITimeoutError() : std::runtime_error("external AI response timed out") {}
};

/*
{
  "責務": { "ExternalAIProtocolError": "外部AIの応答の内容が規約に合わないことを、通信の失敗と区別して伝える" },
  "補足": [
    "応答1行は読み切っているので、同じ子プロセスとの以後のやり取りは続けられる",
    "std::runtime_error を継承するので、従来の捕捉はそのまま動く"
  ]
}
*/
class ExternalAIProtocolError final : public std::runtime_error {
public:
    explicit ExternalAIProtocolError(const std::string& message) : std::runtime_error(message) {}
};

/*
{
  "責務": { "ExternalAISessionConfig": "外部AIの子プロセスと通信の設定を保持する" },
  "フィールド": {
    "executable": "起動する実行ファイル（空は不可）",
    "arguments": "実行ファイルへ渡す引数",
    "response_timeout": "1回の応答の制限時間。V2 では deadline_ms としても AI へ伝える",
    "protocol": "通信の版。既定は V1（従来の AI と互換）",
    "session_mode": "子プロセスの寿命。既定は ProcessPerMatch"
  },
  "補足": ["ReusableWithReset は V2 でなければ使えない（ACK によるリセットの確認が必要なため）"]
}
*/
struct ExternalAISessionConfig {
    std::string executable;
    std::vector<std::string> arguments;
    std::chrono::milliseconds response_timeout{5000};
    ExternalAIProtocolVersion protocol{ExternalAIProtocolVersion::V1};
    ExternalAISessionMode session_mode{ExternalAISessionMode::ProcessPerMatch};
};

/*
{
  "責務": { "ExternalAISession": "外部AIの子プロセスを1つ所有し、stdin/stdout の框付き要求と応答を行う長寿命の通信口" },
  "処理": [
    "V1 は request/result で盤面を送り、判断と候補を受け取る（従来どおり）",
    "V2 は start_game の ACK を待ってから think・inspect を行い、end_game で対局を閉じる",
    "think は判断（DecisionResult）と標準の計測値だけを返す。inspect は候補と診断も返す"
  ],
  "補足": [
    "1つのインスタンスは1つの子プロセスに対応する",
    "応答の時間切れは ExternalAITimeoutError、子プロセスの終了は ExternalAIProcessExitError、不正な応答は ExternalAIProtocolError で伝える",
    "手の検証は行わない。提案された手は呼び出し側が Game に渡し、Core が InvalidMove として扱う"
  ]
}
*/
class ExternalAISession {
public:
    /*
    {
      "責務": { "ExternalAISession": "設定に従って子プロセスを起動し、通信の状態を初期化する" },
      "引数": { "config": "子プロセスと通信の設定" },
      "例外": {
        "std::invalid_argument": "実行ファイルが空、または ReusableWithReset を V1 で指定した場合"
      }
    }
    */
    explicit ExternalAISession(ExternalAISessionConfig config);
    ~ExternalAISession();

    ExternalAISession(ExternalAISession&&) noexcept;
    ExternalAISession& operator=(ExternalAISession&&) noexcept;

    ExternalAISession(const ExternalAISession&) = delete;
    ExternalAISession& operator=(const ExternalAISession&) = delete;

    /*
    {
      "責務": { "start_game": "対局の開始を子プロセスに伝え、ACK を受けてから Active にする（V2 のみ。V1 では何もしない）" },
      "引数": { "game_id": "対局（match instance）の識別子。空白と制御文字を含まない空でない文字列" },
      "副作用": "start_game の frame を送り、ACK を読む。ACK が無ければ時間切れや不正な応答の例外になる",
      "例外": {
        "std::logic_error": "対局が既に進行中、または ProcessPerMatch で終了済みの場合",
        "std::invalid_argument": "game_id が空、または空白や制御文字を含む場合"
      },
      "補足": ["reusable_with_reset の再開始でも ACK を必須にし、リセットの完了を確かめる"]
    }
    */
    void start_game(std::string_view game_id);

    /*
    {
      "責務": { "end_game": "対局の終了を伝える（V2 のみ。V1 では何もしない）" },
      "副作用": [
        "ProcessPerMatch: end_game の frame を送らず、子プロセスの stdin を閉じて終了させる。以後は使えない",
        "ReusableWithReset: end_game の frame を送り、ACK を読んでからプロセスを残す"
      ],
      "例外": { "ExternalAITimeoutError": "ReusableWithReset で ACK が時間内に来なかった場合" },
      "補足": ["対局中でなければ何もしない（冪等）"]
    }
    */
    void end_game();

    /*
    {
      "責務": { "think": "判断（DecisionResult）と標準の計測値を求める。候補と診断は集めない（V2 の think・V1 の request とも、#148）" },
      "引数": { "input": "CoreState v2 に相当する盤面・手番・時間・規則" },
      "戻り値": { "AIOutput": "判断結果と標準の計測値" },
      "副作用": "think（V2）または request（V1）の frame を送り、応答を読む",
      "例外": {
        "std::logic_error": "V2 で start_game の前に呼んだ場合",
        "ExternalAITimeoutError": "応答が制限時間内に来なかった場合",
        "ExternalAIProcessExitError": "応答の完了前に子プロセスが終了した場合",
        "ExternalAIProtocolError": "応答の内容が規約に合わない場合"
      }
    }
    */
    [[nodiscard]] AIOutput think(const AIInput& input);

    /*
    {
      "責務": { "think_with_deadline": "SearchDeadline の残り時間を deadline_ms にして think を求める。期限切れなら外部 AI へ送らない" },
      "処理": [
        "external_decision_deadline_ms で残り時間を決める（残り時間と response_timeout の小さい方）",
        "残り 0 なら要求を送らず、Timeout（キャンセル済みなら Cancelled）の判断結果を返す（例外にしない）",
        "送る deadline_ms と同じ値を応答待ちの上限にする。期限が無ければ response_timeout",
        "V1 の frame には deadline_ms が無いので、従来の think と同じ経路にする"
      ],
      "引数": { "input": "盤面の状態", "deadline": "期限とキャンセルの状態", "now": "判定時点の monotonic clock の時刻" },
      "戻り値": { "AIOutput": "判断結果と標準の計測値" },
      "例外": "think と同じ"
    }
    */
    [[nodiscard]] AIOutput think_with_deadline(
        const AIInput& input,
        const SearchDeadline& deadline,
        SearchDeadline::Clock::time_point now = SearchDeadline::Clock::now());

    /*
    {
      "責務": { "inspect": "判断・候補・診断をすべて求める（V1 は従来の request、V2 は inspect の frame）" },
      "引数": { "input": "CoreState v2 に相当する盤面・手番・時間・規則" },
      "戻り値": { "AIInspection": "判断結果、候補、診断" },
      "副作用": "request または inspect の frame を送り、応答を読む",
      "例外": "think と同じ"
    }
    */
    [[nodiscard]] AIInspection inspect(const AIInput& input);

private:
    class Impl;
    ExternalAIProtocolVersion protocol_;
    ExternalAISessionMode session_mode_;
    std::unique_ptr<Impl> impl_;
    ExternalAIGameState game_state_{ExternalAIGameState::NotStarted};
    std::string game_id_;
    std::size_t next_request_id_{1};

    /*
    {
      "責務": { "exchange_v1": "V1 の request frame を送り、判断と計測値（inspect なら候補と診断も）を受け取る" },
      "引数": {
        "input": "送る盤面の状態",
        "collect_inspection": "真なら候補と診断を保持する（inspect）。偽なら保持しない（think・#148）"
      },
      "戻り値": { "AIInspection": "応答の内容" }
    }
    */
    AIInspection exchange_v1(const AIInput& input, bool collect_inspection);

    /*
    {
      "責務": { "exchange_v2": "V2 の think または inspect の frame を送り、応答を受け取る" },
      "処理": [
        "対局中でなければ logic_error にする",
        "request ID を発番し、deadline_ms と CoreState v2 を送る",
        "応答を response_wait の上限で読む"
      ],
      "引数": {
        "command": "think または inspect",
        "input": "送る盤面の状態",
        "deadline": "deadline_ms に載せる残り時間",
        "response_wait": "応答待ちの上限（1行ごと）。決定期限があれば deadline と同じ値、無ければ response_timeout"
      },
      "戻り値": { "AIInspection": "応答の内容" },
      "例外": "応答待ちの上限で読み切れなければ ExternalAITimeoutError（think と同じ）"
    }
    */
    AIInspection exchange_v2(
        std::string_view command,
        const AIInput& input,
        std::chrono::milliseconds deadline,
        std::chrono::milliseconds response_wait);
};

/*
{
  "責務": { "ExternalMatchScope": "対局の開始と終了を1つの範囲にする。範囲を抜けたら、対局の終了（end_game）を必ず送る（#452・明示的な対局の境界）" },
  "処理": [
    "構築で start_game を送り、対局を始める",
    "close で end_game を送って対局を閉じる。close の後は何もしない",
    "範囲を抜ける時、まだ閉じていなければ end_game を送る（例外の経路でも対局を閉じるため）"
  ],
  "補足": ["範囲を抜ける時の end_game の失敗は、例外にせず捨てる（デストラクタから例外を投げないため）。失敗を知りたい時は close を明示的に呼ぶ"]
}
*/
class ExternalMatchScope {
public:
    /*
    {
      "責務": { "ExternalMatchScope 初期化": "対局を始める（start_game）" },
      "引数": {
        "session": "対局を行う外部 AI の session",
        "game_id": "対局の識別子（start_game と同じ規則）"
      },
      "エラー": { "invalid_argument・logic_error": "start_game と同じ" }
    }
    */
    ExternalMatchScope(ExternalAISession& session, std::string_view game_id);
    ~ExternalMatchScope();
    ExternalMatchScope(const ExternalMatchScope&) = delete;
    ExternalMatchScope& operator=(const ExternalMatchScope&) = delete;

    /*
    {
      "責務": { "close": "対局を終える（end_game）。2 回目以降は何もしない" },
      "エラー": { "logic_error": "end_game と同じ（対局の状態が合わない時）" }
    }
    */
    void close();

private:
    ExternalAISession& session_;
    bool open_{true};
};

}  // namespace kadoka::othello
