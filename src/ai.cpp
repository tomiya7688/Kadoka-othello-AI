#include "kadoka_othello/ai.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>
#include <stdexcept>

#include "kadoka_othello/rules.hpp"

namespace kadoka::othello {
namespace {

/*
{
  "責務": { "parse_u64_metric": "標準AI metricの符号なし10進整数を、範囲内で厳密に読む" },
  "処理": [
    "from_chars で桁の並びだけを読む（符号・空白・接頭辞は受理しない）",
    "空、解析失敗、末尾に余りがある、範囲外のいずれかなら拒否する"
  ],
  "引数": {
    "key": "metric の名前（エラー表示用）",
    "value": "metric の値の文字列"
  },
  "戻り値": { "parsed": "読めた符号なし64bit整数" },
  "エラー": {
    "std::invalid_argument": "符号・空白・桁以外・範囲外の値を受け取った時。メッセージに key と value を含む"
  },
  "補足": [
    "stoull は \"-1\" を折り返して受理するため使わない"
  ]
}
*/
// 符号・空白・接頭辞を許さず、桁の並びだけを受理する（stoull は "-1" を折り返すため使わない）
std::uint64_t parse_u64_metric(
    std::string_view key,
    std::string_view value) {
    std::uint64_t parsed = 0;
    const char* first = value.data();
    const char* last = value.data() + value.size();
    const auto result = std::from_chars(first, last, parsed, 10);
    // 空・解析失敗・末尾の余り・範囲外（overflow）を、どれも拒否する
    if (value.empty() || result.ec != std::errc{} || result.ptr != last) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) + "=" + std::string(value) +
            " must be an unsigned integer");
    }
    return parsed;
}

/*
{
  "責務": { "parse_double_metric": "標準AI metricの有限な数を厳密に読む（nan・inf は計測値として扱わない）" },
  "処理": [
    "先頭の空白を拒否し、stod で読む",
    "変換できない、末尾に余りがある、範囲外の時は拒否する",
    "読めた値が有限（nan・±inf 以外）であることを確認する"
  ],
  "引数": {
    "key": "metric の名前（エラー表示用）",
    "value": "metric の値の文字列"
  },
  "戻り値": { "parsed": "読めた有限の倍精度浮動小数点数" },
  "エラー": {
    "std::invalid_argument": "数として読めない・先頭に空白がある・末尾に余りがある・nan/inf の時。メッセージに key と value を含む"
  },
  "補足": [
    "符号の正負は呼び出し側（apply_standard_ai_metric）が判定する"
  ]
}
*/
double parse_double_metric(
    std::string_view key,
    std::string_view value) {
    std::size_t consumed = 0;
    double parsed = 0.0;
    // 先頭の空白は stod が読み飛ばすため、ここで先に拒否する
    if (value.empty() || std::isspace(static_cast<unsigned char>(value.front()))) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) + "=" + std::string(value) +
            " must be numeric");
    }
    try {
        parsed = std::stod(std::string(value), &consumed);
    } catch (const std::logic_error&) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) + "=" + std::string(value) +
            " must be numeric");
    }
    if (consumed != value.size() || !std::isfinite(parsed)) {
        throw std::invalid_argument(
            "AI metric " + std::string(key) + "=" + std::string(value) +
            " must be a finite number");
    }
    return parsed;
}

}  // namespace

/*
{
  "責務": { "apply_standard_ai_metric": "標準AI metric（nodes / simulations / depth / search_effort）の値を検証して AIOutput へ反映する" },
  "処理": [
    "nodes / simulations / depth は符号なし整数として読み、depth は size_t の範囲内に収める",
    "search_effort は有限な数として読み、負値を拒否する",
    "それ以外の未知の metric は何もせず保持しない（現行方針）"
  ],
  "引数": {
    "output": "計測値を反映する対象",
    "key": "metric の名前",
    "value": "metric の値の文字列"
  },
  "戻り値": [],
  "副作用": { "output.metrics": "検証を通った標準 metric の値だけを設定する" },
  "エラー": {
    "std::invalid_argument": "値が規約に合わない時（符号・overflow・nan/inf・負の search_effort）。メッセージに key と value を含む",
    "std::out_of_range": "depth が size_t の範囲を超える時"
  },
  "補足": [
    "検証に失敗した時は output を変更しない（値を設定するのは検証の後）"
  ]
}
*/
void apply_standard_ai_metric(
    AIOutput& output,
    std::string_view key,
    std::string_view value) {
    if (key == "nodes") {
        output.metrics.nodes = parse_u64_metric(key, value);
    } else if (key == "simulations") {
        output.metrics.simulations = parse_u64_metric(key, value);
    } else if (key == "depth") {
        const std::uint64_t depth = parse_u64_metric(key, value);
        if (depth > std::numeric_limits<std::size_t>::max()) {
            throw std::out_of_range("AI metric depth is too large");
        }
        output.metrics.depth = static_cast<std::size_t>(depth);
    } else if (key == "search_effort") {
        const double effort = parse_double_metric(key, value);
        // 負の努力量は定義に反するため拒否する（-0.0 は 0 と同じ扱い）
        if (effort < 0.0) {
            throw std::invalid_argument(
                "AI metric search_effort=" + std::string(value) + " must not be negative");
        }
        output.metrics.search_effort = effort;
    }
}

AIInspection IAIEngine::inspect(const AIInput& input) {
    AIInspection inspection;
    inspection.output = think(input);
    return inspection;
}

void IAIEngine::start_game(const MatchAIContext& context) {
    // 既定の実体は対局の状態を持たないので、開始の通知は何もしない
    static_cast<void>(context);
}

void IAIEngine::end_game() {
    // 既定の実体は対局の終わりに解放する資源を持たない
}

RandomAI::RandomAI(std::uint64_t seed)
    : rng_(seed == 0 ? std::random_device{}() : seed) {}

std::string RandomAI::id() const {
    return "kadoka.random";
}

/*
{
  "責務": { "think": "合法手から seed に従って 1 手を選ぶ（剰余で添字を決め、処理系の分布に依らない）" },
  "処理": ["合法手を作り、mt19937_64 の出力を合法手の数で割った余りを添字にする"],
  "引数": { "input": "局面・手番・ルール。board は null であってはならない" },
  "戻り値": { "AIOutput": "選んだ手" },
  "エラー": { "std::invalid_argument": "board が null、または合法手が無い時" }
}
*/
AIOutput RandomAI::think(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("RandomAI requires board input");
    }
    const std::vector<Position> legal_moves =
        rules::legal_moves(*input.board, input.side_to_move);
    if (legal_moves.empty()) {
        throw std::invalid_argument("RandomAI requires at least one legal move");
    }

    // 剰余で添字を決める。std::uniform_int_distribution は処理系で結果が違い、Windows と POSIX で対局が食い違うため使わない
    const std::size_t index = static_cast<std::size_t>(rng_() % legal_moves.size());
    return AIOutput{legal_moves[index]};
}

/*
{
  "責務": { "inspect": "think と同じ手を選び、診断（エンジン名・戦略・合法手の数）を付けて返す" },
  "処理": ["think と同じく、mt19937_64 の出力を合法手の数で割った余りを添字にする"],
  "引数": { "input": "局面・手番・ルール。board は null であってはならない" },
  "戻り値": { "AIInspection": "選んだ手と診断" },
  "エラー": { "std::invalid_argument": "board が null、または合法手が無い時" }
}
*/
AIInspection RandomAI::inspect(const AIInput& input) {
    if (input.board == nullptr) {
        throw std::invalid_argument("RandomAI requires board input");
    }
    const std::vector<Position> legal_moves =
        rules::legal_moves(*input.board, input.side_to_move);
    if (legal_moves.empty()) {
        throw std::invalid_argument("RandomAI requires at least one legal move");
    }

    // 剰余で添字を決める。std::uniform_int_distribution は処理系で結果が違い、Windows と POSIX で対局が食い違うため使わない
    const std::size_t index = static_cast<std::size_t>(rng_() % legal_moves.size());
    AIInspection inspection;
    inspection.output = AIOutput{legal_moves[index]};
    inspection.diagnostics.push_back({"engine", id()});
    inspection.diagnostics.push_back({"strategy", "uniform_random_legal_move"});
    inspection.diagnostics.push_back({"legal_move_count", std::to_string(legal_moves.size())});
    const double policy = 1.0 / static_cast<double>(legal_moves.size());
    for (const Position move : legal_moves) {
        inspection.candidates.push_back({move, 0.0, policy});
    }
    return inspection;
}

AIOutput invoke_ai(
    AIPackage package,
    const AIInput& input) {
    if (package.engine == nullptr) {
        throw std::invalid_argument("AI package requires engine");
    }
    return package.engine->think(input);
}

AIInspection inspect_ai(
    AIPackage package,
    const AIInput& input) {
    if (package.engine == nullptr) {
        throw std::invalid_argument("AI package requires engine");
    }
    return package.engine->inspect(input);
}

}  // namespace kadoka::othello
