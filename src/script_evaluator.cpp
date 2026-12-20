#include "kadoka_othello/script_evaluator.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_set>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/native_in_process_evaluator.hpp"
#include "kadoka_othello/process_launcher.hpp"

namespace kadoka::othello {
namespace {

std::string read_all(const std::string& path) {
    std::ifstream input(path);
    if (!input) throw std::runtime_error("failed to open script evaluator config: " + path);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "parse_config_json": "script evaluator 設定の JSON を共有の厳密 parser で読み、不正な書式は runtime_error にする" },
  "引数": { "text": "設定 JSON の全文" },
  "戻り値": { "JsonValue": "読んだ構文木" },
  "エラー": { "std::runtime_error": "JSON として不正な時（余分な文字・重複キーを含む）" }
}
*/
JsonValue parse_config_json(const std::string& text) {
    try {
        return parse_json_strict(text);
    } catch (const std::exception& error) {
        throw std::runtime_error(std::string("invalid script evaluator config JSON: ") + error.what());
    }
}

/*
{
  "責務": { "object_string": "設定 JSON のオブジェクトから文字列の項目を読む。項目が無ければ fallback、型が違えば例外にする（構文木の同じ階層だけを見る）" },
  "引数": {
    "object": "設定 JSON のルートオブジェクト",
    "key": "キー名",
    "fallback": "項目が無い時に返す値"
  },
  "戻り値": { "string": "読んだ文字列、または fallback" },
  "エラー": { "std::runtime_error": "ルートがオブジェクトでない時、または項目が文字列でない時" }
}
*/
std::string object_string(const JsonValue& object, const std::string& key, const std::string& fallback = {}) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::runtime_error("script evaluator config must be a JSON object");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) return fallback;
    if (value->kind != JsonValue::Kind::String) {
        throw std::runtime_error("script evaluator config field must be a string: " + key);
    }
    return value->string;
}

/*
{
  "責務": { "find_timeout_ms": "設定 JSON の timeout_ms を読み、正の制限時間として返す（#55）" },
  "処理": [
    "\"timeout_ms\" が無ければ fallback を返す",
    "値を数値の字句として整数に読み、0 以下・小数・範囲外は設定ミスとして例外にする"
  ],
  "引数": {
    "root": "設定 JSON のルートオブジェクト（parse_json_strict 済み）",
    "fallback": "timeout_ms が無い時に使う制限時間"
  },
  "戻り値": { "timeout": "正の制限時間" },
  "エラー": { "std::runtime_error": "timeout_ms が整数として読めない、または 0 以下の時" }
}
*/
std::chrono::milliseconds find_timeout_ms(
    const JsonValue& root,
    std::chrono::milliseconds fallback) {
    if (root.kind != JsonValue::Kind::Object) {
        throw std::runtime_error("script evaluator config must be a JSON object");
    }
    const JsonValue* value = root.find("timeout_ms");
    if (value == nullptr) return fallback;
    if (value->kind != JsonValue::Kind::Number) {
        throw std::runtime_error("script evaluator timeout_ms must be a positive integer");
    }

    // 字句を見て整数として読む。小数・指数・範囲外は設定ミスとして拒否する
    std::uint64_t parsed = 0;
    try {
        parsed = json_uint64(*value, "timeout_ms");
    } catch (const std::exception&) {
        throw std::runtime_error("script evaluator timeout_ms must be a positive integer");
    }
    if (parsed == 0) {
        throw std::runtime_error("script evaluator timeout_ms must be a positive integer");
    }
    if (parsed > static_cast<std::uint64_t>(std::numeric_limits<long long>::max())) {
        throw std::runtime_error("script evaluator timeout_ms must be a positive integer");
    }
    return std::chrono::milliseconds(static_cast<long long>(parsed));
}

/*
{
  "責務": { "ScopedTempFile": "Script Evaluator の入出力に使う一時ファイルを一意な名前で作り、破棄時に必ず削除する（#55）" },
  "フィールド": {
    "path_": "作成して所有している一時ファイルのパス"
  },
  "処理": [
    "乱数と呼び出しごとの連番を混ぜた名前を作り、排他的な作成（wbx）で既存ファイルを上書きせずに作る",
    "同名が既にあれば別の名前を最大100回まで試す",
    "破棄時に一時ファイルを削除する。削除に失敗しても例外は投げない"
  ],
  "副作用": "コンストラクタで一時ディレクトリに空のファイルを作り、デストラクタで削除する",
  "エラー": { "std::runtime_error": "一意な名前のファイルを作れなかった時" },
  "補足": [
    "成功・例外・timeout のどの経路でも、スコープを抜ければ削除される",
    "削除はファイルストリームより後に行うため、Windows でもハンドルが残っていても問題にならない（呼び出し側で先に close する）"
  ]
}
*/
class ScopedTempFile {
public:
    explicit ScopedTempFile(const std::string& kind);
    ~ScopedTempFile();

    ScopedTempFile(const ScopedTempFile&) = delete;
    ScopedTempFile& operator=(const ScopedTempFile&) = delete;

    /*
    {
      "責務": { "path": "所有している一時ファイルのパスを返す" },
      "戻り値": { "path": "作成済みの一時ファイルのパス" }
    }
    */
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_;
};

ScopedTempFile::ScopedTempFile(const std::string& kind) {
    namespace fs = std::filesystem;
    // 呼び出しごとに変わる連番を乱数へ混ぜ、同じ時刻でも別の名前になるようにする
    static std::atomic<std::uint64_t> counter{0};
    std::random_device device;
    std::mt19937_64 engine((static_cast<std::uint64_t>(device()) << 32) ^ device());

    const fs::path directory = fs::temp_directory_path();
    for (int attempt = 0; attempt < 100; ++attempt) {
        const std::uint64_t token =
            engine() ^ (counter.fetch_add(1) * 0x9E3779B97F4A7C15ULL);
        const fs::path candidate =
            directory / ("kadoka_script_eval_" + kind + "_" + std::to_string(token) + ".txt");

        // "wbx" は既存ファイルがあれば失敗する。成功した時だけ、この呼び出しの所有になる
        std::FILE* file = std::fopen(candidate.string().c_str(), "wbx");
        if (file != nullptr) {
            std::fclose(file);
            path_ = candidate;
            return;
        }
        // 同名以外の失敗（権限・容量など）は再試行しても直らないので打ち切る
        if (errno != EEXIST) break;
    }
    throw std::runtime_error("failed to create unique script evaluator temporary file");
}

ScopedTempFile::~ScopedTempFile() {
    if (path_.empty()) return;
    // 削除の失敗は評価結果に影響させない。元の例外を隠さないよう握りつぶす
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
}

ScriptEvaluatorRuntime parse_runtime(const std::string& value) {
    if (value == "python_process") return ScriptEvaluatorRuntime::PythonProcess;
    if (value == "native_process") return ScriptEvaluatorRuntime::NativeProcess;
    if (value == "native_in_process") return ScriptEvaluatorRuntime::NativeInProcess;
    if (value == "wasm") return ScriptEvaluatorRuntime::Wasm;
    throw std::runtime_error("unsupported script evaluator runtime: " + value);
}

/*
{
  "責務": { "parse_process_output": "評価器の出力を契約どおりの result 列へ読む（python_process / native_process 共通）" },
  "処理": [
    "空行を除く各行を record として読み、result・value・diag・end の順序を状態機械で検査する",
    "result の id は非負の10進整数だけを受け、value の数値は有限数だけを受ける",
    "未知の record、result の外の value・diag・end、end のない result、余分な token を拒否する",
    "読み終わった時に開いた result が残っていれば終端欠落として拒否する"
  ],
  "引数": {
    "source_name": "エラーメッセージに出す評価器の種別名",
    "input": "評価器が書いた出力の入力ストリーム"
  },
  "戻り値": { "results": "契約を満たした result の列（出力の順）" },
  "エラー": "契約違反があれば行番号を含めた std::runtime_error を投げる",
  "副作用": "input を最後まで読む"
}
*/
std::vector<ScriptEvaluatorResult> parse_process_output(
    const std::string& source_name,
    std::istream& input) {
    std::vector<ScriptEvaluatorResult> results;
    ScriptEvaluatorResult current;
    bool active = false;
    std::string line;
    std::size_t line_number = 0;

    // 契約違反を行番号つきの std::runtime_error として投げる
    const auto reject = [&](const std::string& reason) {
        throw std::runtime_error(
            source_name + " returned a malformed output at line " +
            std::to_string(line_number) + ": " + reason);
    };
    // 行の末尾に余分な token が残っていないことを確かめる
    const auto expect_line_end = [&](std::istringstream& parser) {
        std::string extra;
        if (parser >> extra) reject("unexpected token " + extra);
    };

    while (std::getline(input, line)) {
        ++line_number;
        std::istringstream parser(line);
        std::string kind;
        if (!(parser >> kind)) continue;  // 空行は record ではないので読み飛ばす

        if (kind == "result") {
            if (active) reject("result started before the previous result ended");
            std::string id_text;
            if (!(parser >> id_text)) reject("result has no id");
            // 負号や小数点を含む id を size_t へ丸めないよう、数字だけを受ける
            if (id_text.find_first_not_of("0123456789") != std::string::npos) {
                reject("result id is not a non-negative integer: " + id_text);
            }
            std::size_t id = 0;
            const char* const first = id_text.data();
            const char* const last = first + id_text.size();
            const auto parsed = std::from_chars(first, last, id);
            if (parsed.ec != std::errc{} || parsed.ptr != last) {
                reject("result id is out of range: " + id_text);
            }
            expect_line_end(parser);
            current = ScriptEvaluatorResult{};
            current.id = id;
            active = true;
        } else if (kind == "value") {
            if (!active) reject("value appears outside a result");
            ScriptEvaluatorValue value;
            if (!(parser >> value.key)) reject("value has no key");
            if (!(parser >> value.value)) reject("value " + value.key + " is not a number");
            // nan・inf・範囲外の値は有限数ではないので拒否する
            if (!std::isfinite(value.value)) reject("value " + value.key + " is not finite");
            expect_line_end(parser);
            current.values.push_back(std::move(value));
        } else if (kind == "diag") {
            if (!active) reject("diag appears outside a result");
            std::string pair;
            if (!(parser >> pair)) reject("diag has no key=value");
            const std::size_t equals = pair.find('=');
            if (equals == std::string::npos || equals == 0) {
                reject("diag is not key=value: " + pair);
            }
            expect_line_end(parser);
            current.diagnostics.push_back({pair.substr(0, equals), pair.substr(equals + 1)});
        } else if (kind == "end") {
            if (!active) reject("end appears outside a result");
            expect_line_end(parser);
            results.push_back(std::move(current));
            current = ScriptEvaluatorResult{};
            active = false;
        } else {
            reject("unknown record " + kind);
        }
    }
    if (active) {
        throw std::runtime_error(
            source_name + " returned an unterminated result (missing end)");
    }
    return results;
}

}  // namespace

double ScriptEvaluatorResult::value_or(
    const std::string& key,
    double fallback) const noexcept {
    for (const auto& item : values) {
        if (item.key == key) return item.value;
    }
    return fallback;
}

const char* script_evaluator_runtime_name(
    ScriptEvaluatorRuntime runtime) noexcept {
    switch (runtime) {
        case ScriptEvaluatorRuntime::PythonProcess: return "python_process";
        case ScriptEvaluatorRuntime::NativeProcess: return "native_process";
        case ScriptEvaluatorRuntime::NativeInProcess: return "native_in_process";
        case ScriptEvaluatorRuntime::Wasm: return "wasm";
    }
    return "unknown";
}

ScriptEvaluator::ScriptEvaluator(ScriptEvaluatorConfig config)
    : config_(std::move(config)) {
    if (config_.entry_path.empty()) {
        throw std::invalid_argument("script evaluator requires entry_path");
    }
    if (config_.runtime == ScriptEvaluatorRuntime::Wasm) {
        throw std::runtime_error("WASM evaluator runtime is reserved but not implemented yet");
    }
    if (config_.runtime == ScriptEvaluatorRuntime::NativeInProcess) {
        native_in_process_ = std::make_shared<NativeInProcessEvaluator>(
            config_.entry_path,
            config_.symbol);
    }
}

const ScriptEvaluatorConfig& ScriptEvaluator::config() const noexcept {
    return config_;
}

ScriptEvaluator::ProcessCommand ScriptEvaluator::build_process_command(
    const std::string& input_path,
    const std::string& output_path) const {
    namespace fs = std::filesystem;
    const fs::path entry = fs::absolute(config_.entry_path);

    // shell の文字列を作らず、実行ファイルと引数を別々に持つ
    ProcessCommand command;
    switch (config_.runtime) {
        case ScriptEvaluatorRuntime::PythonProcess:
            command.executable = config_.executable;
            command.arguments.push_back(entry.string());
            break;
        case ScriptEvaluatorRuntime::NativeProcess:
            command.executable = entry.string();
            break;
        case ScriptEvaluatorRuntime::NativeInProcess:
            throw std::logic_error("native_in_process evaluator does not build a process command");
        case ScriptEvaluatorRuntime::Wasm:
            throw std::runtime_error("WASM evaluator runtime is reserved but not implemented yet");
    }

    command.arguments.push_back("--kadoka-eval-input");
    command.arguments.push_back(input_path);
    command.arguments.push_back("--kadoka-eval-output");
    command.arguments.push_back(output_path);
    return command;
}

std::vector<ScriptEvaluatorResult> ScriptEvaluator::evaluate_batch(
    const std::vector<ScriptEvaluatorCase>& cases) const {
    if (cases.empty()) return {};

    if (config_.runtime == ScriptEvaluatorRuntime::NativeInProcess) {
        if (!native_in_process_) {
            throw std::logic_error("native in-process evaluator was not initialized");
        }
        return native_in_process_->evaluate_batch(cases);
    }

    // 入出力の一時ファイルは RAII で所有し、成功・失敗・timeout のどの経路でも削除される
    const ScopedTempFile input_file("in");
    const ScopedTempFile output_file("out");

    {
        std::ofstream output(input_file.path());
        if (!output) throw std::runtime_error("failed to create script evaluator input");
        output << "KADOKA_SCRIPT_EVALUATOR 1\n";
        for (const auto& item : cases) {
            output << "case " << item.id << '\n';
            for (const auto& feature : item.features) {
                output << "feature " << feature.key << ' ' << feature.value << '\n';
            }
            output << "end\n";
        }
    }

    const ProcessCommand command = build_process_command(
        input_file.path().string(),
        output_file.path().string());
    // 制限時間を超えた評価器は強制終了・回収されてから ProcessTimeoutError になる
    const int exit_code = run_process_and_wait_with_timeout(
        command.executable,
        command.arguments,
        config_.timeout);
    if (exit_code != 0) {
        throw std::runtime_error(
            std::string("script evaluator process failed runtime=") +
            script_evaluator_runtime_name(config_.runtime) +
            " exit_code=" + std::to_string(exit_code));
    }

    std::ifstream input(output_file.path());
    if (!input) {
        throw std::runtime_error("script evaluator did not create output");
    }

    // 出力の形式違い（未知の record・end のない result など）は parse_process_output が拒否する
    std::vector<ScriptEvaluatorResult> results = parse_process_output(
        script_evaluator_runtime_name(config_.runtime),
        input);

    // Windows does not allow deleting a file while this stream still owns an
    // open handle. Close the stream here; the temporary files are removed by
    // ScopedTempFile when this function returns.
    input.close();

    validate_script_evaluator_results(
        script_evaluator_runtime_name(config_.runtime),
        cases,
        results);
    return results;
}

/*
{
  "責務": { "validate_script_evaluator_results": "評価器の結果が契約どおりか検査する（process と native in-process で共通）" },
  "処理": ["結果の数と id 集合が候補と一致するか確かめる", "結果の id が重複していないか確かめる", "各 value が有限数か確かめる", "同じ result 内で value key が重複していないか確かめる"],
  "引数": {
    "source_name": "エラーメッセージに出す評価器の種別名",
    "cases": "評価に渡した候補",
    "results": "評価器が返した結果"
  },
  "エラー": "契約違反があれば std::runtime_error を投げる",
  "副作用": "なし"
}
*/
void validate_script_evaluator_results(
    const std::string& source_name,
    const std::vector<ScriptEvaluatorCase>& cases,
    const std::vector<ScriptEvaluatorResult>& results) {
    if (results.size() != cases.size()) {
        throw std::runtime_error(source_name + " returned unexpected result count");
    }

    // 同じ id の result が2つあると候補の応答が欠けるので、重複を先に拒否する
    std::unordered_set<std::size_t> seen_ids;
    seen_ids.reserve(results.size());
    for (const auto& result : results) {
        if (!seen_ids.insert(result.id).second) {
            throw std::runtime_error(
                source_name + " returned a duplicate result id " + std::to_string(result.id));
        }
    }

    // 候補 id と結果 id の集合が一致することを確かめる（順序は問わない）
    std::vector<std::size_t> expected;
    std::vector<std::size_t> actual;
    expected.reserve(cases.size());
    actual.reserve(results.size());
    for (const auto& item : cases) expected.push_back(item.id);
    for (const auto& item : results) actual.push_back(item.id);
    std::sort(expected.begin(), expected.end());
    std::sort(actual.begin(), actual.end());
    if (expected != actual) {
        throw std::runtime_error(source_name + " returned mismatched result ids");
    }

    for (const auto& result : results) {
        std::unordered_set<std::string> keys;
        keys.reserve(result.values.size());
        for (const auto& item : result.values) {
            if (!std::isfinite(item.value)) {
                throw std::runtime_error(
                    source_name + " returned a non-finite value for key " + item.key);
            }
            if (!keys.insert(item.key).second) {
                throw std::runtime_error(
                    source_name + " returned a duplicate value key " + item.key);
            }
        }
    }
}

ScriptEvaluatorConfig load_script_evaluator_config(
    const std::string& path,
    const std::string& default_entry_path) {
    ScriptEvaluatorConfig config;
    config.entry_path = default_entry_path;
    if (path.empty()) return config;

    const std::string text = read_all(path);
    const JsonValue root = parse_config_json(text);
    config.runtime = parse_runtime(object_string(root, "runtime", "python_process"));
    config.executable = object_string(root, "executable", config.executable);
    config.symbol = object_string(root, "symbol", config.symbol);
    config.timeout = find_timeout_ms(root, config.timeout);

    std::string entry;
    if (config.runtime == ScriptEvaluatorRuntime::PythonProcess) {
        entry = object_string(root, "script", config.entry_path);
    } else if (config.runtime == ScriptEvaluatorRuntime::NativeProcess) {
        entry = object_string(root, "program", config.entry_path);
    } else if (config.runtime == ScriptEvaluatorRuntime::NativeInProcess) {
        entry = object_string(root, "library", config.entry_path);
    } else {
        entry = object_string(root, "module", config.entry_path);
    }
    config.entry_path = entry;

    if (!config.entry_path.empty() && std::filesystem::path(config.entry_path).is_relative()) {
        config.entry_path = (std::filesystem::absolute(std::filesystem::path(path)).parent_path() /
                             config.entry_path).string();
    }
    return config;
}

ScriptEvaluator load_script_evaluator_asset(
    const ModelRootDescriptor& model,
    const std::string& asset_id) {
    for (const auto& asset : model.assets) {
        if (asset.id != asset_id) continue;
        if (asset.type != "kadoka.script_evaluator.v1") {
            throw std::runtime_error(
                "model asset is not kadoka.script_evaluator.v1: " + asset_id);
        }

        const std::string config_path = find_model_asset_path(model, asset_id);
        if (config_path.empty()) {
            throw std::runtime_error("script evaluator asset path is empty: " + asset_id);
        }
        return ScriptEvaluator(load_script_evaluator_config(config_path));
    }
    throw std::runtime_error("script evaluator asset not found: " + asset_id);
}

}  // namespace kadoka::othello
