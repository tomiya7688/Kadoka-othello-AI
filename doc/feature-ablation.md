# handcrafted feature の ablation runner と比較 report

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 手書き評価 feature（handcrafted feature）が盤面の score にどれだけ寄与しているかを、feature と interaction を 1 つずつ無効化して比べられるようにする（Issue #188）。
- 状態: 実装済み（`src/kadoka_othello/feature_ablation.{hpp,cpp}`、テスト `kadoka_feature_ablation_tests`、CLI `kadoka_feature_ablation_tool`）。盤面上の score の差と符号変化を集計し、採否の根拠を JSON と Markdown で残す。CI・定期実行からは CLI を呼ぶ（手順は後述）。結果を固定の baseline として保存し、今回の結果と比べる仕組みを持つ（Issue #94、後述）。
- 最終確認日: 2026-12-23
- 関連文書: [非学習 Evaluator の共通基盤](evaluator-core.md)、[安定石評価](stable-evaluator.md)、[mobility 評価](mobility-features.md)、[隅・X/C・辺の評価器](edge-corner-evaluator.md)、[偶数理論](parity-evaluator.md)、[tempo・石差の評価器](tempo-disc-evaluator.md)。
- 範囲: 盤面サイズ 6・8・10（任意の偶数サイズも条件で指定できる）。盤面と手番だけから決定的に評価する。学習済みの値・棋譜・Dataset は読まない。
- 対象外: 対局の実行、League/Glicko 差、勝ち負け・引き分け、opening/mid/end の区分別の勝率、benchmark fixture の正解率、major blunder、nodes/sec、feature の採否の最終決定（この runner は根拠の数値と区分を出す。採否は人が決める）。

## 基本フロー

```text
AblationOptions（盤面サイズ・seed・対局数・局面数）
  -> 局面集合を決定的に作る（合法手を乱数で選ぶ対局を進め、手数の等間隔の位置で局面を取る）
  -> baseline 設定と設定の一覧（feature_off・interaction_off・任意で feature_only）を作る
  -> 設定ごとに Evaluator を作り、各局面を両方の手番視点で評価する
  -> baseline からの total の差・符号変化・対象の寄与を盤面サイズ別に集計する
  -> EvidenceThresholds で採否の根拠の区分（evidence）を付ける
  -> AblationReport -> JSON（機械可読）・Markdown 要約（人間用）・表の文字列（人間用）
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
- 同じ条件・同じ設定なら、JSON の内容は実行のたびに同じになる。ただし `latency_us_per_eval` は環境依存のため、既定では出さない（`include_timing` を真にした時だけ出す）。CLI は timing を出さない。

## 集計と判定

- `mean_abs_delta`: baseline との total の差の絶対値の平均。
- `sign_flip_rate`: baseline と total の符号（正・負・0）が変わった割合。
- `mean_abs_target_contribution`: baseline における対象の寄与の絶対値の平均。
- `max_abs_target_in_variant`: 設定での対象の寄与の絶対値の最大。`feature_off` では必ず 0 になる。
- `verdict`: `feature_off`・`interaction_off` だけ判定する。全局面で差が 0 なら `no_effect`、1 つでも差があれば `affects_score`。`baseline`・`feature_only` は `none`。

### 採否の根拠の区分（evidence）

`apply_evidence_thresholds` が、`feature_off`・`interaction_off` の各設定に区分を付ける。

- `material`: `mean_abs_delta >= min_mean_abs_delta` または `sign_flip_rate >= min_sign_flip_rate`。
- `negligible`: 上の両方を満たさない（閾値未満）。効果が 0 の設定もここに入る。
- `none`: `baseline`・`feature_only` には付けない。
- 境界は「閾値と等しければ material」。閾値は 0 より大きく有限であること（`min_sign_flip_rate` は 1 以下）。0 や NaN は `std::invalid_argument` にする。
- 既定値（`EvidenceThresholds`）: `min_mean_abs_delta = 0.001`、`min_sign_flip_rate = 0.01`。
  - 平均の絶対差 0.001 は、この評価器の total（局面の score の単位）の大きさに対して小さな値として置いた暫定の既定値である。校正はしていない。
  - 符号変化の割合 0.01 は、局面の 1% 以上で評価の正負が入れ替わるかを見る基準として置いた暫定の既定値である。
  - どちらも採否の根拠を粗く分けるための出発点であり、閾値を変える時は CLI の引数で指定し、結果と一緒に記録する。
- `verdict` と `evidence` は別の情報である。`verdict` は「差があるか」、`evidence` は「閾値を超える大きさか」を示す。

判定は採否の根拠の材料である。採否（残す・外す・weight を変える）は、この report を見た人が決める。runner と CLI は採否を自動で決めない。

## 検証（fail closed）

- 各内訳で `breakdown_total_matches` を確かめる。崩れていれば例外にする。
- `feature_off` の対象の寄与が 0 でなければ例外にする（無効化が効いていない）。
- 条件（盤面サイズ・局面数・対局数）と設定（検査は `validate_evaluator_config`）、閾値が不正なら例外にする。

## 出力

- JSON（`ablation_report_to_json`）: `schema_version`・`evaluator_version`・`baseline_config_hash`・`options`・`position_count`・`thresholds`（閾値）・`variants`（名前・種類・対象・hash・平均差・符号変化・判定・`evidence`・盤面サイズ別の値）。キーの順は固定する。`schema_version` は 1 のまま。`thresholds` と `evidence` は後から足した項目で、既存のキーの意味は変えない。
- Markdown 要約（`ablation_report_to_markdown`）: 条件・baseline の hash・閾値を先頭に書き、設定ごとに全体と盤面サイズ別の平均差・符号変化率・verdict・evidence を表にする。末尾に「evidence は根拠の区分で、採否ではない」と書く。採否の記録は、この要約に人が追記する。
- 表（`ablation_report_to_text`）: 設定ごとの平均差・符号変化率・判定を並べる。人が読むための出力で、比較には JSON を使う。

## CI・定期実行からの呼び出し

CLI `kadoka_feature_ablation_tool`（ソース `src/tools/feature_ablation_tool.cpp`、CMake の target 名 `kadoka_feature_ablation_tool`）を、既定の条件（盤面サイズ 6・8・10、seed 1、対局 4 / サイズ、局面 4 / 対局、feature_only なし）で実行する。外部データは読まず、実行は 1 秒未満で終わる。

手順:

1. CMake の Release で build し、target `kadoka_feature_ablation_tool` を作る。
2. build 先で次を実行する。

   ```text
   ./kadoka_feature_ablation_tool --out <出力先>/feature-ablation.json --summary <出力先>/feature-ablation.md
   ```

3. 終了コードで判定する。

| 終了コード | 意味 |
| --- | --- |
| 0 | 成功。JSON と Markdown を書いた |
| 1 | 実行時の失敗（内訳の整合が崩れた、無効化した feature に寄与が残った、出力先に書けなかった） |
| 2 | 引数の誤り（未知の引数、値の無い引数、閾値・tolerance が範囲外） |
| 3 | `--compare` で固定 baseline と一致しない（差の一覧は標準エラーに出る） |

引数:

| 引数 | 既定 | 意味 |
| --- | --- | --- |
| `--out <path>` | 標準出力 | JSON の出力先 |
| `--summary <path>` | 書かない | Markdown 要約の出力先 |
| `--min-mean-abs-delta <x>` | 0.001 | material と判定する平均の絶対差の閾値（0 より大きく有限） |
| `--min-sign-flip-rate <x>` | 0.01 | material と判定する符号変化の割合の閾値（0 より大きく 1 以下） |
| `--with-feature-only` | なし | one-feature-only の設定も評価する |
| `--compare <path>` | 比べない | 固定 baseline の JSON と比べる。一致すれば標準エラーに「固定 baseline と一致」と書く |
| `--tolerance <x>` | 1e-9 | `--compare` で数値の差を許す絶対値（0 以上・有限） |

- 同じ引数・同じ build なら、JSON はバイト単位で同じになる（テストで確かめる）。
- CI の設定ファイル（`.github/workflows`）への組み込みは、この文書の範囲外。組み込む時は上の手順をそのまま使い、2 の出力を成果物として保存する。
- 採否の判断は CI では行わない。保存した Markdown と JSON を、人が採否の記録に使う。

## 固定 baseline との比較（Issue #94）

- 目的: ablation の結果（report の JSON）を固定の baseline として残し、後の変更で feature の寄与・判定・根拠の区分が動いたかを機械的に比べられるようにする。
- 保存の形式: 追加の形式は作らず、`--out` で書いた report の JSON をそのまま基準にする（schema_version 1）。
- 比較: `parse_ablation_snapshot` で基準を読み（厳密な JSON。schema_version が違えば拒否する）、`compare_ablation_to_snapshot` で今回の report と比べる。
  - 完全一致で比べる項目: schema・評価器の版・baseline の hash・条件（盤面サイズ・seed・対局数・局面数・feature_only）・閾値・設定の名前・種類・対象・設定 hash・verdict・evidence。
  - 許容内で比べる数値: 平均の絶対差・符号変化の割合・盤面サイズ別の値・閾値（既定の許容は 1e-9）。
  - 一致しない項目は 1 件ずつ列挙する。途中では止めない。
- 基準の場所: `src/tests/fixtures/ablation/handcrafted_baseline.json`（既定の条件で生成した合成の結果。学習データは含まない）。
- 検査: CTest の `kadoka_feature_ablation_baseline` が、この基準と今回の結果を `--compare` で比べる。手書きの weight や feature を変えると不一致になる。
- 基準を更新する時: 変更の理由を書いたうえで、`kadoka_feature_ablation_tool --out src/tests/fixtures/ablation/handcrafted_baseline.json` で作り直し、差分をレビューする。自動では更新しない。
- 対象外: 対局による強さの baseline（Random・Obake 超え）、Champion の固定、非学習依存の検査（Issue #94 の残り。対局の実行と別の仕組みが要る）。

## テスト

テスト `kadoka_feature_ablation_tests`（`src/tests/feature_ablation_tests.cpp`）が次を確かめる。

- baseline の hash が決定的であり、variant の数と名前が一意である（baseline 1・feature_off 5・interaction_off 1・feature_only 5）。
- 同じ条件で局面集合が同じになり、seed を変えると変わる。
- 無効化した feature の寄与が 0 になり、total が他の寄与の総和と一致する。
- 合成の feature（一定値 0.5）で、weight 2 の寄与の差が 1.0、weight 0 の差が 0 になる（判定 `no_effect`）。
- 同じ条件の JSON・表・Markdown の出力が同じになり、timing は既定で含まれない。JSON に閾値と evidence が出る。
- 盤面サイズ 6・8・10 の 3 つが集計される。
- 不正な条件（空・奇数・重複したサイズ、対局数 0、局面数 0 または 9 超）が拒否される。
- 採否の根拠の区分の境界（閾値と等しければ material、わずかに下なら negligible、baseline・feature_only は none）。不正な閾値（0・負・NaN・符号変化 1 超）が拒否される。
- CLI の引数の解釈（既定値・各引数の反映）と、不正な引数の拒否。
- CLI の終了コード（成功 0、書けない出力先 1、引数の誤り 2）と、標準出力・ファイルへの出力。
- 固定 baseline: 同じ report の JSON との往復で一致する。判定・根拠・値・設定の数の変更を差の一覧に出す。許容内の差は一致し、許容を超えた差は不一致になる。対応外の schema・キーの欠落・型の違い・重複キーを拒否する。CLI の `--compare` が一致で 0、不一致で 3、読めない基準で 1、負の tolerance で 2 を返す。

## 設計判断の記録

- 対局ではなく盤面上の score の差で比べる。対局は時間と計算資源を大きく使い、この段階では feature の寄与の方向と大きさを見るだけで足りるため。対局の比較は後続の作業にする。
- feature 実装は既存の部品を使い、コピーしない。ただし candidate 単位の部品（midgame）と、8x8 専用の部品の扱いは上の表のとおりにする。
- weight の最終値は決めない。runner は手書きの baseline を比べる道具であり、最適な weight を探す仕組みではない。
- 無効化は設定の `enabled` と interaction の削除で行う。コードを分岐させない。
- 採否は自動で決めない。閾値による区分（evidence）は根拠の整理であり、採否の判断の代わりにはしない。閾値の既定値は暫定で、校正はしていない。
- JSON の `schema_version` は 1 のまま、追加項目だけで拡張した。既存の利用者のキーの意味は変えていない。

## 完了条件の状況（Issue #188）

| 項目 | 状態 |
| --- | --- |
| batch ablation（feature を 1 つずつ無効化して一括で評価する） | 実装済み（盤面の score の差。対局は未実施） |
| reproducible config set（再現できる設定の集合） | 実装済み（hash 付きの設定一覧） |
| machine-readable result（機械可読な結果） | 実装済み（JSON） |
| human-readable summary（人間向けの要約） | 実装済み（表の文字列と Markdown） |
| 3 board size（6・8・10） | 実装済み |
| CI / scheduled benchmark から呼べる | 実装済み（CLI `kadoka_feature_ablation_tool` と手順。終了コードは上表） |
| feature 採否根拠を残せる | 実装済み（mean_abs_delta・符号変化・判定・evidence を JSON と Markdown に残す。採否は人が決める） |
| League/Glicko 差・勝敗・opening/mid/end の区分 | 未了（対局の実行が必要。後続） |
| benchmark fixture 正解率・major blunder・nodes/sec | 未了（後続） |
