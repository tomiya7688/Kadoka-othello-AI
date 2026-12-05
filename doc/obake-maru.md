# Obake Maru AI

## Package

```text
src/packages/obake_maru/
  manifest.json
  metadata.json
  model.json
  evaluator.json
  behavior.json
```

Obake Kadokaと同じnative package contractを使う。

## Character behavior

- Coreからlegal-move listを受け取らない。
- Maruは合法手を知らない。
- 全empty squareを小さいlocal heuristicで評価する。
- candidate間に強いrandomnessを入れる。
- 覚えるのは直前placement attemptだけ。
- 同じboardを再度見ると直前attemptがrejectされたと推定する。
- その1 squareだけ次attemptで強く避ける。
- 別squareを試すと古い失敗は忘れる。

つまり「ここだめなのだ？」と別の場所へ行く程度で、古い失敗を長く覚えない。

## Evaluation

Kadokaよりさらに単純。

好む傾向:

- existing stoneに近い
- local densityが高い
- 両色に少し触れる
- 弱いcenter tendency

Kadokaほどbracket structureを見ず、randomizer temperatureとexploration floorを大きくする。

non-uniformだが弱く、かなり雑なplayを狙う。

## Strength

原則Kadokaより弱くする。

illegal retryをGameが処理した後でもuniform randomより少しだけ特徴がある程度を想定するが、strengthはLeagueで測る。

## Creator

```bat
build\Release\kadoka_othello_ai_creator.exe analyze ^
  src\packages\obake_maru\manifest.json ^
  samples\position_8x8.txt
```

## Target-band gate

強さの帯の判定は [target-band gate](character-band-gate.md)（#299） に従う。

## Behavior fixture（#297）

`src/tests/obake_maru_behavior_tests.cpp`（`kadoka_obake_maru_behavior_tests`）で、Maru の性格を次の fixture として固定する。

| 項目 | 確かめること |
| --- | --- |
| fixed-seed replay | 同じ seed の 40 手の trace は一致し、別 seed の trace は一致しない |
| high randomness | 8x8 の初期局面で 300 回選ぶと、20 種類以上のマスが選ばれる |
| reject memory | 同じ盤面で 2 回目を選ぶと `last_rejected` が `true` になり、直前の 1 マスを選ぶ率が、別 seed の基準より明らかに低い |
| 忘却 | 盤面が変われば `last_rejected` は `false` になり、古い失敗を持ち越さない |
| legal final output | 合法手を知らない Maru でも、Game が拒否した手は同じ盤面で選び直し、局は最後まで進む |

`inspect` の `last_rejected` 診断は、判定を記録する前の値を使う（#297 で修正。以前は記録の後の値を出していた）。
regression artifact（JSON）は、League の記録形式を決めてから別の作業で作る（保留）。

## Telemetry と役割 metadata（#298）

`ObakeMaruAI::telemetry()` は次の計測値を返す。

| 項目 | 意味 |
| --- | --- |
| `attempts` | 選んだ手の回数（think と inspect の両方） |
| `rejected` | 直前の手が reject されたと推定された回数 |
| `rejected_retry_count` | reject の後に、直前に避けるべきだったマスを選び直した回数 |
| `distinct_squares` | これまでに選ばれた異なるマスの数 |
| `diversity` | `distinct_squares` を `attempts` で割った値（0 から 1） |

`inspect` の診断にも `attempt_count`・`rejected_count`・`rejected_retry_count`・`distinct_squares`・`diversity` と `role`（`weak_character`）を出す。

役割は `src/packages/obake_maru/metadata.json` の `character` に書く。role は `weak_character`、band gate は `random_neighborhood_below_kadoka`（[character-band-gate.md](character-band-gate.md)）、参照 AI は `kadoka.random` と `kadoka.obake_kadoka`、`legal_moves_used` は `false` とする。

participant の同一性は League が manifest と metadata の内容から作る（[ai-league.md](ai-league.md) の participant identity）。テストは両ファイルの fingerprint が形式どおりに作れることだけを確かめる。

テストは `src/tests/obake_maru_telemetry_tests.cpp`（`kadoka_obake_maru_telemetry_tests`）。

### 未完了（保留）

- League での実際の登録と、実対局の telemetry の記録は保留する。
