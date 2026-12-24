#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/pure_monte_carlo.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <istream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/evaluator_ai.hpp"
#include "kadoka_othello/external_ai_session.hpp"
#include "kadoka_othello/obake_kadoka.hpp"
#include "kadoka_othello/obake_maru.hpp"
#include "kadoka_othello/process_launcher.hpp"
#include "kadoka_othello/slime_ai.hpp"
#include "simple_learning/simple_learning_ai.hpp"

namespace kadoka::othello {
namespace {

std::string resolve_model_path(const AIPackageManifest& manifest) {
    if (manifest.model.empty()) return {};
    namespace fs = std::filesystem;
    fs::path path = fs::path(manifest.model);
    if (path.is_relative()) path = fs::path(manifest.source_directory) / path;
    return path.string();
}

std::filesystem::path resolve_entry_path(const AIPackageManifest& manifest) {
    namespace fs = std::filesystem;
    fs::path entry = fs::path(manifest.entry);
    if (entry.is_relative()) entry = fs::path(manifest.source_directory) / entry;
    return entry;
}

/*
{
  "責務": { "read_legacy_coordinate": "legacy 応答の座標の1つを、盤面の範囲内の符号なし整数として読む（#148 の検証）" },
  "処理": [
    "空白区切りの次の語を取り出す。取り出せなければ欠落として拒否する",
    "語が10進の数字だけ（空でなく、符号・小数点・文字を含まない）であることを確認する",
    "桁数が長すぎる語は盤面の外として拒否し、整数への変換で溢れないようにする",
    "値が盤面の1辺の大きさより小さいことを確認する"
  ],
  "引数": {
    "parser": "応答の1行を読んでいる stream",
    "size": "盤面の1辺の大きさ",
    "record": "エラーメッセージに出す応答の種類（move・candidate など）"
  },
  "戻り値": { "std::size_t": "範囲内の座標" },
  "例外": "欠落・非数値は malformed、範囲外は out-of-range の std::runtime_error を投げる（legacy 応答の既存の形式に合わせる）",
  "副作用": "stream の読み位置を進める"
}
*/
std::size_t read_legacy_coordinate(std::istream& parser, std::size_t size, const std::string& record) {
    // 盤面の大きさは小さいので、これより長い数字は必ず範囲外である
    constexpr std::size_t kMaxCoordinateDigits = 9;

    std::string token;
    if (!(parser >> token)) {
        throw std::runtime_error("legacy external AI response contains malformed " + record + " coordinate");
    }
    const bool all_digits = !token.empty() && std::all_of(token.begin(), token.end(), [](char c) {
        return std::isdigit(static_cast<unsigned char>(c)) != 0;
    });
    if (!all_digits) {
        throw std::runtime_error("legacy external AI response contains malformed " + record + " coordinate");
    }
    if (token.size() > kMaxCoordinateDigits) {
        throw std::runtime_error("legacy external AI response contains out-of-range " + record + " coordinate");
    }
    const std::size_t value = static_cast<std::size_t>(std::stoul(token));
    if (value >= size) {
        throw std::runtime_error("legacy external AI response contains out-of-range " + record + " coordinate");
    }
    return value;
}

/*
{
  "責務": { "read_legacy_position": "legacy 応答の行・列を1組の盤面の位置として読む（#148 の検証）" },
  "処理": [
    "行を read_legacy_coordinate で読む",
    "列を read_legacy_coordinate で読む",
    "2つの値を Position へ入れて返す"
  ],
  "引数": {
    "parser": "応答の1行を読んでいる stream",
    "board": "範囲の基準になる盤面",
    "record": "エラーメッセージに出す応答の種類（move・candidate など）"
  },
  "戻り値": { "Position": "盤面の範囲内の位置" },
  "例外": "read_legacy_coordinate と同じ（欠落・非数値・範囲外は std::runtime_error）",
  "副作用": "stream の読み位置を進める"
}
*/
Position read_legacy_position(std::istream& parser, const Board& board, const std::string& record) {
    Position position{};
    position.row = read_legacy_coordinate(parser, board.size(), record);
    position.col = read_legacy_coordinate(parser, board.size(), record);
    return position;
}

/*
{
  "責務": { "ClosureAIEngineFactory": "関数で実体を作る factory。組み込み・外部の両方の package で使う（#444）" },
  "処理": ["create_match_instance は保持した関数へ文脈を渡し、その結果を返す"],
  "フィールド": { "maker_": "対局の文脈から実体を作る関数。読み取り専用の共有資源をキャプチャしてよい" },
  "補足": ["キャプチャする資源は読み取り専用に限る。対局の状態は関数が返す実体の中に置く"]
}
*/
class ClosureAIEngineFactory final : public IAIEngineFactory {
public:
    using Maker = std::function<std::unique_ptr<IAIEngine>(const MatchAIContext&)>;

    /*
    {
      "責務": { "ClosureAIEngineFactory": "実体を作る関数を受け取る（#444）" },
      "引数": { "maker": "対局の文脈から実体を作る関数" }
    }
    */
    explicit ClosureAIEngineFactory(Maker maker) : maker_(std::move(maker)) {}

    /*
    {
      "責務": { "create_match_instance": "保持した関数で 1 対局分の実体を作る（#444）" },
      "引数": { "context": "対局の文脈" },
      "戻り値": { "unique_ptr<IAIEngine>": "この対局だけが使う実体" }
    }
    */
    std::unique_ptr<IAIEngine> create_match_instance(const MatchAIContext& context) const override {
        return maker_(context);
    }

private:
    Maker maker_;
};

/*
{
  "責務": { "make_native_factory": "組み込み AI の factory を作る。モデルの設定は一度だけ読む（#444）" },
  "処理": [
    "kadoka.random は seed を対局ごとに受け取り、実体を作る",
    "kadoka.obake_kadoka・kadoka.obake_maru は設定を読み、読み取り専用で共有する",
    "kadoka.slime は対局ごとに記憶表を作り、記憶を対局の間で持ち越さない（#309・#444）",
    "モデル付きの評価 AI は model を一度読み、対局ごとに評価器を作る",
    "未知の組み込み AI は読み込み時に拒否する"
  ],
  "引数": { "manifest": "検証済みの宣言" },
  "戻り値": { "shared_ptr<const IAIEngineFactory>": "組み込み AI の factory" },
  "副作用": "モデルファイルを読む",
  "エラー": { "invalid_argument": "未知の組み込み AI の時" }
}
*/
std::shared_ptr<const IAIEngineFactory> make_native_factory(const AIPackageManifest& manifest) {
    if (manifest.id == "kadoka.random") {
        return std::make_shared<ClosureAIEngineFactory>(
            [](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
                return std::make_unique<RandomAI>(context.seed);
            });
    }
    // 純粋モンテカルロ AI は profile の識別子から制限時間を決める（#139）。解析できない id は拒否する
    if (parse_pure_monte_carlo_profile_id(manifest.id)) {
        return std::make_shared<ClosureAIEngineFactory>(
            [id = manifest.id](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
                const auto config = make_pure_monte_carlo_config(id, context.seed);
                return std::make_unique<PureMonteCarloAI>(*config);
            });
    }
    if (manifest.id == "kadoka.obake_kadoka") {
        // 設定は読み取り専用。対局ごとの実体は値として受け取り、互いに触らない
        const auto config = std::make_shared<const ObakeKadokaConfig>(
            load_obake_kadoka_model(resolve_model_path(manifest)));
        return std::make_shared<ClosureAIEngineFactory>(
            [config](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
                return std::make_unique<ObakeKadokaAI>(context.seed, *config);
            });
    }
    if (manifest.id == "kadoka.slime") {
        // 記憶表は AI 実体ごとに作る。対局の間で記憶を持ち越さない（#444）
        return std::make_shared<ClosureAIEngineFactory>(
            [](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
                return std::make_unique<SlimeAI>(kSlimeAIDefaultNodeCount, context.seed);
            });
    }
    if (manifest.id == "kadoka.simple_learning") {
        // package の能力を先に検査する。10x10 以外を宣言した package は model を読む前に拒否する（#316）
        for (const std::size_t size : manifest.board_sizes) {
            if (size != simple_learning::kBoardSize10) {
                throw std::invalid_argument(
                    "simple_learning.unsupported_board: package は盤面 10 のみ対応（宣言は " + std::to_string(size) + "）");
            }
        }
        // 固定の seed から作る重みを一度だけ読み、対局ごとの実体は共有モデルを参照する（#315）
        const auto model = std::make_shared<const simple_learning::SimpleLearningModel>(
            simple_learning::load_package_model(resolve_model_path(manifest)));
        return std::make_shared<ClosureAIEngineFactory>(
            [model](const MatchAIContext&) -> std::unique_ptr<IAIEngine> {
                return std::make_unique<simple_learning::SimpleLearningAI>(model);
            });
    }
    if (manifest.id == "kadoka.obake_maru") {
        const auto config = std::make_shared<const ObakeMaruConfig>(
            load_obake_maru_model(resolve_model_path(manifest)));
        return std::make_shared<ClosureAIEngineFactory>(
            [config](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
                return std::make_unique<ObakeMaruAI>(context.seed, *config);
            });
    }

    const std::string model_path = resolve_model_path(manifest);
    if (!model_path.empty()) {
        const auto model = std::make_shared<const ModelRootDescriptor>(
            load_model_root_descriptor(model_path));
        if (model->engine == "kadoka.evaluator_ai.v1") {
            const std::string id = manifest.id;
            return std::make_shared<ClosureAIEngineFactory>(
                [id, model](const MatchAIContext&) -> std::unique_ptr<IAIEngine> {
                    return std::make_unique<EvaluatorAI>(id, *model);
                });
        }
    }

    throw std::invalid_argument("unknown built-in native AI: " + manifest.id);
}

class PersistentExternalProcessAI final : public IAIEngine {
public:
    /*
    {
      "責務": { "PersistentExternalProcessAI": "1 対局分の外部プロセス実体を作る。プロセスはまだ起動しない（#444）" },
      "引数": {
        "manifest": "検証済みの宣言",
        "script": "true なら Python などのスクリプトとして起動する",
        "game_id": "対局の識別子。空なら、このプロセス内で一意な識別子を作る",
        "reusable": "true なら V2 で子プロセスを end_game の後も残し、再利用する（#45）"
      },
      "副作用": "なし。プロセスは start_game か think で起動する"
    }
    */
    PersistentExternalProcessAI(AIPackageManifest manifest, bool script, std::string game_id, bool reusable)
        : manifest_(std::move(manifest)),
          session_(make_session_config(manifest_, script, reusable)),
          game_id_(game_id.empty() ? make_game_id() : std::move(game_id)),
          reusable_(reusable) {}

    /*
    {
      "責務": { "start_game": "対局の開始を子プロセスへ伝え、ACK を確かめる（#444）" },
      "処理": [
        "再利用の時は context の game_id を次の対局の識別子にする（#45）",
        "ensure_game_started を呼ぶ。失敗は記録せず、次の think で Error として返す"
      ],
      "引数": { "context": "対局の文脈。再利用しない時は game_id をコンストラクタで渡し済み" },
      "副作用": "子プロセスの起動と start_game の送信を行う（まだなら）"
    }
    */
    void start_game(const MatchAIContext& context) override {
        if (reusable_ && !game_started_ && !context.game_id.empty()) {
            game_id_ = context.game_id;
        }
        try {
            ensure_game_started();
        } catch (...) {
            // 開始に失敗しても対局は止めない。次の think で再試行し、結果を Error として返す
        }
    }

    /*
    {
      "責務": { "end_game": "対局の終了を子プロセスへ伝える（#444）" },
      "処理": [
        "対局を開始していなければ何もしない",
        "V2 の session は end_game で閉じる。ProcessPerMatch は子プロセスも終わる",
        "再利用の時は ReusableWithReset のため、プロセスは残り、次の start_game の ACK でリセットされる（#45）"
      ],
      "副作用": "end_game の送信、またはプロセスの終了を行う",
      "エラー": "通知の失敗は対局の結果を変えないため無視する。プロセスは破棄時に閉じる"
    }
    */
    void end_game() override {
        if (!game_started_) return;
        try {
            session_.end_game();
        } catch (...) {
            // 終了の通知に失敗しても、対局の結果は既に決まっている
        }
        game_started_ = false;
    }

    std::string id() const override { return manifest_.id; }

    AIOutput think(const AIInput& input) override {
        try {
            ensure_game_started();
            // 決定の期限は AIInput の時間制御から受け取る。無い時（無制限）は期限なしで渡す。
            // 応答待ちの上限（timeout_ms）は通信上の上限として session 側が別に適用する
            const SearchDeadline deadline = input.time_control
                ? search_deadline_from_snapshot(*input.time_control)
                : SearchDeadline{};
            return session_.think_with_deadline(input, deadline);
        } catch (...) {
            // 失敗は判断結果の Error・Timeout に変えて返す。想定外の例外はそのまま伝える
            AIOutput failed;
            failed.decision = decision_from_current_exception();
            return failed;
        }
    }

    AIInspection inspect(const AIInput& input) override {
        try {
            ensure_game_started();
            return session_.inspect(input);
        } catch (...) {
            AIInspection failed;
            failed.output.decision = decision_from_current_exception();
            return failed;
        }
    }

private:
    // 対局の開始は一度だけ。V1 の session では start_game は何もしない
    void ensure_game_started() {
        if (game_started_) return;
        session_.start_game(game_id_);
        game_started_ = true;
    }

    // 対局の識別子は、このプロセス内で一意な番号から作る
    static std::string make_game_id() {
        static std::atomic<std::uint64_t> next_match{1};
        return "match-" + std::to_string(next_match.fetch_add(1));
    }

    // 捕捉中の例外を判断結果へ変換する。知らない例外は再送出して呼び出し側へ伝える
    static AIDecision decision_from_current_exception() {
        try {
            throw;
        } catch (const ExternalAITimeoutError&) {
            // 応答時間切れは再試行の対象になる Timeout
            return decision_timeout();
        } catch (const ExternalAIProcessExitError& error) {
            return decision_error("process_exit", error.what());
        } catch (const ExternalAIProtocolError& error) {
            // 不正な応答は安定したコードの Error として返す
            return decision_error("invalid_response", error.what());
        } catch (...) {
            // 通信以外の失敗（書き込みの失敗など）は従来どおり呼び出し側へ伝える
            throw;
        }
    }

    static ExternalAISessionConfig make_session_config(
        const AIPackageManifest& manifest,
        bool script,
        bool reusable) {
        const std::filesystem::path entry = resolve_entry_path(manifest);
        ExternalAISessionConfig config;
        config.response_timeout = std::chrono::milliseconds(manifest.timeout_ms);
        // package の protocol_version 2 以上は lifecycle と DecisionResult v2 を使う。従来の package は V1 のまま
        config.protocol = manifest.protocol_version >= 2
            ? ExternalAIProtocolVersion::V2
            : ExternalAIProtocolVersion::V1;
        // 再利用は V2 だけ。V1 は ACK でリセットを確かめられないため、従来どおり対局ごとに作り直す（#45）
        config.session_mode = reusable && config.protocol == ExternalAIProtocolVersion::V2
            ? ExternalAISessionMode::ReusableWithReset
            : ExternalAISessionMode::ProcessPerMatch;

        if (script) {
            config.executable = manifest.executable.empty() ? "python" : manifest.executable;
            config.arguments = {entry.string(), "--kadoka-session"};
        } else if (!manifest.executable.empty()) {
            config.executable = manifest.executable;
            config.arguments = {entry.string(), "--kadoka-session"};
        } else {
            config.executable = entry.string();
            config.arguments = {"--kadoka-session"};
        }
        return config;
    }

    AIPackageManifest manifest_;
    ExternalAISession session_;
    std::string game_id_;
    bool reusable_{false};
    bool game_started_{false};
};

// Compatibility transport for old external packages. New packages use
// transport=persistent and never create request/response files per move.
class LegacyOneshotExternalProcessAI final : public IAIEngine {
public:
    LegacyOneshotExternalProcessAI(AIPackageManifest manifest, bool script)
        : manifest_(std::move(manifest)), script_(script) {}

    std::string id() const override { return manifest_.id; }

    /*
    {
      "責務": { "think": "判断と標準の計測値を求める。候補と診断は集めない（#148）" },
      "処理": ["run_oneshot を collect_inspection = false で呼び、output だけを返す"],
      "引数": { "input": "送る盤面の状態" },
      "戻り値": { "AIOutput": "判断と標準の計測値" },
      "例外": "run_oneshot と同じ",
      "副作用": "外部プロセスを1回起動し、一時ファイルを作って消す"
    }
    */
    AIOutput think(const AIInput& input) override {
        return run_oneshot(input, false).output;
    }

    /*
    {
      "責務": { "inspect": "判断・候補・診断をすべて求める（explicit inspect 用）" },
      "処理": ["run_oneshot を collect_inspection = true で呼ぶ"],
      "引数": { "input": "送る盤面の状態" },
      "戻り値": { "AIInspection": "判断・候補・診断" },
      "例外": "run_oneshot と同じ",
      "副作用": "外部プロセスを1回起動し、一時ファイルを作って消す"
    }
    */
    AIInspection inspect(const AIInput& input) override {
        return run_oneshot(input, true);
    }

private:
    /*
    {
      "責務": { "run_oneshot": "外部 AI のスクリプトを1回起動し、応答ファイルを読む" },
      "処理": [
        "盤面を canonical JSON の要求ファイルへ書き、run_process_and_wait で shell を介さず外部プロセスを起動する",
        "応答の move と標準の計測値を読む",
        "collect_inspection が真の時だけ候補と診断を保持する（偽の時は構文だけを読み飛ばす）",
        "一時ファイルを消す"
      ],
      "引数": {
        "input": "送る盤面の状態",
        "collect_inspection": "真なら候補と診断を保持する。偽なら think 用に保持しない（#148）"
      },
      "戻り値": { "AIInspection": "判断と計測値。collect_inspection が真の時だけ候補と診断を含む" },
      "例外": "盤面が無い・要求の作成・プロセス失敗・応答が無い・move が無い時は runtime_error 系",
      "副作用": "一時ディレクトリへ要求と応答のファイルを作り、外部プロセスを起動する"
    }
    */
    AIInspection run_oneshot(const AIInput& input, bool collect_inspection) {
        if (input.board == nullptr) throw std::invalid_argument("external AI requires board input");

        namespace fs = std::filesystem;
        const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
        const fs::path temp_dir = fs::temp_directory_path();
        const fs::path request_path = temp_dir / ("kadoka_ai_request_" + std::to_string(stamp) + ".txt");
        const fs::path response_path = temp_dir / ("kadoka_ai_response_" + std::to_string(stamp) + ".txt");

        {
            std::ofstream request(request_path);
            if (!request) throw std::runtime_error("failed to create external AI request file");
            request << core_state_protocol_json(input) << '\n';
        }

        // shell を介さず、実行ファイルと引数を配列で直接渡す（#27）
        const fs::path entry = resolve_entry_path(manifest_);
        std::string executable;
        std::vector<std::string> arguments;
        if (script_) {
            executable = manifest_.executable.empty() ? "python" : manifest_.executable;
            arguments.push_back(entry.string());
        } else if (!manifest_.executable.empty()) {
            executable = manifest_.executable;
            arguments.push_back(entry.string());
        } else {
            executable = entry.string();
        }
        arguments.push_back("--kadoka-input");
        arguments.push_back(request_path.string());
        arguments.push_back("--kadoka-output");
        arguments.push_back(response_path.string());

        const int exit_code = run_process_and_wait(executable, arguments);
        if (exit_code != 0) {
            fs::remove(request_path);
            fs::remove(response_path);
            throw std::runtime_error("external AI process failed with exit code " + std::to_string(exit_code));
        }

        std::ifstream response(response_path);
        if (!response) {
            fs::remove(request_path);
            throw std::runtime_error("external AI did not create response file");
        }

        AIInspection inspection;
        bool has_move = false;
        const Board& board = *input.board;
        std::string line;
        while (std::getline(response, line)) {
            std::istringstream parser(line);
            std::string kind;
            parser >> kind;
            if (kind == "move") {
                // 座標は盤面の範囲内の整数だけを受け付ける（欠落・非数値・範囲外は拒否）
                const Position move = read_legacy_position(parser, board, "move");
                // 手は判断結果の Move として持つ
                inspection.output.decision = decision_from_move(move);
                has_move = true;
            } else if (kind == "diag") {
                std::string pair;
                parser >> pair;
                const std::size_t equals = pair.find('=');
                if (equals != std::string::npos) {
                    const std::string key = pair.substr(0, equals);
                    const std::string value = pair.substr(equals + 1);
                    // 不正な標準 metric は、読み込み元の応答の違反として扱い、値を通さない
                    try {
                        apply_standard_ai_metric(inspection.output, key, value);
                    } catch (const std::logic_error&) {
                        throw std::runtime_error("legacy external AI response contains malformed metric: " + key);
                    }
                    // think では診断の配列を作らない（#148）
                    if (collect_inspection) inspection.diagnostics.push_back({key, value});
                }
            } else if (kind == "candidate") {
                AICandidate candidate;
                candidate.move = read_legacy_position(parser, board, "candidate");
                if (!(parser >> candidate.value >> candidate.policy)) {
                    throw std::runtime_error("legacy external AI response contains malformed candidate");
                }
                double q = 0.0;
                if (parser >> q) candidate.q = q;
                if (!validate_ai_candidate(candidate)) {
                    throw std::runtime_error("legacy external AI response contains invalid candidate score");
                }
                // think では候補の配列を作らない（#148）
                if (collect_inspection) inspection.candidates.push_back(candidate);
            }
        }

        fs::remove(request_path);
        fs::remove(response_path);
        if (!has_move) throw std::runtime_error("external AI response does not contain move");
        return inspection;
    }

    AIPackageManifest manifest_;
    bool script_{};
};

/*
{
  "責務": { "make_external_factory": "外部プロセス・スクリプトの factory を作る。実体は対局ごとに別のプロセスになる（#444）" },
  "処理": [
    "宣言は共有の読み取り専用として持つ",
    "create_match_instance ごとに新しい実体を作り、その実体が自分の子プロセスを持つ"
  ],
  "引数": {
    "manifest": "検証済みの宣言",
    "script": "true なら Python などのスクリプトとして起動する"
  },
  "戻り値": { "shared_ptr<const IAIEngineFactory>": "外部 AI の factory" },
  "補足": ["プロセスは実体が持つため、対局の間で状態が漏れない"]
}
*/
std::shared_ptr<const IAIEngineFactory> make_external_factory(
    AIPackageManifest manifest,
    bool script) {
    const auto shared_manifest = std::make_shared<const AIPackageManifest>(std::move(manifest));
    return std::make_shared<ClosureAIEngineFactory>(
        [shared_manifest, script](const MatchAIContext& context) -> std::unique_ptr<IAIEngine> {
            if (shared_manifest->transport == "legacy_oneshot") {
                return std::make_unique<LegacyOneshotExternalProcessAI>(*shared_manifest, script);
            }
            return std::make_unique<PersistentExternalProcessAI>(
                *shared_manifest, script, context.game_id, context.reusable_process);
        });
}

}  // namespace

std::unique_ptr<IAIEngine> LoadedAIPackage::create_match_instance(
    const MatchAIContext& context) const {
    if (!factory) throw std::logic_error("AI package has no factory: " + manifest.id);
    return factory->create_match_instance(context);
}

LoadedAIPackage load_ai_package(const AIPackageManifest& manifest) {
    LoadedAIPackage loaded;
    loaded.manifest = manifest;
    switch (manifest.interface_type) {
        case AIPackageInterface::Native:
            loaded.factory = make_native_factory(manifest);
            break;
        case AIPackageInterface::ExternalProcess:
            loaded.factory = make_external_factory(manifest, false);
            break;
        case AIPackageInterface::Python:
            loaded.factory = make_external_factory(manifest, true);
            break;
        case AIPackageInterface::DynamicLibrary:
        case AIPackageInterface::Network:
            throw std::runtime_error(
                "AI package interface is recognized but runtime loading is not implemented yet: " +
                package_interface_name(manifest.interface_type));
    }

    return loaded;
}

}  // namespace kadoka::othello
