# 安定石評価（stable evaluator: 確定石・角から連なる辺・推定安定石）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 反転しない石（確定石）と安定辺を評価し、exact に証明できた範囲と heuristic の推定を区別する（Issue #178）。偽陽性で不安定な石を安定扱いしないことを優先する。
- 状態: 角、角から同色で連なる辺、保守的な不動点による確定石、証明済みと推定の分離、石数差、正規化 score、設定の検査、診断は実装済み。#174 の共通 I/F と #177 の X/C 評価への接続は未接続。
- 最終確認日: 2026-12-20
- 関連文書: [終盤評価器（late evaluator）](late-evaluator.md)（同じ証明規則の既存の最小実装）、[中盤評価器](midgame-evaluator.md)、[偶数理論 / parity evaluator](parity-evaluator.md)。
- 範囲: `Board` が受け付ける任意の盤面サイズで、手番側から見た安定石の数・差・正規化 score と診断を純粋関数で出すこと。
- 対象外: 全線が埋まった石の証明（late と規則を揃えるため。false negative になりうる）、探索への接続、IAIEngine への接続、#174 の共通 I/F、#177 の角・X/C 評価、weight の最終値、#394 の正式な stable primitive。

## 入口と基本フロー

```text
盤面 + 手番側（side） + StableConfig
  -> validate_stable_config（不正なら std::invalid_argument）
  -> compute_proven_mask: 証明できる確定石の最小不動点
  -> compute_corner_edge_mask: 角から同色で連なる辺（角を含む）
  -> 証明済みでない空きでない石のうち、8 近傍がすべて埋まった石を推定（estimate_enabled の時だけ）
  -> マスごとに数え、証明済み・推定・角・辺の石数差を取る
  -> normalized_score = (proven * proven_diff + estimated * estimated_diff) / マス数 を [-1, 1] に収める
  -> stable_diagnostics: stable.* の診断
```

## 証明の規則（proven）

証明済みは「反転しないことを証明できた石」だけを指す。推定は含めない。

| 規則 | 内容 | 根拠 |
|------|------|------|
| 角 | 空きでない角は証明済み | 角は 4 本の線の各々で片側が盤外になる |
| 角から連なる辺 | 角から辺に沿って、角と同色が続く石は証明済み | 辺の石は辺に沿う方向にしか反転しない。角側の隣が確定石なので、連なりの全体が反転しない |
| 保守的な不動点 | 空きでない石は、4 本の線の各々で「片側が盤外」か「同色の確定石が隣」であれば証明済み。増えなくなるまで繰り返す | 隣の確定石は反転しないので、同じ線上で挟まれる石は作れない（帰納） |

角から連なる辺は、保守的な不動点の部分集合になる（テストで確認する）。

証明の例（8x8、上の辺。`B` は黒、`.` は空き、`W` は白）:

```text
BBBBW...  -> 黒の 4 石（角と連なる辺）は証明済み。白は隣が別色なので未証明
BBB.BBBB  -> 空きの両側の黒 7 石は、それぞれの角から証明済み
BW.B....  -> 角の黒だけ証明済み。白は隣が別色、右の黒は隣が空きなので未証明
```

## 推定の規則（estimated）

- 証明できず、空きでない石で、8 近傍がすべて埋まっている石を推定安定石とする。盤外は埋まっているとみなす。
- 推定は heuristic である。証明済みの数に入れない。`StableConfig::estimate_enabled` が false なら推定を行わない。
- 推定の重み（`StableWeights::estimated`、既定 0.25）は証明済み（既定 1.0）より小さくする。

## 数値と score

| 項目 | 意味 | 確からしさ |
|------|------|------------|
| `proven_diff` | 証明済みの石数差（手番側 - 相手側） | 証明（exact） |
| `estimated_diff` | 推定安定石の石数差（手番側 - 相手側） | 推定（heuristic） |
| `corner_diff` | 角の石数差 | 証明 |
| `edge_diff` | 角から連なる辺の石数差（角を除く） | 証明 |
| `normalized_score` | `(proven * proven_diff + estimated * estimated_diff) / (盤のマス数)` を [-1, 1] に収めた値 | 証明と推定が混ざる |

- score は手番側から見た値で、大きいほど手番側に有利。
- 盤のマス数で割るため、盤のサイズが違っても同じ規模の差を比べられる。
- 証明済みの差だけを使いたい時は `estimate_enabled = false` にする。

## 設定

| 項目 | 既定値 | 規則 |
|------|--------|------|
| `profile_id` | `stable_v1` | 英数字と `_ . -` のみ。空は不可 |
| `profile_version` | 1 | 1 以上 |
| `estimate_enabled` | true | 推定を数えるか |
| `weights.proven` | 1.0 | 有限・0 以上 |
| `weights.estimated` | 0.25 | 有限・0 以上 |

不正な設定は `std::invalid_argument` にする（fail closed）。

## 診断

`stable_diagnostics` は次の順でキーを返す。

1. `stable.proven_diff`
2. `stable.estimated_diff`
3. `stable.corner_diff`
4. `stable.edge_diff`
5. `stable.components`（`proven:exact_proof,estimated:heuristic`）
6. `stable.normalized_score`（小数点以下 6 桁）

## 既存の評価器との関係

- `late::count_proven_stable`（`src/kadoka_othello/late_evaluator.cpp`）と同じ証明規則を使う。テストで 8x8 の 300 局面について証明済みの石数が一致することを確かめる。
- 既存の late は本モジュールに差し替えない。#394 の正式な stable primitive が入った時に、両者を同じ実装へ寄せる。
- 全線が埋まった石の証明は含めない。含めると late と結果がずれるため、差し替えの時に一緒に検討する。

## evaluator_core への接続（Issue #178）

`make_stable_feature`（[共通基盤](evaluator-core.md)）が本評価を `IEvalFeature` として返す。識別子は `stable`、版は `profile_version`（既定 1）。`normalized` は `normalized_score`（[-1, 1]）、`raw` は証明済みの石数差（`proven_diff`）。推定安定石は raw に入らず、normalized に重み付きで入るため、診断では証明済みと推定を分けて読める。

- テスト: `kadoka_evaluator_features_tests`。角から連なる辺を証明済みとして数える（raw 3）、隣が空いた辺は数えない（偽陽性の抑制）、無効な成分の寄与 0、色反転で符号が反転、転置対称、6x6・8x8・10x10 の初期局面。
- 診断: `breakdown_diagnostics` が `evalcore.feature.stable` を出す（共通基盤の汎用経路）。

## 性能

`analyze_stable` を、乱数で作った盤面（空き・黒・白を同じ確率で置いた局面）に 20,000 回適用して平均を取った。計測は `-O2 -DNDEBUG` でビルドした一時プログラムで行い、リポジトリには含めない。

| 盤面 | 1 回あたりの平均 |
|------|------------------|
| 6x6 | 約 3.2 µs |
| 8x8 | 約 3.9 µs |
| 10x10 | 約 7.2 µs |

証明の不動点は最悪で盤面のマス数に比例した反復が起きうるが、この規模では 1 候補あたりの計算として十分小さい。late の `count_proven_stable` との速度比較は行っていない。

## テスト

テストは `src/tests/stable_evaluator_tests.cpp`（`kadoka_stable_evaluator_tests`）にあり、合成の局面だけを使う。

| テスト | 検査する内容 |
|--------|--------------|
| corner_chain_is_proven_and_gap_stops_it | 角から連なる辺だけが証明され、途切れた先は証明されない |
| fully_stable_edge_counts_every_disc | 同色で埋まった辺は全石が証明される |
| apparent_edge_disc_is_not_stable | 辺にあるように見えても隣が空きや別色なら確定しない |
| both_corners_stabilize_independently | 両端の角からそれぞれ連なる石が、間の空きで分けられていても証明される |
| symmetry_preserves_counts | 盤面の 8 通りの対称変換で石数が変わらない |
| color_inversion_flips_sign | 色の反転と手番の入れ替えで差の符号だけが反転する |
| three_board_sizes | 6・8・10 のマス数で規則が同じに働き、score がマス数で正規化される |
| estimated_is_separate_from_proven | 推定は証明済みに入らず、推定を止めると数えない |
| matches_late_proven_primitive | late の確定石と一致し、角から連なる辺は証明済みの部分集合 |
| config_validation_fails_closed | 不正な設定は例外になる |
| diagnostics_keys_and_values | 診断のキーの順と score の書式 |

## 判断記録

| 判断 | 理由 |
|------|------|
| 証明は late と同じ不動点に揃え、全線が埋まった規則は入れない | 2 つの評価器で結果をずらさないため。false negative は許容し、false positive を作らない方針を優先する |
| 推定は 8 近傍が埋まった石に限る | 証明できない石を heuristic として分け、重みを小さくするため |
| score は盤のマス数で割る | 盤のサイズが違っても比べられるようにするため |
| #174 の共通 I/F は待たず、既存の `AIDiagnostic` を使う | #174 が未実装のため。共通 I/F が入った時に診断の登録方法を移す |

## 未解決事項

- #174 の共通 evaluator I/F、feature ID、weight schema への登録（未実装のため）。
- #177 の角・X/C 評価との重複整理（角の扱いが重なる）。
- 全線が埋まった石の証明を入れるかどうか（late と同時に判断する）。
- 探索や IAIEngine への接続（対象外）。
