# Script Evaluator Runtime

`kadoka.script_evaluator.v1` はprogramming languageではなくevaluator contractを定義する。

inputはnumeric featureを持つcase batch。

outputは同じIDのresult batchで、named numeric value + optional diagnosticsを返す。

## Runtime type

### python_process

実装済み。

```json
{
  "format": "kadoka.script_evaluator.v1",
  "runtime": "python_process",
  "executable": "python",
  "script": "evaluator.py"
}
```

```text
--kadoka-eval-input <path>
--kadoka-eval-output <path>
```

### native_process

実装済み。

```json
{
  "format": "kadoka.script_evaluator.v1",
  "runtime": "native_process",
  "program": "evaluator.exe"
}
```

Pythonと同じbatch file protocol。

interpreter overheadは減るがprocess startup/temp-file I/Oは残る。

reference: `samples/script_evaluator/native_evaluator.cpp`

### native_in_process

実装済み。

```json
{
  "format": "kadoka.script_evaluator.v1",
  "runtime": "native_in_process",
  "library": "my_evaluator.dll",
  "symbol": "kadoka_script_evaluator_v1"
}
```

moduleを `ScriptEvaluator` construction時に1回loadし、batchごとにexport functionを直接callする。

child process/temp fileなし。

stable C ABI:

```text
src/kadoka_othello/script_evaluator_abi.h
```

```text
cases[]
  -> native module
  -> begin_result(id)
  -> value(key, number)
  -> diagnostic(key, text)
  -> end_result()
```

C++ STL containerをmodule ABI越しに渡さない。

reference: `samples/script_evaluator/in_process_evaluator.cpp`

CMake generated config:

```text
build/generated/<configuration>/in_process_evaluator.json
```

### wasm

enum/config parserでは予約済み。実行は未実装。

`runtime: "wasm"` は他runtimeへsilent fallbackせず明示failure。

Issue #9で実装予定。

## Evaluator-backed AI

`kadoka.evaluator_ai.v1` がScript Evaluator assetを通常AI package pathへ接続する。

Runtime engineでありCreator-only helperではない。

C++ Runtimeがcanonical stateからlegal movesを生成し、各candidateを1 evaluator caseへする。

現在feature:

```text
row
col
row_normalized
col_normalized
is_corner
is_edge
center_distance
legal_move_count
```

全candidateを1 batchで送る。

evaluatorは `score` を返し、optional `policy` / `confidence` は `AIInspection` へ出せる。
`score` は候補ごとにちょうど1つ必要。値は有限数で、同じ result 内の value key は重複させない（違反は拒否、#52）。

highest scoreをmove proposalにするが、最終legality/state transitionはGame Coreが検証する。

generated sample package:

```text
build/generated/<configuration>/evaluator_ai_manifest.json
build/generated/<configuration>/evaluator_ai_model.json
build/generated/<configuration>/in_process_evaluator.json
```

CTestはHeadlessとAI Creator analyzeの両方からこのpackageをloadする。

## Process batch protocol

`python_process` / `native_process`:

Input:

```text
KADOKA_SCRIPT_EVALUATOR 1
case 0
feature memory_bonus 2.0
feature recall_delay 0.4
end
```

Output:

```text
result 0
value score 1.6
value confidence 1.0
diag runtime=native_process
end
```

1 candidate / 1 processにせず1 batch単位で実行する。

出力の検証（#26）:

- 空行は無視する。それ以外の行は `result` / `value` / `diag` / `end` のいずれかで、未知の record は拒否する。
- 順序は `result`（`value` と `diag` を0個以上）→ `end` の繰り返し。`result` の外の `value` / `diag` / `end`、`end` のない `result`、読み終わり時点で閉じていない `result` は拒否する。
- `result` の id は非負の10進整数だけを受ける。負号・小数・範囲外は拒否する。
- `value` は key と有限な数（nan・inf・範囲外は拒否）を1行に1つだけ持つ。余分な token は拒否する。
- `diag` は `key=value` の1 token を持つ。`=` が無い行は拒否する。
- 結果の id は候補 id の集合と一致し、重複させない（重複・欠落・未知 id は拒否）。
- 上記は `python_process` / `native_process` で共通の `parse_process_output` と `validate_script_evaluator_results` が行い、テストは `script_evaluator_lifecycle_tests` の `test_process_output_contract_is_strict` で両 runtime を確かめる。

`native_in_process` もlogical `ScriptEvaluatorCase/Result` contractは同じ。ID契約（集合一致・重複拒否）は `validate_script_evaluator_results` を共有する。

### 外部プロセスの起動（#27）

`python_process` / `native_process` の子プロセスは、shell を経由せず「実行ファイル」と「引数の配列」を別々に渡して起動します。
`std::system()` へ渡す文字列を組み立てることはしません。

- POSIX は `fork` の後に `execvp` で起動し、`waitpid` で終了を待ちます。
- Windows は引数ごとに引用して `CreateProcessA` へ渡し、`cmd.exe` を経由しません。
- 起動できなかった時（実行ファイルが無い等）は終了コード 127 として扱い、評価は失敗になります。
- 実装は `kadoka::othello::run_process_and_wait`（`src/kadoka_othello/process_launcher.cpp`）に集約し、Script Evaluator と旧 one-shot 外部 AI（`package_loader.cpp`）で共有します。
- 空白・引用符・バックスラッシュ・`$()`・`&` を含む path や引数は、1つの引数として届きます。
- 既存テスト `hot_path_benchmark_tests` の CLI 起動も同じ `run_process_and_wait` を使い、`std::system()` を使いません（#27）。
- 未対応: `src/kadoka_othello/external_engine_adapter.cpp` は `command` を shell 文字列として `> 出力ファイル` の付きで `std::system()` へ渡しています。`command` は引数を含む文字列の契約のため、引数配列へ変える際は spec の契約変更と出力のリダイレクト対応が必要です（#27 の確認箇所の外。別作業）。

### 制限時間と一時ファイル（#55）

`python_process` / `native_process` の1バッチには制限時間があります。

- 設定 JSON の `timeout_ms`（ミリ秒、正の整数）で指定します。省略時は5分です。0 以下や整数でない値は設定エラーになります。
- 制限時間を超えた子プロセスは `SIGKILL`（Windows は `TerminateProcess`）で強制終了し、回収してから `ProcessTimeoutError` を投げます。評価が hang しても、Headless・Creator・relabel・Dataset 生成の worker は有限時間で失敗します。
- 強制終了は直接の子プロセスだけが対象です。評価器が作った孫プロセスは残る可能性があります。
- 実装は `kadoka::othello::run_process_and_wait_with_timeout`（`src/kadoka_othello/process_launcher.cpp`）です。制限なしの `run_process_and_wait` は制限時間 0 で同じ関数を呼びます。

入出力の一時ファイルは次の規則で作ります。

- 名前は乱数と呼び出しごとの連番を混ぜて作ります。同じ時刻でも同じ名前にはなりません。
- 排他的な作成（`wbx`）で作るため、既存ファイルを上書きしません。同名があれば別の名前を最大100回まで試します。
- 所有は RAII の `ScopedTempFile` が持ち、成功・エラー・timeout のどの経路でもスコープを抜ける時に削除します。
- 一時ディレクトリは `std::filesystem::temp_directory_path()` に従います（POSIX では `TMPDIR`）。
- 回帰テスト: `kadoka_script_evaluator_lifecycle_tests` の `test_concurrent_evaluations_do_not_share_temp_files` が、8 thread で各5回の同時評価を行い、各呼び出しが自分の入力値を結果として受け取ることと、後の一時ディレクトリが空であることを確かめます。

## Benchmark

```text
kadoka_script_evaluator_probe <evaluator.json> --repeat 1000 memory_bonus=2 recall_penalty=0.4
```

比較:

```text
kadoka_script_evaluator_benchmark \
  <repeat> \
  <python-config> \
  <native-process-config> \
  <native-in-process-config>
```

Linux CIは同一inputでbenchmark値をlogへ出す。

hosted runner noiseがあるためtiming thresholdでcorrectness failureにはしない。

記録済みの参考値（Issue #8 完了時、Linux CI / Ubuntu 24.04 / Release / 1 case / repeat=20）:

| runtime | average_us |
| --- | --- |
| `python_process` | 25457.7 |
| `native_process` | 1910.7 |
| `native_in_process` | 0.53055 |

この値はCI上の小さいreference evaluatorでの測定であり、絶対性能ではない。process起動とtemp-file I/Oのオーダー差を確認するための値として扱う。

## Runtime / Creator

model-required Script EvaluationはRuntime。

Creatorはinspect/benchmark/tuneできるが、RuntimeからCreator Supportへ依存しない。

## Trust boundary

`native_in_process` はgame processへnative executable codeをloadする。

native pluginと同じtrust levelで扱い、untrusted packageから暗黙loadしない。

## Performance

```text
native_in_process
  -> no process startup / no temp file

native_process
  -> native executable / process isolation

python_process
  -> authoringしやすい / process + interpreter overhead

wasm
  -> 将来のportable/sandbox-oriented path
```
