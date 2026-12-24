# Multi-engine Relabeling / Active Re-evaluation

弱いAI・旧世代・Obake・外部棋譜などから得た**局面そのもの**を再利用し、複数engineと必要時の終盤完全読みで学習ラベルを強化する。

弱いAIの着手を正解扱いしない。ただし、そのAIが到達した局面は捨てない。

## 全体flow

```text
Game Record / Dataset Pool
  ↓
BoardState
  +
ConfidenceSample
  ↓
priority / audit sampling
  ↓
同一局面を複数AIへ投入
  ↓
各engine結果を個別保存
  ↓
disagreement計算
  ↓
終盤ならbudget付きexact solver
  ↓
before / after label + provenance
  ↓
kadoka.relabel_record.v2（v1 は読み込みのみ）
  ↓
派生Dataset / relabel_history
```

この処理はAI Creator / Dataset Tooling側。

Game Runtimeの `think()` hot pathへRelabelerを依存させない。

## Input

`RelabelInput`:

- `RelabelPosition`
  - game_id
  - ply
  - canonical `CoreState`
  - optional original label
  - source Dataset ID
- matching `ConfidenceSample`

confidence側の `game_id + ply + board_size` がpositionと一致しない場合はrejectする。

Game Record v1の `BoardStateRecord` は `make_relabel_position()` で直接入力へ変換できる。

## Position source（#203）

Game Record v1 の Board State JSONL から局面を1行ずつ取り出す部品。`src/kadoka_othello/position_source.*` に置く。

- `stream_position_source()` は入力を1行ずつ読み、条件に合う局面を visitor へ渡す。全局面をメモリに載せない。
- 絞り込みは盤面サイズ（6・8・10 のみ受理。未対応のサイズは入力を読む前に拒否）と勝敗規則。
- 局面の識別子は `game_id@ply`。
- 同じ対局の局面は連続して並んでいることを要求する。閉じた対局の `game_id` が戻ると拒否する。
- 同じ対局の中では `ply` が厳密に増えることを要求する。pass は `ply + 1` として既存の規約どおり1つの局面になる。
- メモリは1行・現在の対局の末尾 `ply`・閉じた対局の `game_id` の集合で決まり、局面数に比例しない。

pass の判別（GameAux の `pass` 事象）は Board State だけでは行えないため、この部品では扱わない。必要な時は GameAux 側を別に読む。

## Engine adapter pool（#204）

engine の package を局面ごとに読み直さないための部品。`src/kadoka_othello/engine_pool.*` に置く。

- `EngineAdapterPool<Package>` は key（manifest の `id@version`）ごとに package を1回だけ読み込み、以後は再利用する。relabel の1 run に1つ作る。
- 同じ manifest を複数の engine 指定で使っても、読み込みは1回で済む。
- 読み込みに失敗した engine は、その key を失敗として記録し、再試行しない。他の engine は続けて使う（失敗の隔離）。失敗は `RelabelBatchResult::engine_failures` に engine ごとに1件残す。
- engine の metadata は読み込みの前に検査する（`validate_relabel_engine_spec`）。manifest_path は空でなく、rating は有限、rating_deviation は有限で正であること。
- この検査は CLI だけでなく API の直接呼び出し（`relabel_positions` / `relabel_selected_positions`）でも、engine を読み込む前に行う。不正な指定は `invalid_argument` で拒否し、engine を1つも動かさない（#57）。
- 結果の `engine_package_loads`・`engine_package_reuses` で、読み込みと再利用の回数を確かめられる。

### 計測と一括評価の差し込み口（#204）

- `benchmark_engine_pool()` は、key ごとに読み込みの時間（読み込み済みなら再利用の時間）と、評価 1 回ごとの時間を測る。読み込みに失敗した key は評価せず、失敗として残す。結果は `EngineBenchmarkReport`（key の順）。時間は steady_clock で測り、合否の閾値には使わない。
- `batch_evaluate<Result>()` は、1 つの engine に局面の列を一度に渡す差し込み口（hook）を呼ぶ。結果は局面と同じ順で、数が違えば拒否する。読み込みに失敗した engine は hook を呼ばず、理由を `error` に残す。

- runner への接続（#204）: `RelabelBudget::benchmark_engines`（既定は無効）を有効にすると、run の前に最初の入力の局面を probe として `benchmark_engine_pool()` で engine ごとに読み込みと評価を測り、`RelabelBatchResult::engine_benchmark` に残す。計測の評価は記録に入らず、計測の有無で記録・engine 呼び出し数は変わらない（テスト `test_engine_benchmark_connects_to_runner`）。`benchmark_repetitions` は 1 以上（0 は拒否）。
- 評価の経路（#204）: runner は engine の評価を `batch_evaluate()` の hook 経由で行う。ただし局面の順序と checkpoint の制御を保つため、hook には毎回 1 局面だけを渡す。複数局面をまとめて渡す利点は、外部 engine の枠（下記）で使う。
- 計測は時間を測るだけで、合否の閾値に使わない（CI の揺れのため）。

### 局面の間の外部プロセス再利用（#45）

- 問題: 以前は局面ごとに `create_match_instance` で実体を作り直し、persistent の外部 AI は局面ごとに子プロセスを起動していた。局面数 × engine 数だけ起動が起きていた。
- 方針: protocol_version 2 以上で transport が `persistent` の外部プロセス・スクリプト（`engine_can_reuse_process`）だけ、run 中に engine ごとに1つの実体を残して使い回す。V1・`legacy_oneshot`・native は従来どおり局面ごとに実体を作る（結果を変えないため）。
- 局面の区切り: 局面ごとに `start_game`（game_id は `relabel-<連番>`）→ `inspect` → `end_game` を行う。`MatchAIContext::reusable_process` を真にして作った実体は、`ExternalAISessionMode::ReusableWithReset` で子プロセスを `end_game` の後も残し、次の `start_game` の ACK でリセットを確かめてから再開する。
- 状態の分離: 局面の間の状態は外部 AI 側のリセットに任せる。リセットを確かめられない V1 では再利用しない。native の実体は今まで通り局面ごとに作る。
- 残る制限: 再利用の効果（プロセス起動回数の減少）は実機の計測がまだ無い。外部 AI が ACK の後も前の局面の状態を持つ場合は、その package の責任で直す必要がある。

### 外部 engine の枠（#204）

- 実装: `src/kadoka_othello/external_engine_adapter.*`。`run_external_engine_batch(spec, requests)` は、局面を1行ずつ作業用フォルダの入力ファイルへ書き、`command` に入力ファイルを渡して実行し、標準出力を読む。出力は局面と同じ行数で、`row col score`（手）または `pass score`（パス）の形式とする。合法でない手・行数の違い・形式の誤りは拒否する。
- 安全側の既定: `ExternalEngineSpec::license_confirmed` が偽なら、枠があっても実行せず拒否する。入出力ファイルは `work_dir` に置き、リポジトリの中には置かない。
- ライセンス確認（2026-12-06、上流リポジトリ `abulmo/edax-reversi`）: 同梱の LICENSE は GNU GPL version 3 の本文。一方でソースの冒頭（`src/intro.h`）は「GNU General Public License の version 2、または（任意で）それ以降の版」と書いている。SPDX の表記は断定できないため、利用者が上流の表記を確かめて `license_spdx` を決める。本リポジトリはバイナリ・評価データを含めず、Edax を再配布しない。
- 検証手順（2026-12-06 に実行済み。作業用フォルダは `scratchpad/edax` の下だけ）:
  1. 上流を作業用フォルダへ取得する（`git clone --depth 1`、取得元の commit は `786421f`）。
  2. `src/` で `make build ARCH=native COMP=gcc OS=linux` を実行し、`bin/lEdax-native` を作る（clang が使われた）。評価データは上流の `bin/data/eval.dat` を作業用フォルダにだけ置く。
  3. 入力の行（`盤面 手番`）を Edax の `setboard` と `hint 1` に変換する薄いラッパーを `tools/edax_wrapper.py` に置く。Edax の表記は盤の絶対色（X が黒、O が白）で、手番を後ろに書けば白番でも盤を反転させずに読める（確かめ済み）。
  4. `license_confirmed = true` の `ExternalEngineSpec` で `run_external_engine_batch()` を呼ぶ。
- 実行結果: 8x8 の3局面（初期局面・黒番、白番の中盤、黒番の中盤）を Edax が読み、`row col score` の形式で返した（`(2,3) -4`、`(1,3) 12`、`(2,3) 35`）。アダプタが合法性と行数を検査して通した。6x6 の局面は Edax の対象外で、ラッパーが拒否し、アダプタが「外部 engine の実行に失敗」として報告した（盤を 8x8 として読ませると盤の外の手を返すため、拒否が必要）。
- 残る制限: Edax は 8x8 専用。6x6・10x10 の局面は外部 engine では評価できない（別の engine が要る）。Edax の探索は深さ固定（`EDAX_LEVEL`、既定 4）で、計測時間は局面ごとに変わる。

## Relabel planner（#205）

1局面ぶんの評価計画を決める純粋関数。`src/kadoka_othello/relabel_planner.*` に置く。乱数を使わず、同じ入力からは同じ計画と JSON を作る。

- 候補モード: 合法手の数が `full_legal_cap` 以下なら `full_legal`。超えて負例の枠があれば `top_k_plus_random_negatives`、無ければ `top_k`。`played_plus_top_k`・`hard_negative_probe` は呼び出し側が指定する。
- 達成できる教師レベル: exact の対象で exact が有効なら T0、engine が2つ以上なら T2、1つなら T3。
- 状態: 達成レベルが要求レベル以上なら `complete`。足りなければ `partial` とし、`usable_level` に達成レベルを入れる。partial は完全ラベルと混同しない。
- 予算の検査: engine 数・nodes・経過時間・exact ノードの上限を超えたら `over_budget` と超過した上限名（`max_engines`・`max_nodes`・`max_elapsed_ms`・`exact_nodes`）を返す。`over_budget` の計画は実行しない。
- 経過時間の見込み（`estimated_elapsed_ms`）は engine 1 回の呼び出しの見込み時間に engine 数を掛けたもの。exact の時間は見込まない（nodes で測る）。
- 中断再開の識別子 `work_id` は `局面|モード|要求レベル|seed` から決まる。
- 見込みと実績は `compare_plan_to_actual()` で比べる（nodes と経過時間の比を返す）。局面ごとの比較は `add_cost_telemetry()` で run 全体の合計へ足す。

### runner への接続

`RelabelBudget::teacher_plan`（`RelabelTeacherPlanPolicy`）を設定すると、`relabel_selected_positions()` は局面ごとに計画を作り、runner が次を使う。

- 候補モード: 計画の `full_legal` は全合法手、`top_k` は top-k、負例を含むモードは coverage（候補数は計画の見込みに合わせる。内訳は coverage の比率に従う）。`RelabelBudget::candidate_mode` は使わない。
- 予算: `over_budget` の局面は実行せず、`RelabelBatchResult::suppressed_inputs` に `over_budget:上限名` の理由で残す。
- 教師レベル: 計画の JSON（`status`・`target_level`・`achievable_level`・`usable_level`・`work_id` など）を記録の provenance に `teacher_plan=` で残す。`partial` は完全ラベルと区別できる。
- 見込みと実績: 局面ごとに `compare_plan_to_actual()` で比べ、合計を `RelabelBatchResult::plan_telemetry` に残す。

- checkpoint との併用: 計画が有効な時は、run の指紋に計画の設定（要求レベル・負例の数・1回あたりの見込み）と局面ごとの計画の JSON（候補モード・教師レベル・見込み・超過の理由）を入れる。計画が変わると run_id が変わり、別の run の checkpoint として拒否される（上書きしない）。局面の計画は checkpoint の準備と runner が同じ `plan_for_position()` で作る。
- 予算超過の局面は work item を作らない。再開時も同じ理由で飛ばされる。
- 再開時の `plan_telemetry`: 今回1件以上実行した局面だけを数える。見込みはその局面の計画全体、実績は今回実行した分（完了済みの nodes は含めない）。今回1件も実行しなかった局面は数えない。

制約: engine を1つ以上指定する必要がある。CLI（`kadoka_relabel_tool`）からは `--teacher-plan=<T0〜T4>[,negatives=N][,nodes-per-call=N][,elapsed-ms-per-call=N][,exact-nodes=N]` で指定する。1局面の上限は既定値（`kDefaultPosition*`）で、engine の数だけを指定された engine の数に合わせる。指定時は `<all|top-k|coverage>` と `<top-k>` を使わない（計画が決める）。

### 負例数の固定（#205）

決定（既定の割合ではなく、計画の負例数 N を正確に使う）:

1. 負例の目標数: 計画が有効な時は `CandidateCoverageBudget::negative_count` に計画の N を入れ、割合（`negative_ratio_percent`）は使わない。割合は計画の無い従来の Coverage モードだけで使う。
2. 届かない時の扱い: 上限（top-k + N）や残りの手で N に届かない分は水増しせず、取れた数までにする。不足は `decision.negative_shortfall` に残す。不足があっても教師レベルは下げない（教師の品質の問題ではなく候補数の問題のため）。
3. 全合法手を評価する時（合法手が上限以下の Full）は、負例の目標を 0 とする（全手を評価するため負例の区別が無い）。
4. 割合との関係: 固定数の内側では、危険そうな手（hard negative）の割合（既定 5%）は従来どおり使う。上位は計画の top-k（`RelabelBudget::top_k`）を数える。方策の上位（`policy_top_k`）は上位の枠の中で使う。
5. seed の決め方: 負例は既存の `SeedContext`（purpose=sampling、component=candidate_coverage、game_id・ply・root_seed）から作る mt19937_64 で選ぶ。root_seed は計画と同じ `sampler_seed`。同じ入力と seed なら同じ負例になる。
6. checkpoint: 計画が有効な時の指紋に `negative_selection=fixed_count:v1` を入れる。割合で負例を選んでいた旧 checkpoint は指紋が合わず、別の run として拒否される（上書きしない）。

記録: `decision` に `negative_target`・`negative_selected`・`negative_shortfall`・`negative_count_fixed` を足した（`kadoka.candidate_coverage.v1` の追加のキーであり、形式名は変えない）。RelabelRecord の形式は変えない。

検査: `kadoka_candidate_coverage_tests`（seed 30 通りで負例がちょうど N 件、上限不足の不足記録、Full の目標 0）、`kadoka_relabel_tests`（coverage の固定数が runner の診断に届く）。

計画を経由した検査（#205、残件の解消）: `kadoka_relabel_tests` の `test_teacher_plan_negative_count_on_midgame` は、合成の中盤局面（8x8、合法手 9 手以上）で、`teacher_plan` の固定数 3 が候補選択で「ちょうど 3 件」になり、候補の記録が上位 2 手と合わせて 5 手になることを確かめる。
計画の候補モードの規則（#205 の追加）: 候補数（上位 k + N。合法手で頭打ち）が合法手数に届くなら、計画は `full_legal` にする。候補選択の Full 判定（上限が合法手以上）と揃え、「負例つきと書いてあるのに全手を評価する」食い違いを無くす。この判定は `kadoka_relabel_planner_tests` で検査する。
上限不足の不足記録は、計画経由では起きない（計画の候補数は合法手で頭打ちなので、上位以外の手は N 件を十分に供給する。候補数が足りない時は計画が Full になる）。不足の記録は候補選択の層（`kadoka_candidate_coverage_tests`）で検査する。

## Active selection

relabel runner は `plan_reanalysis_queue()`（#200・#201）で再評価対象を選ぶ（#208）。旧 `select_reanalysis_samples()` は使わない。

- 入力は `ReanalysisInput` にし、`source_id` は `RelabelPosition::source_dataset_id`（空なら `unspecified`）、`compute_cost` は 1 とする。
- 件数は `min(max_positions, 重複を除いた入力数)` とする。`RelabelBudget::reanalysis_policy`（理由の閾値・加点・監査率）と `RelabelBudget::reanalysis_quota`（source・slice ごとの上限）で調整する。既定は差替え可能な初期値で、quota は無制限。
- 選ばれた項目は `ReanalysisSelection` へ戻す。`stage` が random audit なら `random_audit` を立てる。
- 計画の provenance（理由・推定値・段階）は `RelabelBatchResult::reanalysis_plan_json` に残す。
- 同じ `(game_id, ply)` の2件目以降は選ばず、`RelabelBatchResult::suppressed_inputs` に `duplicate_game_ply` の理由で残す（#208）。checkpoint 有効時は同じ局面が同じ family となって拒否されていた。これは重複を外すことで起きないようにした。


優先対象:

- low confidence
- multi-AI disagreement
- candidate gapが小さい
- policy entropyが高い
- Monte Carlo varianceが高い
- exact endgame候補
- high-confidence random audit

Relabeler自身に別のpriority体系を持たせない。

## Engine spec

`RelabelEngineSpec`:

- manifest path
- deterministic seed
- rating
- rating deviation
- search config

実際のmodel ID/versionはmanifestから取得する。

### 入力の検証（Issue #57）

`RelabelEngineSpec` は公開structであり、CLIを通らず `relabel_positions()` へ直接渡せる。そのため、CLIの検査（#53）とは別に、API境界でも次を検査する。

- `manifest_path` が空でない
- `rating` が有限である（NaN・Infを拒否する）
- `rating_deviation` が有限で正である（0以下・NaN・Infを拒否する）

検査は `validate_relabel_engine_spec()` が行い、`relabel_positions()` は局面数の上限の確認よりも前に全engineへ適用する。違反は `std::invalid_argument` で拒否し、manifestの読み込み・計画・engine実行を開始しない。そのため、非有限の rating や RD が reference label の選択や relabel JSON へ出ることはない。

各局面・各engineごとにpackageをfresh loadする。

character memoryやexternal session内状態を別局面の再評価へ漏らさないため。

engine seedは、

- configured seed
- game_id
- ply
- engine index

からdeterministicに派生する。

## 複数AI結果を潰さない

`RelabelEngineResult` をengineごとに保存する。

- model ID
- model version
- rating / RD
- search config
- actual seed
- selected move
- selected move legality
- standard Runtime metrics
  - nodes
  - simulations
  - depth
  - search_effort（AI の報告。単位未定義）
  - elapsed_ms（Runtime が測った経過時間、ミリ秒）
- candidate evaluation
  - move
  - value
  - policy
  - optional Q
- diagnostics

Obake等がillegal moveを提案しても記録自体は残す。

ただしderived labelの候補には使わない。

## Candidate mode

### AllLegal

全合法手をRelabel recordへ保持する。

各engineが `AIInspection.candidates` でscoreを返した手はvalue/policy/Qを保存する。

engineがある合法手のscoreを提供しない場合、その手自体は残すがscore fieldはnull。

つまり「全合法手を保持する」と「すべてのengineが全合法手をscoreできる」は別。

### TopK

engineが返したlegal candidateをvalue順に並べ、最大 `top_k` 件を保持する。

selected moveがTopK外の場合は末尾と入れ替え、件数上限を超えずselected moveを保証する。

## Q value

`AICandidate` はoptional `q` を持てる。

external/script protocolのcandidateは次を許可する。

```text
candidate <row> <col> <value> <policy> [q]
```

旧4数値形式もそのまま有効。

## Disagreement

Relabel recordは単一多数決へ潰さず、各engine結果に加えて集計値だけを別保存する。

- selected move disagreement
- selected-move value standard deviation
- distinct selected move count

`move_disagreement` は合法selected moveだけを対象とする。

illegal proposalはengine provenanceには残るが、合法手disagreementの票にはしない。

## Othello局面解析

`analyze_relabel_position()` はCore stateから派生情報を作る。

- legal move count
- opponent legal move count
- mobility difference
- potential mobility
- frontier discs
- corner-anchored stable edge estimate
- corner availability difference
- empty count
- parity

これらはCore API fieldではない。

### stable discについて

現在の `stable_corner_*` は**cornerから連続するedge石の簡易推定**。

完全なstable-disc solverではないため、exact stable discsと呼ばない。

将来より強い推定器へ差し替え可能。

## Exact endgame relabeler

Creator側にbudget付きexact solverを実装する。

- board/rules Coreを使用
- pass対応
- alpha-beta pruning
- final disc differenceをside-to-move視点で返す
- 全合法手をexact evaluation
- exact best move
- visited node count

`RelabelExactResult`:

- attempted
- completed
- budget_exhausted
- nodes
- selected move
- final disc difference
- per-candidate exact value

**全候補を完了した場合だけ `completed=true`。**

budget途中で切れた場合、完了済みcandidateは残してもderived labelをexactとは扱わない。

### exact の投入判定（#207）

`decide_exact_handoff()`（`src/kadoka_othello/exact_handoff.*`）は、exact solver を投入するかを決める純粋関数。

- 理由コード: `accepted`・`empties_above_threshold`・`branching_too_high`（分岐数 8 超）・`budget_too_small`・`invalid_board_size`。
- nodes の見込みは分岐数の（空きマス÷2）乗。置換表が温まっていれば半分、奇数の空き領域があれば2倍とする。v1 の固定式で、実測による校正は残件。
- exact の結果は heuristic より常に優先される（既存の relabel の規則）。timeout や予算切れは `completed=false` の partial として扱い、exact ではないラベルにする（既存の動作）。

#### runner への接続

- exact の対象（空きマスが閾値以下で `enable_exact_endgame`）の局面は、`decide_exact_handoff()` で投入を決める。残りの exact nodes が 0 の時は判定せず、従来どおり exact を試み、上限に達したことを記録する（`exact_node_budget_exhausted`）。
- 見送った局面は provenance に `exact_handoff=理由` を残し、`attempted=false` のままにする。checkpoint 有効時は「実行しない結果」として完了させ、再開時に同じ結果を戻す（`exact_handoff=recorded`）。
- 空き領域の奇数判定は `count_odd_empty_regions()` で行う（`empty_region` の分解は 8x8 専用のため）。置換表は runner が共有しないので、常に温まっていない状態として見積もる。

#### provenance と版（#207）

- exact を試した局面の provenance に、`exact_endgame=completed`（または `incomplete`）の次の行として `exact_solver=<名前>/<版>;board_size=…;empty_threshold=…;node_limit=…` を残す。名前と版は `kExactSolverName`（`kadoka-exact-alphabeta`）・`kExactSolverVersion`（1）。探索は全幅の alpha-beta minimax で、置換表は持たない。
- `node_limit` は、この run の exact ノード上限（`RelabelBudget::max_exact_nodes`）である。呼び出しごとの残りの量ではない。締切（時間）は実行ごとに変わるため記録しない。
- checkpoint から復元した exact にも、今回の run の同じ行を付ける。
- 投入判定の方針の版は `kExactHandoffPolicyVersion`（1）で、run の指紋（`handoff=1`）に入る。
- 指紋に `exact_solver=` の行を入れたため、この変更より前の checkpoint は run_id が一致せず、別の run の checkpoint として拒否される（上書きしない）。新しい run は新しい checkpoint で始める。
- 記録の schema は `kadoka.relabel_record.v2` に上げた（#206）。ScoreValue の意味・視点・確かさ・scale を値と一緒に書くため。v1 は読み込みだけ受け付け、既定値で変換する（拒否はしない。数値は既存のデータで失われないため）。決定理由: provenance に行を足す案は、ScoreValue を持つ全箇所（before・after・engine の候補・exact の候補）を別々に対応づける必要があり、対応がずれやすいため採らない。

#### pass・終局の局面

- 合法手が無い局面（パス・終局）でも、全候補の完了（空の候補集合）として完全読みを完了させる。石差は持つが、選んだ手は持たない。
- この局面の after は exact の値を使う（`source` は `exact_endgame`、`selected_move` は空）。

#### 最善手の集合と mismatch の診断

- `exact_optimal_moves()` は、完了した exact の候補のうち最善の exact 値を持つ全ての手を返す。`selected_move` はこの集合に入る（合法手の順で最初の手）。
- `exact_mismatch_reason()` は、engine の手と完全読みを比べ、食い違いの理由を返す。理由は `illegal_move`（合法でない手）・`unknown_move`（候補に無い手）・`not_optimal:exact=値;best=値`（最善でない手）のいずれか。食い違いが無ければ記録しない。
- runner は完了した exact の時、食い違った engine の診断に `exact_mismatch=理由` を残す。after は exact を優先する。

#### 検証

- 6x6 の乱数の局面を、剪定の無い独立した minimax と照合する（候補ごとの値・最善手の集合・手番の両方の視点）。
- パス・終局の局面で、石差が参照実装と一致し、手を持たず、schema に適合する。
- 見送った exact は理由を残し、exact を試みたことにしない。

### WDL・既知結果・partial の検査（#207）

- WDL（出力）: 記録の exact の `wdl`（`win`・`draw`・`loss`、手番側の視点）は、石差 `final_disc_difference` から `exact_wdl_from_difference()` で決まる派生値。書き出しに付け、読み戻し時に石差と照合し、違えば拒否する。石差が無い（未完了）時は `null`。WDL の無い旧い記録は読める。
- 6x6 の初期局面の既知の最終石差（16〜20、石差 -4）の照合: 未達。理由: 公開の完全読み `solve_exact_root()` で空き 32 の初期局面を 5,000 万ノード（約 50 秒）まで計算しても完了しなかった。runner の投入判定も空き 32 は対象外である。このため CTest には入れていない。代替として、6x6 の終盤局面は独立した参照実装（`reference_value()`）と候補ごとに照合する（`test_exact_matches_reference_on_6x6`）。初期局面の既知値の検査は、完全読みの速度を上げた後の課題である。
- ノード上限による partial の決定的な再現（timeout の代わり）: 投入判定を通り、途中で切れる上限を、決まった候補（50・200・1000・5000・20000・100000）から最初に該当するもので選ぶ。同じ入力・上限なら、記録は1バイトも違わない。途中で切れた記録は `completed` が偽、`budget_exhausted` が真、石差と after の exact は無し、WDL は `null` になる。時間では打ち切らない。
- 上限が小さすぎる時は投入判定で見送られ、`attempted` は偽になる。これは partial ではなく見送りである。

検査: `kadoka_relabel_tests`（`test_wdl_is_derived_from_disc_difference`、`test_exact_node_limit_partial_is_deterministic`、6x6 の参照照合の中の WDL の出力）。

## 盤面size別exact threshold

`RelabelBoardParameters` で6x6 / 8x8 / 10x10別に設定する。

default:

- 6x6: 12 empty
- 8x8: 14 empty
- 10x10: 10 empty

これはGame ruleではなく計算資源policy。

solver性能・machine性能に合わせて変更可能。

## Resource budget

`RelabelBudget`:

- max positions
- max engine calls
- max exact nodes
- max elapsed milliseconds
- candidate mode
- top_k
- exact solver enable/disable

engine callは開始前にelapsed/engine-call budgetを確認する。

局面単位の完全性（#51）: 1局面の engine 呼び出しが予算で途中から打ち切られると、その局面は一部の engine の結果しか持たない。この partial な局面から通常の after label は作らない。詳細は「局面単位の完全性（#51）」を参照。

external engine自体を途中interruptするhard timeoutは各AI transport側timeoutが担当する。

exact solverはnode/time budgetを探索中にも確認する。

## Before / After label

Relabel recordは再評価前後を分離する。

### before

元Dataset/棋譜由来:

- original selected move
- original value
- source

### after

derived label:

1. exact endgameが完全完了 → exact best move/value
2. それ以外 → 合法moveを返した再評価engineのうち、ratingが高く、同ratingならRDが小さいengineをreferenceとして採用
3. usable resultがなければ空

ただし、1 の engine 由来の判定は、局面の engine 結果が設定の数だけ揃った時（`engine_set_complete` が真）だけ行う。一部しか揃わない時は 2 を行わず、after は空になる（局面単位の完全性（#51）を参照）。exact が完了していれば 1 は engine の揃いに関わらず使える。

`after` は便利なderived labelであり、engine結果を削除しない。

学習手法によっては `after` を使わず各engine result/disagreementを直接利用してよい。

### 局面単位の完全性（#51）

engine の予算（`max_engine_calls`）や読み込み失敗で、局面の engine 結果が設定の数だけ揃わないことがあります。以前は、揃った一部の engine から通常の after label を作っていました。その結果、label が engine の設定順に依存し、ratingの高い engine が後ろにあるだけで label に参加できませんでした。

このため、次の規則に改めます。

- `RelabelRecord::engine_set_complete` は、局面の engine 結果の数が設定の数と等しい時だけ真です。一部しか揃わない時は偽になり、provenance に `engine_set=partial` を残します。
- 偽の時、engine 由来の after label（選んだ手・値・`source`）は作りません。完全読みが完了していれば、exact 由来の after label は作ります（完全読みは engine の順に依りません）。
- 偽の記録の `disagreement` は一部の engine から計算した値です。完全な食い違いとして扱いません。
- 記録の schema 検査は、偽の記録に engine 由来の after label があれば拒否します。
- 読み戻しでは `engine_set_complete` が無い旧い記録を真とみなします。旧い記録が partial だったかは判定できません。

局面数は次の別々の counter で持ちます（`RelabelBatchResult`）。

| counter | 意味 |
|---|---|
| `selected_positions` | サンプラーが選んだ件数。実行できたかは含まない |
| `started_positions` | 処理に入った局面数。上限で1件も始められなければ含まない |
| `completed_positions` | engine 結果が揃って記録した局面数 |
| `partial_positions` | 一部しか揃わず、通常の after label を作らずに記録した局面数 |

検査: `kadoka_relabel_tests` の `test_engine_budget_boundary_is_order_independent`（予算1回で engine 順を入れ替えても、どちらも partial で label を作らない。予算2回なら完全な label を作る）と `test_partial_record_rejects_normal_after_label`（schema が偽の記録の engine 由来 label を拒否する）。`test_top_k_and_engine_budget` は partial の記録が after を持たないことも確かめます。

## Record format

```text
format = kadoka.relabel_record.v2
```

主なfield:

- game_id / ply / board_size / side_to_move
- source_dataset_id
- before
- confidence_before
- board_analysis
- legal_moves
- engines[]
- disagreement
- exact
- after
- provenance[]

1 position / 1 JSON lineで `write_relabel_jsonl()` から出力できる。

### 記録の検証（#206）

`validate_relabel_record_schema()`（`src/kadoka_othello/relabel_record_schema.*`）は、記録が schema の不変条件を満たすかを検査し、違反を理由の一覧で返す。記録は書き換えない。

- engine ごとの結果を潰さない。同じ `model_id`・`model_version`・`seed` の結果が2つあれば重複として拒否する。
- rating は有限、rating_deviation は有限で正。候補の value・q は有限、policy は 0〜1。
- 同じ engine が同じ手を2回持つ候補は拒否する。
- disagreement は有限で、相違の手数は engine の数以下。
- exact が完了していれば選んだ手と石差を持つ。after が exact なら exact が完了している。

- engine の診断のキーは重複させない（記録の JSON は診断をオブジェクトで書くため）。

読み戻し: `relabel_record_from_json()`（`src/kadoka_othello/relabel.hpp`）は `relabel_record_to_json()` の1行を `RelabelRecord` に戻す。

- `format` が `kadoka.relabel_record.v2` と `kadoka.relabel_record.v1` 以外（版の無い記録と、未知の版を含む）は拒否する。
- 読み戻した記録も同じ `validate_relabel_record_schema()` の検査を通す。違反があれば拒否する。
- 整数（seed・nodes）は JSON の数値の字句から読むため、2^53 を超える値も失わない（`JsonValue::number_token`）。
- v1 の記録は ScoreValue を数値だけで書くため、読み戻すと既定値（意味 Heuristic・視点 側番・確かさ Estimated）を入れ、`scale_id` は空にする（記録に無いことを示す）。数値は失わない。既定値は元の意味を表さないため、v1 から変換した値は意味を推定しない扱いにする。変換のあと書き直すと v2 になる。
- v2 の記録は、ScoreValue を `{"value","semantic","perspective","certainty","scale_id"}` として書き、5 項目をすべて読み戻す。不正な意味・視点・確かさは拒否する。
- 読み戻して書き直した JSON は元の JSON と一致する（round-trip）。
- 書き出しの制御文字は `\u00XX` で書く（生の制御文字は JSON として読めないため）。

## 中断再開と成果物（#209）

`kadoka_relabel_tool` の CLI で、中断再開・成果物の書き出しを行う。

- `--checkpoint=<path>` を付けると、checkpoint（`<path>`）と記録の保存先（`<path>.records.jsonl`）を使う。既定では無効。
- checkpoint（`kadoka.relabel_checkpoint.v2`）は、完了した work item ごとに消費量と結果（engine は `RelabelEngineResult`、exact は `RelabelExactResult` の JSON）を持つ。v1 は結果を持たないため読み替えず拒否し、最初から実行する。
- 再開時は、完了済みの engine と exact を再実行せず、保存された結果を記録へ戻す。残りの work item だけを実行し、engine の並び（入力順）と provenance の並びは最初から実行した時と同じになる。保存された結果が読めない・engine のモデルが一致しない checkpoint は使わず、最初から実行する（fail closed）。
- 成果物は schema（`validate_relabel_record_schema`）を検査してから、一時ファイル（出力名 + `.tmp`）経由で置き換える。違反があれば何も書かない。
- 再開（`checkpoint_status=resumed`）の時は、保存済みの記録を先に並べ、今回の記録を足す。同じ `(game_id, ply)` の前の記録は今回の記録で置き換え、件数を `replaced_records` に数える。前の run の記録は一部の engine だけを持つことがあるが、今回の記録は保存済みの結果を含む完成したものになる。
- CTest の `kadoka_relabel_checkpoint_smoke_*` は、1回目で checkpoint を作り、2回目は同じ checkpoint で再開する。再開後の出力が最初から実行した出力とバイト単位で一致することを確かめる。
- CTest の `kadoka_relabel_resume_engine_results`（`tools/relabel_resume_check.py`）は、2 engine の局面を engine 呼び出し上限1で途中で止め、同じ checkpoint で再開する。再開後の出力が、checkpoint なしで一度だけ実行した出力と一致することを確かめる（elapsed_ms の値だけ無視する）。途中で止まった局面の engine 結果が欠けると失敗する。

### bounded memory（#209）

CLI のメモリは局面数に比例しない。入力は1件ずつ読み、選ばれた局面の数と再評価計画器の保持量で決まる。

- 入力の契約: BoardState と confidence は **同じ順・同じ数** で並ぶこと（1件ずつ対応させる）。同じ位置の `(game_id, ply)` が違えば、行番号つきで失敗する（従来の「対応する行だけ使う」は行わない）。同じ対局の ply は増えること。同じ対局で同じ ply が続いた行は重複として除外し、`suppressed_inputs` に数える。離れた位置に戻る同じ対局は検出できないため、選ばれた局面の中で同じ `(game_id, ply)` が2件あれば失敗する。
- 読み方（CLI の `main`）: (1) 件数を数え、同時に各行を `check_relabel_input` で検査する。(2) 件数に合わせた上限で `ReanalysisStreamPlanner` へ1件ずつ `add` して `finish` する。(3) GameAux を1回読み、選ばれた局面の元の着手だけを集める。(4) BoardState と confidence をもう一度読み、選ばれた局面を集める。(5) `relabel_selected_positions` へ選ばれた局面だけを渡す。
- 選択（`ReanalysisStreamPlanner`）: 候補の全件をソートせず、保持するのは次の3つだけ。順位の上位（`2 × max_samples + 監査上限` 件）、高confidenceで監査の抽選に当たった候補の上位（監査上限 件）、source ごとの上位（監査上限+1 件）。`finish` で、この集合を並べ替え、監査→source飢餓防止→priority の順に選ぶ。保持量は `max_samples`・監査上限・source 数で決まる。
- 監査の抽選: 旧方式は ranking 順に乱数を引いたため、全件をソートしないと決められなかった。新方式は候補の `(source_id, game_id, ply)` と seed から [0,1) の値を決め、その値が盤面parameterの監査率（上下限で挟んだ値）より小さければ当たりとする。入力の並びに依らず、同じ入力と seed なら同じ計画になる。
- 近似: quota（source・slice の上限）や計算量の上限で飛ばされる候補の代わりに、保持の外にある候補は選ばれない。quota と計算量が無い既定の設定では、全件を持つ計画と同じ選択になる。
- 既存の checkpoint: run_id の指紋の作り方は従来どおり（選ばれた局面の番号・game_id・ply・family・source）。ただし監査の抽選が変わったため、同じ入力でも選択と run_id は旧方式と異なる。旧方式で作った checkpoint は run_id が一致せず、別の run の checkpoint として中止される（上書きしない）。新しい run は新しい checkpoint で始めること。

計測（合成入力・選択 10 件・engine 1件・`kadoka_relabel_tool` の子プロセスの最大常駐メモリ）:

| 入力の局面数 | 改修前 | 改修後 |
|---|---|---|
| 1,000 | 12.8 MB | 12.7 MB |
| 4,000 | 12.8 MB | 12.7 MB |
| 16,000 | 38.4 MB | 12.7 MB |
| 64,000 | 141.6 MB | 12.7 MB |

改修前は約 2.2 KB / 局面で増えていた。CTest の `kadoka_relabel_bounded_memory`（`tools/relabel_bounded_memory_check.py`）は、500 局面と 20,000 局面の最大メモリの差が 8 MB 以下であることを確かめる。

Issue #50 の完了条件との対応（main の #209 で満たしている項目を確認した）:

- 全 BoardState の cells を保持しない: 件数の数え上げ・選択・選ばれた局面の読み戻しは、いずれも入力を1件ずつ読む（`for_each_paired_input`）。CTest の `kadoka_relabel_bounded_memory` が局面数に比例しないことを確かめる。
- BoardState のメモリが選ばれた局面数に比例する: 選択は `ReanalysisStreamPlanner` の保持量（`max_samples`・監査上限・source 数）で決まる。
- GameAux の label は必要な key だけ保持する: `load_selected_original_labels` は選ばれた `(game_id, ply)` の着手だけを集める。
- 選択結果: 計画器の逐次 `add` と一括関数の結果が一致することを `kadoka_confidence_tests` で確かめる（`test_reanalysis_stream_planner_is_order_independent`）。さらに `test_reanalysis_stream_planner_matches_full_ranking_top_k` で、監査なし・source 1つ・quota なしの時、逐次の保持集合が全件の順位（ranking_score 順）の上位 K 件と同じ局面を選ぶことを確かめる。監査の抽選は旧方式の priority と同じ列にはならない（上の「監査の抽選」と「近似」に書いたとおり）。
- 大規模 JSONL 向けの計測: 上の表と `kadoka_relabel_bounded_memory` で、メモリの増え方を確かめる。同じ検査は各実行の経過時間と1秒あたりの局面数も表示する（参考値。合否には使わない）。大規模の実機での計測は、実データを使わずに行う合成入力の範囲に限る。

## Dataset Pool provenance

`make_relabelled_dataset_entry()` はRelabel結果から親Datasetの派生entryを作る。

- `source_type = derived`
- parent Dataset
- relabel対象game_id subset
- `relabelled` tag
- relabel output artifact
- `relabel_history`

history例:

```text
run=relabel-run-001;format=kadoka.relabel_record.v2;records=100;engine_calls=300;exact_nodes=250000
```

Dataset Pool側のparent/subset validationをそのまま利用する。

## Game Record CLI

`kadoka_relabel_tool` はBoardState / optional GameAux / Confidence JSONLを `game_id + ply` でjoinする。

```text
kadoka_relabel_tool \
  <board-state.jsonl> <game-aux.jsonl|-> \
  <confidence.jsonl> <output.jsonl> \
  <source-dataset-id|-> \
  <max-positions> <max-engine-calls> \
  <max-exact-nodes> <max-elapsed-ms> \
  <all|top-k> <top-k> <sampler-seed> \
  [engine-spec ...]
```

engine spec:

```text
manifest[,rating,rd,seed,search-config]
```

例:

```text
official/packages/random/manifest.json,1700,60,777,control
```

GameAuxを渡した場合、`accepted_move` at ply N+1をBoardState ply Nのoriginal labelとして復元する。

illegal attemptはoriginal correct labelとして扱わない。

## 弱いAI / Obake棋譜

Relabel inputはgenerator AI種別に依存しない。

Obake Kadoka / Maru、random、old checkpoint、人間棋譜、external AIのBoardStateを同じ形式で再評価できる。

元着手は `before` として残し、再評価結果と混同しない。

## 6x6 / 8x8 / 10x10

同じRelabel APIを使用する。

異なるのはboard-size parameter、とくにexact endgame threshold。

unit testでは3 sizeすべてを同じmulti-engine pathへ投入する。

## 教師品質と昇格

relabel 記録から教師の品質（T0〜T4）・regret・policy 目標・rank を派生し、親より強い教師への昇格を履歴付きで残す。

詳細: `doc/teacher-label.md`

## 実装の責務分割（Issue #56）

`src/relabel.cpp` は公開 orchestration（候補選択・budget・checkpoint 再開・派生ラベル）を担当する。振る舞いは変えず、以下の責務を別の source に移した。公開 API（`kadoka_othello/relabel.hpp`）は変えない。

| source | 責務 | 主な内容 |
| --- | --- | --- |
| `src/relabel.cpp` | 公開 orchestration | 候補選択・budget・checkpoint 再開・batch 実行 |
| `src/relabel_exact_solver.cpp` | exact endgame | exact 探索（alpha-beta）・奇数空き領域・1局面の exact relabel |
| `src/relabel_serialization.cpp` | JSON | checkpoint の work 結果の書き出し・読み戻し、relabel 記録の書き出し・読み戻し |
| `src/relabel_dataset_adapter.cpp` | Dataset 接続 | relabel 結果から派生 Dataset Entry を作る |
| `src/kadoka_othello/relabel_internal.hpp` | 内部宣言 | 上の source 間で共有する関数。外部へ公開しない（名前空間 `relabel_internal`） |

- exact solver の内部は `free function` のまま。virtual や追加の allocation は入れない（hot path は変えない）。
- 移動は機械的に行い、移動の前後で既存テストの結果が同じであることを確認する。既存テストの期待値は変えない。
- 残課題: 候補の解析・filter（`relabel.cpp` の前半）と engine 実行の orchestration（`relabel_positions` / `relabel_selected_positions`）は `relabel.cpp` に残っている。これらは後続で `relabel_analysis` / `relabel_engine_runner` へ分ける。

## 設計原則

**弱いAIの手を正解にはしない。しかし弱いAIが到達した局面そのものは捨てない。**

**disagreementを消さない。exactと推定を混ぜない。計算量には明示budgetを持つ。**
