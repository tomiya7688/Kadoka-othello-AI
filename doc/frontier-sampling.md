# frontier 優先サンプリングと専門 Dataset Recipe

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 特定定石 AI（#15）が相手に押し付けた局面分布の境界（Book を最初に外れた局面の周辺）へ、学習データを優先して割り当てる（Issue #67）。
- 状態: 合成の観測だけで動く部品を実装済み（`src/kadoka_othello/frontier_sampler.{hpp,cpp}`、テスト `kadoka_frontier_sampler_tests`）。対局記録から観測を作る経路、派生 Dataset の種類、優先度・route quota・anchor の下限を持つ選択、対称形と分割の跨がりの監査、model metadata への Recipe と元 Dataset の版の記録を含む。学習器の本体、実データの抽出、学習の実行は未実装。
- 最終確認日: 2026-12-25
- 関連文書: [特定定石 book の対局中の滞在・離脱の計測](book-session-telemetry.md)（入力の記録）、[Fallback 学習の Recipe と分割](specialized-opening-pipeline.md)（#288 の分割と metadata の土台）、[Dataset Pool](dataset-pool.md)、[Position Identity](position-identity.md)（正準局面キー）。
- 範囲: 合成の観測から、派生 Dataset・優先サンプル・監査・metadata までを決定的に作る。
- 対象外: 学習データ・人間の定石・実戦データの利用（リポジトリに入れない）、relabel の実行、学習器の実装、benchmark の実測。

## 設計原則

全盤面を広く学ぶのではなく、Book から外れた局面の分布へ計算資源を寄せる。頻度は優先順位の 1 つであり、安全の基準（#68・#480・#70）とは独立に判定する。そのため、優先度は単一の固定スコアに潰さず、生の要因を観測に残したまま Recipe の重みで合成する。

## 入力: 観測（FrontierObservation）

1 件の frontier 局面の観測で、次の生の要因を値のまま持つ。

| 要因 | 項目 | 意味 |
| --- | --- | --- |
| 頻度 | `encounter_count` | 対局で遭遇した回数 |
| 不確実性 | `uncertainty` | 1 - confidence（0〜1） |
| 不一致 | `disagreement` | engine 間の不一致の割合（0〜1） |
| 離脱後の悪化 | `post_exit_loss` | Book 離脱後の評価の悪化量（0 以上） |
| 新規性 | `duplicate_count` | 同じ局面の重複数（新規性は 1 / 重複数） |
| 相手の強さ | `opponent_strength` | 記録のみ。優先度には使わない |

識別子として `frontier_group_id`（最初の離脱局面とその子孫を束ねる）、`canonical_key`（正準局面キー）、`route_id`、`dataset_id` を持つ。

対局の記録（`BookSessionState`）からは `observations_from_book_sessions()` で、局面キーと route の組ごとの最初の離脱の観測を作る。記録には離脱後の手数と評価が無いので、`plies_after_exit`・`uncertainty`・`disagreement` は呼び出し側が後から埋める。

## 派生 Dataset

`derive_dataset()` が観測の一覧から、次の 6 種類を作る。

| Dataset 名 | 入る観測 | 学習グループ |
| --- | --- | --- |
| `book_frontier_first_exit` | 最初の離脱局面 | FrontierDistance0 |
| `book_frontier_near_1_2ply` | 離脱後 1〜2 手 | PostExit |
| `book_frontier_high_frequency` | 遭遇回数が `high_frequency_min_count` 以上 | HighFrequencyFrontier |
| `book_frontier_uncertain` | 不確実性か不一致が `uncertain_threshold` 以上 | HardCase |
| `book_on_route_audit` | Book 内の局面（監査用。学習に使わない） | 変えない |
| `global_fallback_anchor` | GlobalAnchor の観測（局所特化で通常局面を壊さないための基準） | GlobalAnchor |

## 優先度と選択（Recipe）

`frontier_priority()` は次の式で優先度を求める。重みは `FrontierRecipe` に持つ。

```
priority = w_freq * log1p(encounter_count) + w_unc * uncertainty + w_dis * disagreement
         + w_loss * post_exit_loss + w_novelty / duplicate_count
```

`select_frontier_samples()` は次の順に選ぶ。

1. 優先度の高い順（同点は正準局面キー・グループ・route・dataset の昇順）に並べ、同じ `canonical_key` は 1 件だけ残す。route が違っても同じ正準局面は重複とみなす。
2. anchor 枠 = ceil(`sample_budget` × `anchor_percent` / 100) を、GlobalAnchor の候補から優先度順に取る。候補が足りなければ例外にする（黙って 0 にしない）。
3. frontier 枠 = `sample_budget` − anchor 枠。`route_quota_percent` の route ごとに、floor(frontier 枠 × quota / 100) 件までを優先度順に取る。route 名の順に決定的に行う。quota の合計は 100 以下。
4. 残りの frontier 枠は、route によらず優先度順に埋める。候補が足りない分は `frontier_shortfall` に数える（0 が正常）。
5. 選んだものを `sample_id`（正準局面キー）の昇順に並べる。入力の順序には依らない。

選んだサンプルは `fallback_recipe::FallbackSample` として返す。`sample_weight` は 1 に固定する。学習時の重みは group の重みを使う側で決める。

## 分割と監査

- 分割（同じ `frontier_group_id` を train・validation・holdout に跨がせない）は、#288 の `fallback_recipe::split_fallback_samples()` をそのまま使う。
- `audit_split_overlap()` が train・validation・route holdout・benchmark の間で、`frontier_group_id` と `board_key`（正準局面キー）の跨がりを検出する。`OverlapAudit::clean()` が真でない時は学習に使わない。

## model metadata

`make_frontier_model_metadata()` は `fallback_recipe::make_model_metadata()` の結果（book の checksum・Recipe の識別子と版・seed など）に、次の 2 つを加える。

- `frontier_recipe_hash`: Recipe の全項目（route quota を含む）の sha256。重みや quota を変えると変わる。
- `source_dataset_versions`: 元にした派生 Dataset・記録の版の一覧。

## 検証

- テスト: `src/tests/frontier_sampler_tests.cpp`（合成の観測だけを使う。学習データは使わない）。派生 Dataset の選び分け、重み変更による優先順位の変化、route quota、anchor の下限と例外、shortfall、正準局面キーの重複除去、入力順序に依らない選択、不正入力の拒否、対局記録からの集計、跨がりの監査、metadata の hash を確かめる。

## 未了

- 対局記録の大量の集計（実データ）と、離脱後の手数・評価を入れる経路（relabel 結果との結合）。
- 学習器本体と、その実行。
- 専門 Dataset を Dataset Pool（#4）へ登録する経路。
