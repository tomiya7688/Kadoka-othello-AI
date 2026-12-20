# handcrafted feature の ablation runner と比較 report

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 手書き評価 feature（handcrafted feature）が盤面の score にどれだけ寄与しているかを、feature と interaction を 1 つずつ無効化して比べられるようにする（Issue #188）。
- 状態: 一部実装済み（`src/kadoka_othello/feature_ablation.{hpp,cpp}`、テスト `kadoka_feature_ablation_tests`）。盤面上の score の差と符号変化を集計する。対局（League・Glicko・勝敗）、局面精度・blunder・latency の本格的な計測、CI・定期実行からの呼び出しは後続の作業。
- 最終確認日: 2026-12-20
- 関連文書: [非学習 Evaluator の共通基盤](evaluator-core.md)、[安定石評価](stable-evaluator.md)、[mobility 評価](mobility-features.md)、[隅・X/C・辺の評価器](edge-corner-evaluator.md)、[偶数理論](parity-evaluator.md)、[tempo・石差の評価器](tempo-disc-evaluator.md)。
- 範囲: 盤面サイズ 6・8・10（任意の偶数サイズも条件で指定できる）。盤面と手番だけから決定的に評価する。学習済みの値・棋譜・Dataset は読まない。
- 対象外: 対局の実行、League/Glicko 差、勝ち負け・引き分け、opening/mid/end の区分別の勝率、benchmark fixture の正解率、major blunder、nodes/sec、CI への組み込み、feature の採否の最終決定（この runner は根拠の数値を出す）。

## 基本フロー

```text
AblationOptions（盤面サイズ・seed・対局数・局面数）
  -> 局面集合を決定的に作る（合法手を乱数で選ぶ対局を進め、手数の等間隔の位置で局面を取る）
  -> baseline 設定と設定の一覧（feature_off・interaction_off・任意で feature_only）を作る
  -> 設定ごとに Evaluator を作り、各局面を両方の手番視点で評価する
  -> baseline からの total の差・符号変化・対象の寄与を盤面サイズ別に集計する
  -> AblationReport -> JSON（機械可読）または表の文字列（人間用）
```

## 評価対象の feature

既存の feature 実装を `evalcore::IEvalFeature` に接続する。盤面と手番だけから値を求める。候補手単位の評価（`evaluate_midgame_candidate` など）は、この runner の盤面単位の I/F に載らないため含めない。

| feature | 使う既存の部品 | 値（手番視点） | 制約 |
| --- | --- | --- | --- |
| `mobility` | `mobility::position_mobility` | 着手可能数の差（正規化済み） | 全サイズ |
| `stable` | `evalcore::make_stable_feature`（安定石評価） | 安定石の正規化 score | 全サイズ |
| `edge_corner` | `edge_corner::classify_edge_square` | 隅の所有差 / 4 | 8x8 のみ。他のサイズは 0 |
| `parity` | `region::decompose_empty_regions` | （偶数領域数 - 奇数領域数）/ 領域数 | 手番に依存しない簡易版。8x8 のみ。他のサイズは 0 |
| `tempo_disc` | 石数 | （手番側の石数 - 相手の石数）/ マス数 | 石差の成分だけ。tempo 成分は含めない |
| `mobility-x-stable`（interaction） | 上の mobility と stable の積 | `weight * mobility * stable` | 片方が無効なら 0 |

`midgame` は候補手単位の評価のため、この runner の対象外とする。

## 設定と hash

- baseline は `build_handcrafted_baseline_config` が作る。`evaluator_id` は `handcrafted_baseline`、revision は 1。
- 盤面サイズ 6・8・10 の profile を持つ。knot は空きマス数 0（終盤）・面積の半分・面積（序盤）の 3 行。weight は手書きの固定値で、最適化していない。
- 設定の hash は `evaluator_config_hash`（正規形の SHA-256）を使う。報告には baseline と各設定の hash を残すため、同じ条件の再実行で設定の違いを追える。

### 設定の種類

| kind | 作り方 | 目的 |
| --- | --- | --- |
| `baseline` | 既定の設定 | 比較の基準 |
| `feature_off` | 1 つの feature を `enabled=false` にする | feature の寄与を外す（one-feature-off） |
| `interaction_off` | 1 つの interaction を取り除く | interaction の寄与を外す |
| `feature_only` | 1 つの feature だけ有効にし、interaction を除く（任意） | 単独の寄与を見る（one-feature-only） |

## 局面集合と再現性

- 局面は `seed`・盤面サイズ・対局番号から決まる splitmix64 の乱数で作る。同じ条件なら同じ局面集合になる。
- 対局は初期盤面から合法手を乱数で選んで進める。着手できない側は手番を渡し、両者とも着手できなければ終える。
- 局面は手数が「面積 × k / (局面数 + 1)」の位置で取る（k は 1 から局面数）。
- 1 局面は両方の手番（黒・白）の視点で評価し、対（ペア）として集計する。これを色の対応（paired color）とする。
- 同じ条件・同じ設定なら、JSON の内容は実行のたびに同じになる。ただし `latency_us_per_eval` は環境依存のため、既定では出さない（`include_timing` を真にした時だけ出す）。

## 集計と判定

- `mean_abs_delta`: baseline との total の差の絶対値の平均。
- `sign_flip_rate`: baseline と total の符号（正・負・0）が変わった割合。
- `mean_abs_target_contribution`: baseline における対象の寄与の絶対値の平均。
- `max_abs_target_in_variant`: 設定での対象の寄与の絶対値の最大。`feature_off` では必ず 0 になる。
- `verdict`: `feature_off`・`interaction_off` だけ判定する。全局面で差が 0 なら `no_effect`、1 つでも差があれば `affects_score`。`baseline`・`feature_only` は `none`。

判定は採否の根拠の材料である。採否（残す・外す・weight を変える）は、この report を見た人が決める。runner は採否を自動で決めない。

## 検証（fail closed）

- 各内訳で `breakdown_total_matches` を確かめる。崩れていれば例外にする。
- `feature_off` の対象の寄与が 0 でなければ例外にする（無効化が効いていない）。
- 条件（盤面サイズ・局面数・対局数）と設定（検査は `validate_evaluator_config`）が不正なら例外にする。

## 出力

- JSON（`ablation_report_to_json`）: `schema_version`・`evaluator_version`・`baseline_config_hash`・`options`・`position_count`・`variants`（名前・種類・対象・hash・平均差・符号変化・判定・盤面サイズ別の値）。キーの順は固定する。
- 表（`ablation_report_to_text`）: 設定ごとの平均差・符号変化率・判定を並べる。人が読むための出力で、比較には JSON を使う。

## 設計判断の記録

- 対局ではなく盤面上の score の差で比べる。対局は時間と計算資源を大きく使い、この段階では feature の寄与の方向と大きさを見るだけで足りるため。対局の比較は後続の作業にする。
- feature 実装は既存の部品を使い、コピーしない。ただし candidate 単位の部品（midgame）と、8x8 専用の部品の扱いは上の表のとおりにする。
- weight の最終値は決めない。runner は手書きの baseline を比べる道具であり、最適な weight を探す仕組みではない。
- 無効化は設定の `enabled` と interaction の削除で行う。コードを分岐させない。

## テスト

テスト `kadoka_feature_ablation_tests`（`src/tests/feature_ablation_tests.cpp`）が次を確かめる。

- baseline の hash が決定的であり、variant の数と名前が一意である（baseline 1・feature_off 5・interaction_off 1・feature_only 5）。
- 同じ条件で局面集合が同じになり、seed を変えると変わる。
- 無効化した feature の寄与が 0 になり、total が他の寄与の総和と一致する。
- 合成の feature（一定値 0.5）で、weight 2 の寄与の差が 1.0、weight 0 の差が 0 になる（判定 `no_effect`）。
- 同じ条件の JSON・表の出力が同じになり、timing は既定で含まれない。
- 盤面サイズ 6・8・10 の 3 つが集計される。
- 不正な条件（空・奇数・重複したサイズ、対局数 0、局面数 0 または 9 超）が拒否される。

## 完了条件の状況（Issue #188）

| 項目 | 状態 |
| --- | --- |
| batch ablation（feature を 1 つずつ無効化して一括で評価する） | 実装済み（盤面の score の差。対局は未実施） |
| reproducible config set（再現できる設定の集合） | 実装済み（hash 付きの設定一覧） |
| machine-readable result（機械可読な結果） | 実装済み（JSON） |
| human-readable summary（人間向けの要約） | 実装済み（表の文字列） |
| 3 board size（6・8・10） | 実装済み |
| CI / scheduled benchmark から呼べる | 未了（関数は呼べるが、CLI と CI への組み込みは後続） |
| feature 採否根拠を残せる | 一部（mean_abs_delta・符号変化・判定。League/Glicko 差と勝敗は未実施） |
| League/Glicko 差・勝敗・opening/mid/end の区分 | 未了（対局の実行が必要。後続） |
| benchmark fixture 正解率・major blunder・nodes/sec | 未了（後続） |
