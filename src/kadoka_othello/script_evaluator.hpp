#pragma once

#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/model_descriptor.hpp"

namespace kadoka::othello {

class NativeInProcessEvaluator;

struct ScriptEvaluatorFeature {
    std::string key;
    double value{};
};

struct ScriptEvaluatorCase {
    std::size_t id{};
    std::vector<ScriptEvaluatorFeature> features;
};

struct ScriptEvaluatorValue {
    std::string key;
    double value{};
};

struct ScriptEvaluatorResult {
    std::size_t id{};
    std::vector<ScriptEvaluatorValue> values;
    std::vector<std::pair<std::string, std::string>> diagnostics;

    [[nodiscard]] double value_or(
        const std::string& key,
        double fallback = 0.0) const noexcept;
};

enum class ScriptEvaluatorRuntime {
    PythonProcess,
    NativeProcess,
    NativeInProcess,
    Wasm,
};

/*
{
  "責務": { "ScriptEvaluatorConfig": "評価器の runtime・配置・起動方法と、子プロセスの制限時間を保持する設定（#55）" },
  "フィールド": {
    "runtime": "評価器の実行方式",
    "entry_path": "評価器のスクリプトまたは実行ファイル、ライブラリのパス",
    "executable": "python_process で使うインタプリタのパス",
    "symbol": "native_in_process で呼ぶ評価器のエントリ関数名",
    "timeout": "python_process / native_process の1バッチに許す最大時間。超えた子は強制終了される。native_in_process では使わない"
  },
  "補足": ["設定 JSON の timeout_ms（ミリ秒、正の整数）で変更する。省略時は5分"]
}
*/
struct ScriptEvaluatorConfig {
    ScriptEvaluatorRuntime runtime{ScriptEvaluatorRuntime::PythonProcess};
    std::string entry_path;
    std::string executable{"python"};
    std::string symbol{"kadoka_script_evaluator_v1"};
    std::chrono::milliseconds timeout{std::chrono::minutes(5)};
};

class ScriptEvaluator {
public:
    explicit ScriptEvaluator(ScriptEvaluatorConfig config);

    [[nodiscard]] const ScriptEvaluatorConfig& config() const noexcept;

    [[nodiscard]] std::vector<ScriptEvaluatorResult> evaluate_batch(
        const std::vector<ScriptEvaluatorCase>& cases) const;

private:
    /*
    {
      "責務": { "ProcessCommand": "評価器プロセスを起動するための実行ファイルと引数の組（#27）" },
      "フィールド": {
        "executable": "起動する実行ファイルのパス",
        "arguments": "実行ファイルへ渡す引数の配列。shell を経由せず1要素ずつ渡す"
      }
    }
    */
    struct ProcessCommand {
        std::string executable;
        std::vector<std::string> arguments;
    };

    /*
    {
      "責務": { "build_process_command": "評価器プロセスの実行ファイルと引数の配列を作る。shell の文字列は作らない（#27）" },
      "処理": ["runtime に応じて実行ファイルと先頭の引数を決め、入出力パスの引数を追加する"],
      "引数": {
        "input_path": "評価入力ファイルのパス",
        "output_path": "評価結果ファイルのパス"
      },
      "戻り値": { "command": "executable と arguments の組。run_process_and_wait へそのまま渡せる" },
      "エラー": {
        "std::logic_error": "native_in_process は子プロセスを作らないため",
        "std::runtime_error": "WASM 等の未実装の runtime の時"
      }
    }
    */
    [[nodiscard]] ProcessCommand build_process_command(
        const std::string& input_path,
        const std::string& output_path) const;

    ScriptEvaluatorConfig config_;
    std::shared_ptr<NativeInProcessEvaluator> native_in_process_;
};

[[nodiscard]] ScriptEvaluatorConfig load_script_evaluator_config(
    const std::string& path,
    const std::string& default_entry_path = {});

[[nodiscard]] ScriptEvaluator load_script_evaluator_asset(
    const ModelRootDescriptor& model,
    const std::string& asset_id);

[[nodiscard]] const char* script_evaluator_runtime_name(
    ScriptEvaluatorRuntime runtime) noexcept;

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
    const std::vector<ScriptEvaluatorResult>& results);

}  // namespace kadoka::othello
