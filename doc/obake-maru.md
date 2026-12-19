# Obake Maru AI

## 配置（official/ への隔離）

名前付きの公式AI（かどか・まる）は AI作成ツールのAIで、コア側の内蔵AIではありません。実装は `official/src/obake_maru*.cpp` と `official/src/kadoka_othello/obake_maru*.hpp`、テストは `official/tests/`、パッケージ定義は `official/packages/obake_maru/` に置き、名前付きAIは official/ に隔離します（LICENSE は `official/LICENSE.md`）。インクルード名 `kadoka_othello/obake_*.hpp` は、`official/src` を include ディレクトリへ足して保ちます。コア（`src/kadoka_othello/`）のヘッダは名前付きAIを include せず、読み込み時の結線を行う `src/package_loader.cpp` だけが参照します。`tools/check_layers.py`（layers）は違反なしです。

## Package

```text
official/packages/obake_maru/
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

`official/tests/obake_maru_behavior_tests.cpp`（`kadoka_obake_maru_behavior_tests`）で、Maru の性格を次の fixture として固定する。

| 項目 | 確かめること |
| --- | --- |
| fixed-seed replay | 同じ seed の 40 手の trace は一致し、別 seed の trace は一致しない |
| high randomness | 8x8 の初期局面で 300 回選ぶと、20 種類以上のマスが選ばれる |
| reject memory | 同じ盤面で 2 回目を選ぶと `last_rejected` が `true` になり、直前の 1 マスを選ぶ率が、別 seed の基準より明らかに低い |
| 忘却 | 盤面が変われば `last_rejected` は `false` になり、古い失敗を持ち越さない |
| legal final output | 合法手を知らない Maru でも、Game が拒否した手は同じ盤面で選び直し、局は最後まで進む |

`inspect` の `last_rejected` 診断は、判定を記録する前の値を使う（#297 で修正。以前は記録の後の値を出していた）。
regression artifact は `official/tests/fixtures/obake_maru/behavior-artifact-001.json`（スキーマ `obake-maru-behavior-artifact-v1`）に置く。
seed 77 の 8x8 trace（40 手）、seed 2026 の 300 回の異なるマス数、seed 1〜1500 の reject memory の一致数（直前の手と 2 回目の手が同じ回数と、初見 engine の基準）を書く。テストは生成結果を fixture と一字一句比べ、差があれば生成結果を標準エラーに出して失敗する。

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

役割は `official/packages/obake_maru/metadata.json` の `character` に書く。role は `weak_character`、band gate は `random_neighborhood_below_kadoka`（[character-band-gate.md](character-band-gate.md)）、参照 AI は `kadoka.random` と `kadoka.obake_kadoka`、`legal_moves_used` は `false` とする。

participant の同一性は League が manifest と metadata の内容から作る（[ai-league.md](ai-league.md) の participant identity）。テストは両ファイルの fingerprint が形式どおりに作れることだけを確かめる。

テストは `official/tests/obake_maru_telemetry_tests.cpp`（`kadoka_obake_maru_telemetry_tests`）。

### 未完了（保留）

- League identity（完了）: 6 盤面・seed 9401 で `registry-add`（role `standard`、checkpoint `obake-maru-0`、manifest `official/packages/obake_maru/manifest.json`）を行い、participant `kadoka.obake_maru@0.1.0:b6:s9401:h1b4facf20f16b48b` を得た。同じ registry に `obake_kadoka`（seed 9402）と `random`（seed 9403）を登録し、`registry-run round_robin 6 2 9401` で自己対局 12 局を行った。`registry-check` は 3 件すべて利用可能と判定した。registry と対局記録はリポジトリへ入れない。
- League の対局記録へ telemetry を書き出すことは、この単位の範囲外（保留）。

## 10x10 の regression（#317）

10x10 の suite（[regression-10x10.md](regression-10x10.md)）で、固定 seed（4242）の振る舞い（16 局面 × 12 回）を `src/tests/fixtures/regression_10x10/obake_behavior_maru.json` に固定した。実測（256 対 × 総当たり）では、Maru の rating は Random から 80.9 の距離で Random 近傍の範囲（±120、暫定）に入り、diversity 0.9167、1 呼び出しあたりの不正な試行 0.632、投了率 0。Kadoka との直接対戦では Maru の方が上回る（Maru < Kadoka の順序は不合格）。
