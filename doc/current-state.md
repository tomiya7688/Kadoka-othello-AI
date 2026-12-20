# 現在実装

この文書は現在の実装状態を短く確認するための索引。sourceや詳細仕様の代替ではない。

## 実装済み

### Othello Core / Runtime

- 6x6 / 8x8 / 10x10を同じ可変盤面実装で扱う。
- rules、合法手生成、game state、pass、終局判定、Headless実行。
- CLI の数値引数は `src/kadoka_othello/cli_number.hpp` の厳密 parser で受理する。全文字の10進数字、範囲、overflow、有限の実数だけを通し、`abc`・`12junk`・負の符号なし値・NaN/Inf・予算としての0は引数名つきで拒否する（#53）。
- canonical Core API `kadoka.core_state.v1` は board + side-to-move + time のみ。
- native hot pathは同じ意味論のzero-copy `CoreStateView` を使う。legal move listはCore/AI入力fieldではない。
- `Game` は `MoveAccepted` / `InvalidMove` / `Pass` / `Terminal` eventを発行する。
- 違法手ではboard / side / plyを変更しない。
- AI package manifest loading。
- RuntimeとCreator Supportは別CMake target。
- `KADOKA_BUILD_AI_CREATOR=OFF` でCreator非依存のRuntime-only build/testが可能。
- HeadlessはRuntimeのみをlinkする。
- AI outputはproposalであり、`Game` / rulesがcanonical state transitionを所有する。

### Game Record v1

- `kadoka.board_state` v1 JSONL。
- `kadoka.game_aux` v1 JSONL。
- ULID `game_id`、`ply`、`event_index`。
- initial / accepted move / pass / illegal / invalid notification / terminalを記録可能。
- BoardStateとGameAuxは `game_id + ply` でjoin可能。
- writer、single-game reader、multi-game readerを実装。
- Headlessから2ストリームを出力可能。
- 6x6 / 8x8 / 10x10、pass、illegal、terminal、unknown optional fieldをCTestで検証。

### Model / Package

- `manifest.json` がAI packageを記述する。
- `model.json` はroot model descriptorで、複数assetを参照可能。
- assetはevaluator、behavior、network/search/opening data等を表現可能。
- `ModelRootDescriptor` / `ModelAssetDescriptor` がassetを解決する。

### Script Evaluator

- `kadoka.script_evaluator.v1` はRuntime機能。
- `python_process` 実装済み。
- `native_process` 実装済み。
- `native_in_process` はstable C ABIのDLL/SO pathとして実装済み。
- native in-processのoutputはhost-owned callbackで返し、C++ containerをmodule ABI越しに渡さない。
- 全runtimeでbatch inputを使用する。
- `wasm` は予約済みだが未実装。
- CMakeでnative in-process sample moduleとrunnable configを生成する。
- CTestにnative in-process smokeがある。
- evaluator probeはrepeat実行に対応する。
- `python_process` / `native_process` / `native_in_process` の同一入力比較benchmarkは実装済み。CTest `kadoka_script_evaluator_runtime_benchmark` と Linux CI の `Script Evaluator runtime benchmark` step で毎回実行し、値をlogへ出す（閾値では判定しない）。Issue #8 の完了時に Linux CI の実測値を記録済み（[設計](script-evaluator-runtime.md#benchmark)）。

### Character AI

#### Obake Kadoka

- Coreからlegal movesを受け取らず、空きマスを自分で評価する。
- 通常のオセロ戦略ではなくKadoka固有のlocal board featureを使う。
- weighted randomnessを使う。
- 推定されたrejectを含む短期attempt memoryを持つ。
- evaluator / behavior parameterはmodel assetで調整可能。

#### Obake Maru

- Coreからlegal movesを受け取らず、空きマスを自分で評価する。
- Kadokaより弱いlocal-interest evaluator + 高randomness。
- 直前のrejectだけ覚える。

### AI League

- 設定・asset内容をfingerprintしたparticipant ID。
- online Glicko + rating deviation。
- persistent `kadoka.league_registry.v1` JSONL。
- participant role: standard / champion / candidate / hall_of_fame。
- optional checkpoint ID。
- round-robin / random / rating-band / Candidate-vs-Champion / Candidate-vs-Hall-of-Fame scheduler。
- scheduled pairは色交換対局を実行。
- Registry-run後にrating/RDを永続化。
- League game logはULID `game_id` とdeterministic `reproducibility_key` を分離。
- Game Record v1のBoardState/GameAuxとLeague logで同じgame_idを使用可能。
- optional Runtime metrics: think time / nodes / simulations / depth / search_effort。
- legacy League position streamはcompatibilityとして維持し、新Dataset経路はGame Record + Dataset Poolを優先。

### Dataset Pool / Recipe

- `kadoka.dataset_entry.v1` Dataset Registry JSONL。
- provenance: source type / board size / generator/opponent model version / parent / search config / relabel history / created_at / license / game IDs。
- 6x6 / 8x8 / 10x10を明示区別。
- `training` / `validation` / `benchmark` / `league_evaluation` usage分離。
- `derive_dataset()` でparent game subsetからvirtual derived Datasetを作成可能。
- parent存在 / board size / game subset / cycleをRegistry validation。
- `kadoka.dataset_recipe.v1` でmodelごとのDataset比率を設定可能。
- Recipe resolve時に複数Dataset間の同一 `game_id` を重複排除。
- `training_recipe` を `kadoka.ai_metadata.v1` へ埋め込み可能。
- `kadoka_dataset_tool` でvalidate / plan / attach-recipe。
- Dataset PoolはCreator Support側にありRuntime-only buildへ依存しない。

### Confidence / Uncertainty

- `kadoka.confidence_sample.v1` でgame_id / ply / board_size + extensible raw factor mapを保存可能。
- `IConfidenceCalculator` によりconfidence計算式を差し替え可能。
- `BaselineConfidenceCalculator` はreference implementationとして実装。
- 標準factor: rating/RD、depth/nodes/simulations/time、candidate gap、policy entropy、multi-AI disagreement、Monte Carlo variance、mobility/frontier/corner/parity/stable-disc系、exact endgame agreement等。
- policy entropy / move disagreement / value stddev / sample variance helper。
- 6x6 / 8x8 / 10x10別 `ConfidenceBoardParameters`。
- low-confidence / disagreement / close-candidate / exact candidateを優先するreanalysis sampler。
- high-confidence sampleもseed付きrandom audit可能。
- confidence toolingはCreator/Dataset側で、Runtime hot pathへ依存しない。

### Multi-engine Relabeling

- `kadoka.relabel_record.v2`（v1 は読み込みのみ）でbefore/after label、engine別結果、disagreement、exact結果、provenanceを保存。
- `build_teacher_label()` で relabel 記録から教師品質（T0/T2/T3/T4。T1 は未割り当て）・regret・policy目標・rankを派生し、`upgrade_teacher_label()` で版・親ID・履歴を付けて昇格する（`kadoka.teacher_label.v1`、詳細は `doc/teacher-label.md`）。
- Game Record `BoardState` + Confidence Sampleを `game_id + ply` で入力可能。
- 複数AI packageを同一局面へfresh loadして再評価。
- engineごとにmodel ID/version、rating/RD、search config、seed、selected move legality、metrics、candidate value/policy/Q、diagnosticsを保持。
- candidate保存mode: AllLegal / strict TopK。
- multi-AI move disagreement / selected-value stddev / distinct move countを保存。
- Othello派生解析: mobility、potential mobility、frontier、corner availability、corner-anchored stable-edge estimate、parity。
- Creator-side budget付きexact endgame solver: pass + alpha-beta + final disc difference + per-move exact value。
- max positions / engine calls / exact nodes / elapsed time budget。
- exact完了時だけexact derived label。それ以外は合法結果を返した高rating/低RD engineをreferenceとしてafter labelへ採用し、他engine結果は削除しない。
- `make_relabelled_dataset_entry()` でDataset Poolのparent/relabel_history/artifact provenanceへ接続。
- `kadoka_relabel_tool` でBoardState/GameAux/Confidence JSONLからbatch再評価可能。
- 6x6 / 8x8 / 10x10共通I/F、size別exact threshold。

### AI Creator / Tooling

- analyze / batch analyze / compare / benchmark。
- package import、data/model conversion。
- `AI_CONTEXT.md` がAI支援開発のcompact entrypoint。
- `doc/context-routing.md` がtask categoryからsource/tests/docs/validationへrouteする。
- `tools/context_route.py` が必要routeだけ表示する。
- `tools/next_issue.py` がGoal / Required / Acceptanceを絞ったtask capsuleを生成する。
- `tools/kadoka_rule_checker/` が機械的に判定できるproject ruleを検査する。
- checkerは通常CMake buildでRuntime compile前に実行される。

### Quality / CI

- 仕様・設計・運用文書は日本語を正本とする。詳細は `doc/document-language-policy.md`。
- README / AI_CONTEXT / AGENTS / PR template / sibling policyの日本語正本markerをRule Checker `KAD103` で確認する。
- PR templateに日本語正本更新・Core API境界・Release testのchecklistを持つ。
- `.clang-format` / `.clang-tidy` の基準をKadoka Shougi AIと共有しつつC++17へ合わせる。
- Linux CI: build / CTest / fixed-seed Headless smoke / Creator-disabled Runtime-only validation。
- Windows CI: `build.bat` / fixed-seed Headless smoke / developer artifact upload。
- Release buildでは `assert(expr)` の式自体が消えるため、testは常時評価される `KADOKA_REQUIRE` を使用する。
- sibling cross-adoptionは `doc/sibling-project-alignment.md` に記録する。

## Open / Pending

- production character AIが `native_in_process` Script Evaluator assetを実際に必要とする構成への接続。
- WASM Script Evaluator runtime。
- Windows developer artifactを正式distributionと呼ぶ前のportable distribution境界定義。
- false positiveが少ない範囲でのrule checker追加。
- Issueで計画されているその他AI family / Dataset / relabel / training基盤。

## Performance-sensitive boundary

通常pathへ不要なallocation、serialization、process launch、rich diagnosticsを追加しない。

- `think()`
- move generation
- board evaluation
- search / Monte Carlo loop
- Headless self-play
- dataset-generation execution loop

Creator-onlyの解析・変換はこれらhot pathの外に置く。

## Validation baseline

広い/shared change:

```text
python tools/kadoka_rule_checker/script/kadoka_rule_checker.py .
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

局所変更では `doc/context-routing.md` のtargeted evidenceを先に実行し、public/shared contract変更または影響不明時だけ広げる。
