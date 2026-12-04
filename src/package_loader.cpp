#include "kadoka_othello/package_loader.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/evaluator_ai.hpp"
#include "kadoka_othello/external_ai_session.hpp"
#include "kadoka_othello/obake_kadoka.hpp"
#include "kadoka_othello/obake_maru.hpp"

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

std::unique_ptr<IAIEngine> make_native_engine(
    const AIPackageManifest& manifest,
    std::uint64_t seed) {
    if (manifest.id == "kadoka.random") {
        return std::make_unique<RandomAI>(seed);
    }
    if (manifest.id == "kadoka.obake_kadoka") {
        const ObakeKadokaConfig config = load_obake_kadoka_model(resolve_model_path(manifest));
        return std::make_unique<ObakeKadokaAI>(seed, config);
    }
    if (manifest.id == "kadoka.obake_maru") {
        const ObakeMaruConfig config = load_obake_maru_model(resolve_model_path(manifest));
        return std::make_unique<ObakeMaruAI>(seed, config);
    }

    const std::string model_path = resolve_model_path(manifest);
    if (!model_path.empty()) {
        const ModelRootDescriptor model = load_model_root_descriptor(model_path);
        if (model.engine == "kadoka.evaluator_ai.v1") {
            return std::make_unique<EvaluatorAI>(manifest.id, model);
        }
    }

    throw std::invalid_argument("unknown built-in native AI: " + manifest.id);
}

std::string quote_arg(const std::string& value) {
    std::string result = "\"";
    for (char ch : value) {
        if (ch == '"') result += '\\';
        result += ch;
    }
    result += '"';
    return result;
}

class PersistentExternalProcessAI final : public IAIEngine {
public:
    PersistentExternalProcessAI(AIPackageManifest manifest, bool script)
        : manifest_(std::move(manifest)),
          session_(make_session_config(manifest_, script)),
          game_id_(make_game_id()) {}

    std::string id() const override { return manifest_.id; }

    AIOutput think(const AIInput& input) override {
        try {
            ensure_game_started();
            return session_.think(input);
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
        bool script) {
        const std::filesystem::path entry = resolve_entry_path(manifest);
        ExternalAISessionConfig config;
        config.response_timeout = std::chrono::milliseconds(manifest.timeout_ms);
        // package の protocol_version 2 以上は lifecycle と DecisionResult v2 を使う。従来の package は V1 のまま
        config.protocol = manifest.protocol_version >= 2
            ? ExternalAIProtocolVersion::V2
            : ExternalAIProtocolVersion::V1;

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
    bool game_started_{false};
};

// Compatibility transport for old external packages. New packages use
// transport=persistent and never create request/response files per move.
class LegacyOneshotExternalProcessAI final : public IAIEngine {
public:
    LegacyOneshotExternalProcessAI(AIPackageManifest manifest, bool script)
        : manifest_(std::move(manifest)), script_(script) {}

    std::string id() const override { return manifest_.id; }

    AIOutput think(const AIInput& input) override {
        return inspect(input).output;
    }

    AIInspection inspect(const AIInput& input) override {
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

        const fs::path entry = resolve_entry_path(manifest_);
        std::string command;
        if (script_) {
            const std::string executable = manifest_.executable.empty() ? "python" : manifest_.executable;
            command = quote_arg(executable) + " " + quote_arg(entry.string());
        } else if (!manifest_.executable.empty()) {
            command = quote_arg(manifest_.executable) + " " + quote_arg(entry.string());
        } else {
            command = quote_arg(entry.string());
        }
        command += " --kadoka-input " + quote_arg(request_path.string());
        command += " --kadoka-output " + quote_arg(response_path.string());

        const int exit_code = std::system(command.c_str());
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
        std::string line;
        while (std::getline(response, line)) {
            std::istringstream parser(line);
            std::string kind;
            parser >> kind;
            if (kind == "move") {
                Position move{};
                parser >> move.row >> move.col;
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
                    inspection.diagnostics.push_back({key, value});
                    apply_standard_ai_metric(inspection.output, key, value);
                }
            } else if (kind == "candidate") {
                AICandidate candidate;
                parser >> candidate.move.row >> candidate.move.col >> candidate.value >> candidate.policy;
                double q = 0.0;
                if (parser >> q) candidate.q = q;
                if (!validate_ai_candidate(candidate)) {
                    throw std::runtime_error("legacy external AI response contains invalid candidate score");
                }
                inspection.candidates.push_back(candidate);
            }
        }

        fs::remove(request_path);
        fs::remove(response_path);
        if (!has_move) throw std::runtime_error("external AI response does not contain move");
        return inspection;
    }

private:
    AIPackageManifest manifest_;
    bool script_{};
};

std::unique_ptr<IAIEngine> make_external_engine(
    const AIPackageManifest& manifest,
    bool script) {
    if (manifest.transport == "legacy_oneshot") {
        return std::make_unique<LegacyOneshotExternalProcessAI>(manifest, script);
    }
    return std::make_unique<PersistentExternalProcessAI>(manifest, script);
}

}  // namespace

LoadedAIPackage load_ai_package(
    const AIPackageManifest& manifest,
    std::uint64_t seed) {
    LoadedAIPackage loaded;
    loaded.manifest = manifest;
    switch (manifest.interface_type) {
        case AIPackageInterface::Native:
            loaded.engine = make_native_engine(manifest, seed);
            break;
        case AIPackageInterface::ExternalProcess:
            loaded.engine = make_external_engine(manifest, false);
            break;
        case AIPackageInterface::Python:
            loaded.engine = make_external_engine(manifest, true);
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
