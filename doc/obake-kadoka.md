# Obake Kadoka AI

## 配置（official/ への隔離）

名前付きの公式AI（かどか・まる）は AI作成ツールのAIで、コア側の内蔵AIではありません。実装は `official/src/obake_kadoka*.cpp` と `official/src/kadoka_othello/obake_kadoka*.hpp`、テストは `official/tests/`、パッケージ定義は `official/packages/obake_kadoka/` に置き、名前付きAIは official/ に隔離します（LICENSE は `official/LICENSE.md`）。インクルード名 `kadoka_othello/obake_*.hpp` は、`official/src` を include ディレクトリへ足して保ちます。コア（`src/kadoka_othello/`）のヘッダは名前付きAIを include せず、読み込み時の結線を行う `src/package_loader.cpp` だけが参照します。`tools/check_layers.py`（layers）は違反なしです。

## Package

Obake KadokaはKadoka-native character modelのreference package。

```text
official/packages/obake_kadoka/
  manifest.json
  metadata.json
  model.json
  evaluator.json
  behavior.json
```

## Character behavior

- Coreからlegal-move listを受け取らない。
- Kadokaは合法性を知らず、全empty squareを候補として見る。
- evaluator自体は一貫しているが通常Othello engine evaluatorではない。
- evaluator scoreへweighted randomizerをかける。
- 同じboardでも毎回同じmoveとは限らない。
- 直近1〜2回程度のplacement attemptだけ覚える。
- memoryはattempt squareとattempt前board hashを持つ。
- 同じboard hashで再度呼ばれると、直前attemptがrejectされたと推定する。
- reject推定されたrecent squareへ強いretry penalty。
- illegal attemptも新しいattemptとして短期memoryを上書きする。
- 忘れた場所へ後で再挑戦することはある。

## Behavior fixture（#294）

`official/tests/obake_kadoka_behavior_tests.cpp`（`kadoka_obake_kadoka_behavior_tests`）で、Kadoka の振る舞いを 6・8・10 の盤面ごとに固定する。

| 項目 | 確かめること |
| --- | --- |
| fixed-seed replay | 同じ seed（4242）の 12 回の trace は一致し、別 seed の trace とは少なくとも 1 手で異なる |
| 空マスだけを選ぶ | 試行はすべて空マスで、`legal_moves_used` は `false`（合法性は見ない） |
| illegal-attempt の意味論 | 初回の推定 reject 数は 0。同じ盤面が続くと、2 回目以降の推定 reject 数は 1 以上になる |

regression artifact は `official/tests/fixtures/obake_kadoka/behavior-artifact-001.json`（スキーマ `obake-kadoka-behavior-artifact-v1`）に置く。盤面ごとの trace（行・列）と推定 reject 数の列を書く。テストは生成結果を fixture と一字一句比べ、差があれば生成結果を標準エラーに出して失敗する。

## Telemetry と profile（#295）

`inspect()` の診断に、試行の計測と profile を出す。計測は手の選択結果と reject 推定だけから作り、乱数や候補の評価値には影響しない。`think()` が選ぶ手は計測の有無で変わらない（`official/tests/obake_kadoka_telemetry_tests.cpp` で確かめる）。

| 診断の key | 意味 |
| --- | --- |
| `attempt_count` | 選んだ手の回数（think と inspect の両方を数える。inspect の値は、その呼び出しの手を含む） |
| `invalid_attempt_count` | reject と推定された試行の合計 |
| `invalid_attempt.same_board` | 理由 `same_board`（直前の試行の後に同じ盤面が再び来た）による推定 reject 数 |
| `rejected_square_retry_count` | reject と推定された直後に、同じマスを選び直した回数 |
| `distinct_squares` | これまでに選ばれた異なるマスの数（10x10 まで） |
| `diversity` | `distinct_squares` を `attempt_count` で割った値。0 から 1 まで。試行が無ければ 0 |
| `profile.id` | `kadoka.obake_kadoka` |
| `profile.version` | profile の版（`0.1.0`。`manifest.json` の version と揃える） |
| `profile.role` | `weak_character` |
| `profile.strategy` | `obake_tunable_evaluator_plus_randomizer` |

理由は `ObakeKadokaInvalidReason` の列挙で増やす。現在の理由は `SameBoardRepeat` だけで、推定 reject の根拠そのものである。

## Obake-style evaluator

通常戦略知識を意図的に持たない。

含めない:

- opening book
- corner/X/C table
- parity strategy
- mobility search
- exact legal-move filtering

代わりに、見えている局所石配置から「置きたそうな場所」を評価する。

現在signal:

- occupied neighbor数
- isolated/open surroundings penalty
- black/white両色との接触
- ray上のlocal color transition
- line/bracket interest
- local density
- early-gameの小さいcenter tendency

line/bracket signalを強めにすることで、合法性は理解しないまま「石列に関係がありそうな場所」を好む。

Gameがrejectすると短期memoryで即retryしにくくなる。

## 強さの扱い

uniform randomより局所的に意味のある場所を好むため完全randomよりは強くなり得る。

ただし戦略engineとしてdan-level/search AIのように振る舞わせない。

実strengthはheuristicから断定せずAI Leagueで測定する。

## Dataset generation performance

native C++ engine。

hot `think()` path:

- JSON serializeしない
- process起動しない
- candidate vectorをallocateしない
- 10x10=100 cellまでfixed `std::array`
- diagnosticsを構築しない
- Coreからlegal move listを受け取らない
- empty countは1 inferenceで1回
- attempt historyは最大2 entry fixed-size

`inspect()` はanalysis pathなのでcandidate/diagnostics用allocationを許可する。

大量self-playでは通常Game/Headlessの `think()` pathを使う。

## Target-band gate

強さの帯の判定は [target-band gate](character-band-gate.md)（#296） に従う。

## 10x10 の regression（#317）

10x10 の suite（[regression-10x10.md](regression-10x10.md)）で、固定 seed（4242）の振る舞い（16 局面 × 12 回）を `src/tests/fixtures/regression_10x10/obake_behavior_kadoka.json` に固定した。校正（#124）の後は、Kadoka 対 Maru の score 0.6045（下限 0.5668）、Kadoka 対 Random 0.4893。diversity 0.5417、1 呼び出しあたりの不正な試行 0.4404、投了率 0.0013。

## 強さの校正（#124）

`randomizer_temperature` は、候補の評価値を softmax 型の重みに変える温度です。下げるほど評価の高い手を選びやすくなり、Kadoka は決定的になります。校正は、10x10 の `10x10.obake.character.v1`（256 対・色の入れ替え・seed 4 つ）で、Kadoka が Maru より明確に強く、Simple Learning 参照より弱い帯に入る値を探しました。

| `randomizer_temperature` | Kadoka 対 Maru（score・区間） | Kadoka と Maru の rating | 判定 |
| --- | --- | --- | --- |
| 1.65（校正前・既定） | 0.4375（0.4009〜0.4741） | Maru 1479.9 > Kadoka 1501.4 | 順序で不合格 |
| 1.0 | 0.4717（0.4332〜0.5102） | Maru 1480.5 > Kadoka 1434.5 | 未判定（区間が 0.5 をまたぐ） |
| 0.65（採用） | 0.6045（0.5668〜0.6422） | Kadoka 1551.7 > Maru 1459.2 | すべて合格 |
| 0.4 | 0.5830（0.5488〜0.6173） | Kadoka 1486.6 > Maru 1449.9 | すべて合格 |

10x10 の結果は上の表のとおりです。6 盤面の league（800 局・400 対、同じ seed 集合）では、Kadoka 対 Maru の score は 1.65 で 0.5737、1.0 で 0.5456、0.65 で 0.5625、0.4 で 0.5537 でした。6 盤面では温度による差は小さく、どの値でも Kadoka が Maru を上回ります。slime の league（200 局）の判定は標本が小さく、校正後は undetermined になりました（[slime-memory.md](slime-memory.md)）。8 盤面は未測定です。

0.65 と 0.4 のどちらも 10x10 の帯に入りました。0.65 は Maru との差（score・rating）が大きく、Simple Learning 参照（1689.8）との差も確保できるので、0.65 を既定にしました（`official/packages/obake_kadoka/behavior.json` と `ObakeKadokaConfig::randomizer_temperature`）。

校正の副作用:

- Kadoka の振る舞いの fixture（`official/tests/fixtures/obake_kadoka/behavior-artifact-001.json` と `src/tests/fixtures/regression_10x10/obake_behavior_kadoka.json`）は、校正した温度の trace に作り直しました。Maru の fixture は変えていません。
- Kadoka は Random に対して score 0.4893 で、直接対戦はほぼ互角です。帯の rating の条件は満たしますが、Maru より明確に強いという直接対戦の印象は弱いです。
- 小さい対局（64 対）の `regression_10x10_tests` は、Glicko の差が負になったため総合が Fail になります。証拠不足の検査（score の Undetermined）は変わりません。テストは「合格にならない」ことを確かめる形に直しました。

未了: 6・8 盤面の rating は未測定です（suite は 10x10 専用）。Maru 側の校正（#125）は別の Issue です。

- 重み付き選択は処理系に依らない式で行う（`rng() >> 11` を 2^-53 倍する。理由と検証は `doc/random-ai.md` の「処理系に依らない乱数（#502）」）。
