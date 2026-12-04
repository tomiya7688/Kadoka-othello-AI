#pragma once

#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/ai.hpp"

namespace kadoka::othello {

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

struct ExternalAISessionConfig {
    std::string executable;
    std::vector<std::string> arguments;
    std::chrono::milliseconds response_timeout{5000};
};

// Long-lived external AI transport. One instance owns one child process and
// exchanges framed requests/responses through stdin/stdout.
class ExternalAISession {
public:
    explicit ExternalAISession(ExternalAISessionConfig config);
    ~ExternalAISession();

    ExternalAISession(ExternalAISession&&) noexcept;
    ExternalAISession& operator=(ExternalAISession&&) noexcept;

    ExternalAISession(const ExternalAISession&) = delete;
    ExternalAISession& operator=(const ExternalAISession&) = delete;

    [[nodiscard]] AIInspection inspect(const AIInput& input);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    std::size_t next_request_id_{1};
};

}  // namespace kadoka::othello
