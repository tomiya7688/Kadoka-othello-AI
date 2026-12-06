# Obake Kadoka AI

## Package

Obake KadokaはKadoka-native character modelのreference package。

```text
src/packages/obake_kadoka/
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

`src/tests/obake_kadoka_behavior_tests.cpp`（`kadoka_obake_kadoka_behavior_tests`）で、Kadoka の振る舞いを 6・8・10 の盤面ごとに固定する。

| 項目 | 確かめること |
| --- | --- |
| fixed-seed replay | 同じ seed（4242）の 12 回の trace は一致し、別 seed の trace とは少なくとも 1 手で異なる |
| 空マスだけを選ぶ | 試行はすべて空マスで、`legal_moves_used` は `false`（合法性は見ない） |
| illegal-attempt の意味論 | 初回の推定 reject 数は 0。同じ盤面が続くと、2 回目以降の推定 reject 数は 1 以上になる |

regression artifact は `src/tests/fixtures/obake_kadoka/behavior-artifact-001.json`（スキーマ `obake-kadoka-behavior-artifact-v1`）に置く。盤面ごとの trace（行・列）と推定 reject 数の列を書く。テストは生成結果を fixture と一字一句比べ、差があれば生成結果を標準エラーに出して失敗する。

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
