# 非学習 Evaluator の共通基盤（feature I/F・phase・weight schema・score breakdown）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 手書きの評価 feature が共通に使う基盤を固定する（Issue #174）。feature の I/F、phase の検出と weight の補間、盤面サイズ別の profile、interaction、設定の検査と round-trip、版と hash、候補ごとの score 内訳を定める。
- 状態: 実装済み（`src/kadoka_othello/evaluator_core.{hpp,cpp}`、テスト `kadoka_evaluator_core_tests`）。既存の評価器（midgame・parity・late・edge-corner・tempo・stable）の振る舞いは変えていない。安定石評価だけ adapter（`make_stable_feature`）を用意し、他は `FunctionFeature` で包めば接続できる。個別 feature の接続は各 feature の Issue で行う。
- 最終確認日: 2026-12-23
- 関連文書: [安定石評価](stable-evaluator.md)、[Phase Profile](phase-profile.md)、[中盤評価器](midgame-evaluator.md)、[偶数理論](parity-evaluator.md)、[終盤評価器](late-evaluator.md)、[隅・X/C・辺の評価器](edge-corner-evaluator.md)、[tempo・石差の評価器](tempo-disc-evaluator.md)。
- 範囲: 任意の偶数盤面サイズ（4〜32）。runtime は人間が書いた設定だけを読む。
- 対象外: 個別の棋理 feature の中身、weight の最終値、探索・IAIEngine への接続、[Phase Profile](phase-profile.md) の論理 phase（OPENING など）との統合（検出器の I/F に載せるのは後続）。

## 非学習の制約

runtime は checkpoint・Dataset・学習済み parameter・optimizer の出力・NN/NNUE・学習した pattern table を要求しない。入力は盤面・視点・設定の文字列だけで、`evaluator_core` は model や dataset の header を include しない（テスト `no_learned_dependency` が include 行を検査する）。

## 基本フロー

```text
EvaluatorConfig（人間が書く設定） -> 検査（validate）-> Evaluator を構築（feature 実装・版・検出器を照合）
盤面 + side -> 盤面サイズの profile を選ぶ -> phase 検出器で座標を得る
  -> feature ごとに weight を隣接 knot の線形補間で求める
  -> 有効な feature の値（raw / normalized）を求める
  -> 寄与 = weight * normalized、interaction の寄与 = weight * normalized_a * normalized_b
  -> total = 全寄与の総和 -> ScoreBreakdown
```

## 数値の契約

| 項目 | 決めたこと |
| --- | --- |
| score の視点 | 常に `side`（評価する手番側）から見た値。正なら side が有利。固定色が要る時は `to_fixed_color_score` で変換する |
| 正規化 | feature の `normalized` は有限で `[-1, 1]`。範囲外・NaN・Inf は評価を失敗させる（`std::runtime_error`） |
| weight・設定 | NaN・Inf は設定の検査で拒否する（`std::invalid_argument`） |
| 総和 | `total` は features（config の順）→ interactions（profile の順）に足した値。`breakdown_total_matches` はビット単位で一致を確かめる |
| 無効な feature | `enabled=false` なら評価も weight も使わず、寄与・weight・値は 0。その feature を使う interaction の寄与も 0。実装が無くても構築できる |
| 盤面サイズ | `board_size` が一致する profile だけを使う。無ければ `std::invalid_argument`（他サイズへ流用しない） |
| 決定性 | 評価器は状態を持たない。同じ設定・盤面・視点なら同じ内訳になる |
| 色反転 | 盤面の色と視点を同時に入れ替えると score は同じになる |

## 設定（weight schema）

`EvaluatorConfig` の項目:

| 項目 | 意味 |
| --- | --- |
| `schema_version` | 設定の schema 版（現在 1）。違えば拒否 |
| `evaluator_id` / `evaluator_revision` | 評価器の識別子と版（weight の意味を変えたら revision を上げる） |
| `phase_detector` | 使う phase 検出器の識別子（標準は `empties`）。実装の `id()` と一致しなければ構築できない |
| `features` | feature の宣言 `{id, version, enabled}`。id の昇順・重複なし。実装の版が違えば `unknown feature version` として拒否 |
| `profiles` | 盤面サイズ別の profile。`board_size` の昇順・重複なし |

`BoardProfile`:

- `knots`: phase の座標（標準は空きマス数）の昇順の weight 表。各行は宣言した全 feature の weight を持ち、未知の feature を含まない。
- `interactions`: `{id, feature_a, feature_b, weight}`。寄与は `weight * normalized_a * normalized_b`。weight は phase で変えない（固定）。

### phase の補間

隣り合う 2 つの knot の間は線形補間する。範囲外は端の knot の値に丸める。knot の位置で値が連続するため、phase 境界で weight が飛ばない。phase 検出器は `IPhaseDetector`（`id()` と `position()`）で、標準の `EmptiesPhaseDetector` は空きマス数を返す。

### 正規形の文字列・版・hash

`evaluator_config_to_text` は行ごとに固定の順序で書く（数値は 17 桁で round-trip できる）。`evaluator_config_from_text` は読んだ後に必ず検査する。

```text
kadoka-evaluator-config 1
evaluator_id synthetic
evaluator_revision 1
phase_detector empties
feature disc 1 1
profile 8
knot 0 disc=2 mobility=0
interaction disc-x-mobility disc mobility 0.5
```

- `config_hash` は正規形の SHA-256（`sha256:<64桁>`）。
- `evaluator_version` は `evalcore/<schema>:<evaluator_id>:r<revision>`。
- 内訳（`ScoreBreakdown`）に `evaluator_version` と `config_hash` を入れるため、結果から設定を特定できる。

## feature I/F

`IEvalFeature` は `id()`・`version()`・`evaluate(EvaluationContext)` を持つ純粋関数の I/F である。`EvaluationContext` は盤面・視点・盤面サイズ・空きマス数を持つ。既存の評価器は次のどちらかで接続する。

- `FunctionFeature`: 関数（`FeatureValue(const EvaluationContext&)`）を包む。
- 専用 adapter: 例として `make_stable_feature`（[安定石評価](stable-evaluator.md)の正規化 score を `normalized`、証明済みの石数差を `raw` にする。既存の評価値は変えない）。

## score breakdown と診断

- `Evaluator::evaluate(board, side)` は `ScoreBreakdown`（feature ごとの `raw`・`normalized`・`weight`・`contribution`、interaction ごとの `value`・`contribution`、`total`、`phase_position`）を返す。
- `Evaluator::evaluate_candidates(board, side)` は合法手ごとに、着手後の盤面を着手した側の視点で評価した内訳を返す。
- `breakdown_diagnostics` は `evalcore.version`・`evalcore.config_hash`・`evalcore.feature.<id>`・`evalcore.interaction.<id>`・`evalcore.total` などの診断を返す。

## 設計判断の記録

- 設定は JSON ではなく行形式の正規形にした。理由: 外部の parser に依存せず、hash の元になる文字列と round-trip を同じ関数で保証できるため。
- interaction の weight は phase で変えない。理由: 最初は feature の weight だけを phase で動かし、交互作用は固定にして調整の自由度を抑えるため（必要になったら後続で拡張する）。
- 正規化の範囲外を丸めずに拒否する。理由: feature の不具合を隠さず、score の比較可能性を守るため。

## テスト

`kadoka_evaluator_core_tests`（合成の局面のみ）: config round-trip、不正な設定（NaN・Inf・欠落・重複・未知の feature）、feature の欠落と版の不一致、6x6 / 8x8 / 10x10 の profile、phase 補間と連続性、component の総和、色反転、決定性、無効 feature、候補ごとの内訳、stable adapter、診断、非学習の依存検査。

## feature adapter の一覧（evaluator_features）

既存の評価部品を `IEvalFeature` に載せる adapter は `src/kadoka_othello/evaluator_features.{hpp,cpp}` にまとめる。値は手番側の視点、正規化値は [-1, 1]。

| 識別子 | 由来 | 状態 |
| --- | --- | --- |
| `mobility`・`potential_mobility`・`pass_pressure` | [mobility 評価](mobility-features.md) | 実装済み（Issue #175） |
| `frontier`・`frontier_ratio`・`exposure` | [前線石・露出の評価](frontier-features.md) | 実装済み（Issue #176） |
| `corner`・`corner_access`・`xc_risk`・`edge` | [隅・X/C・辺の評価器](edge-corner-evaluator.md) | 実装済み（Issue #177） |
| `stable` | [安定石評価](stable-evaluator.md) | 接続済み（`make_stable_feature`。Issue #174 で接続、テストを Issue #178 で追加） |
| `region_parity`・`empty_parity`・`late_disc` | [tempo・石差の評価器](tempo-disc-evaluator.md) | 実装済み（Issue #179） |

## 完了条件の状況（Issue #174）

実装済み。個別 feature の接続は各 feature の Issue で行う。

手書き feature を 1 つの weight schema（`handwritten_v1`）へ接続した設定と検査は [手書き評価の weight schema](handwritten-evaluator.md) に定める（Issue #92）。
