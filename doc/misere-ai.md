# 負けオセロ AI（Misère Othello）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 負けオセロ（石が少ない側が勝ち）専用の評価関数・自己対戦・学習・浅い探索 AI を作る（Parent #158、子 #318〜#325）。標準オセロの評価を符号反転して使わない。
- 状態: #318〜#325 を `src/misere/` に実装し、`kadoka_misere_variant_tests` と `kadoka_misere_ai_tests` を ctest に登録した。#312 で 10x10 の軽量な学習サンプルと Dataset Recipe を `src/misere/dataset_recipe.*` に追加し、`kadoka_misere_dataset_recipe_tests` を登録した。強さの判定のうち、実対局・人間との対局は保留（後述）。
- 最終確認日: 2026-12-05

## 目的と範囲

- 対象は 8x8（v1 の release 対象）。6x6 は規則と自己対戦のテストで確認する。10x10 は強さの評価の範囲外だが、学習サンプルと Dataset Recipe は 10x10 だけを対象に作る（#312）。
- 含む: 規則の識別、特徴量と基準評価、自己対戦、学習（リッジ回帰）、checkpoint、Runtime、浅い Negamax（alpha-beta）、回帰テスト、強さゲート。
- 含まない: MCTS、ニューラルネット、定石、大規模学習、Creator 側の package 登録。AI Runtime は学習しない。学習結果はモデル JSON として受け取るだけにする。

## 全体の構成

```text
Game(Misere) ── 自己対戦（#320） ── 学習サンプル ── 統計量（#321） ── checkpoint / model JSON
                                                                   │
特徴量・手作り基準（#319） ─────────────────────────────┐            ▼
                                                      融合（#322）── 浅い Negamax（#323）── 手
                                                                   ▲
強さゲート（#325）: Random / 石数 / 標準反転 / 固定基準 と色を入れ替えて対戦
```

## 規則（#318）

負けオセロで変わるのは勝敗だけである。合法手・反転・パス・終局は標準と共有する。

| 項目 | 内容 |
| --- | --- |
| 識別子 | `RulesetIdentity{GameVariant::Misere, 1}`。リセットしても保持する |
| 合法手・反転 | 標準と同じ `rules::legal_moves` / `rules::apply_move` を使う |
| パス | 合法手が無ければ `Game::pass()`。連続パスと盤面の全埋めで終局する |
| 勝者 | 石が少ない側が勝ち（`decide_winner`）。同数は引き分け |
| 標準への影響 | 標準の `Game` の結果と勝者は変わらない（テストで固定） |

## 特徴量と基準評価（#319）

特徴量は 7 個で、すべて「自分 − 相手」の差分である。このため評価は手番に依らず反対称になる（`evaluate_linear(w, b, opp) == -evaluate_linear(w, b, side)`）。

1. 石数差（負けオセロでは負の重み）
2. 着手可能数差
3. フロンティア差（空きに接する石）
4. 角差
5. X/C 差（隅に隣接するマス、負の重み）
6. 辺差
7. 強制パス差（相手に合法手を残さない手の数の差）

段階は空きマスの割合で決める。半分以上が序盤、四分の一以上が中盤、それ未満が終盤である。固定の基準重みは `baseline_weights()` で、標準評価の符号反転ではなく、負けオセロの目的（石を減らす）に合わせて人手で決めた値である。`feature_contributions` は特徴量ごとの寄与を返し、診断に使う。

## 自己対戦と学習サンプル（#320）

- 乱数は SplitMix64（`DeterministicRng`）で実装し、標準ライブラリの分布に依らず同じ seed なら同じ局になる。
- 方策は `Random`（合法手から一様）と `BaselineGreedy`（基準評価で最大の子局面）。
- 行動直前の局面を記録する。合法手が無い手番は強制パスとして `pass_forced` を付け、行動を持たない。
- `build_training_samples` が目的値を作る。WDL は手番側視点（勝ち +1、引き分け 0、負け −1）、石数目的は `（相手の石数 − 自分の石数）/ 総マス数` で、高いほど有利に揃える。
- 出所（provenance）として seed・方策・盤面サイズ・規則の版・局番号を残す。

## 10x10 の軽量な学習サンプルと Dataset Recipe（#312）

- 対象: 盤面 10x10 だけ。`src/misere/dataset_recipe.hpp` に置き、Recipe の書式は `kadoka.misere.dataset_recipe.v1`（JSON の key 順は固定）。6x6・8x8 の Recipe と盤面は `validate_recipe` と `validate_samples_against_recipe` が拒否する（混在させない）。
- 入力の由来（`LightweightSource`）: `self_play` は `generate_misere_games` の自己対戦、`game_record` は既存の Game Record（`kadoka.board_state`・`kadoka.game_aux`）の指し手を負けオセロの規則で再生する。`game_record` の再生は、受理されなかった事象（結果が `accepted` 以外）を読み飛ばし、違法手・手番の不一致・未終局を拒否する。
- サンプル（`LightweightSample`）は局面の特徴量（手番側視点の `extract_features`）、段階（`phase_index`）、目的値（`wdl`・`disc_diff_target`、`build_training_samples` と同じ規則）、出所（`game_key`・`game_index`・`ply`・強制パス）を持つ。盤面全体は持たない。
- 分割は局単位。`split_for_game_index` が `is_holdout_game` と同じ規則（`game_index % 5 == 4` は保留）で決める。同じ局の局面は必ず同じ分割に入る。
- Recipe の hash は JSON の sha256（`recipe_hash`）。`verify_recipe_hash` で保存された hash と照合する。Recipe の内容（盤面・特徴量の版・分割の規則・seed・局数・方策・由来）は全部 hash に入る。
- 再現性: 同じ Recipe（と棋譜）からは `dataset_fingerprint` が一致する。自己対戦は `DeterministicRng` の seed に依るので、同じ seed・同じ局数で同じ dataset になる。
- 検査: `validate_samples_against_recipe` は盤面サイズ・`sample_id` の重複・`game_key` の空・段階・`wdl`・`disc_diff_target`・特徴量の有限性・分割の一致・対局数（Recipe の `games`）を確かめる。
- 未対応（本 Issue の範囲外）: 対局の由来として self-play と Game Record だけを扱う。league・relabel の由来は未実装。`LightweightSource` は self_play と game_record の 2 値だけで、それ以外は Recipe で宣言できない。
- テスト: `kadoka_misere_dataset_recipe_tests` で、JSON と hash、10x10 以外の拒否、自己対戦の決定性（同じ seed は同じ fingerprint、違う seed は違う）、分割、宣言と実際の不一致、合成の局面の目的値、Game Record の再生と自己対戦の dataset の一致、棋譜の拒否を確認する。実データは使わない。

### Dataset の由来の検査（#316）

- `DatasetLineageNode`（dataset_id・board_size・parent_ids・raw_game_keys）で Dataset の派生を表す。派生 Dataset は親を辿り、祖先まで含めて検査する。
- `validate_lineage_board_sizes` は、祖先のどれかが 8x8 など期待の盤面サイズと違えば `dataset.board_size_mismatch` で拒否する。親が無い・循環がある時は `dataset.lineage_missing`・`dataset.lineage_cycle` で拒否する。
- `validate_split_ancestry_disjoint` は、train と validation の祖先を含めた raw Game Record の識別子に共通のものがあれば `dataset.split_ancestor_overlap` で拒否する（同じ対局の派生が両方に入ると評価が学習で汚れるため）。
- 同じ検査は simple_learning の artifact 名前空間（盤面 10 のみ）と昇格の識別子にも適用する（`doc/simple-learning.md` の「識別子と名前空間」）。

## 学習（#321）

- 段階ごとに二つのリッジ回帰を解く。一つは WDL、もう一つは石数目的である。値は `(1 − disc_mix) × WDL + disc_mix × 石数` で、既定の `disc_mix` は 0.5、正則化係数 λ は 1.0。
- 保留（holdout）は `game_index % 5 == 4` の対局である。保留対局は統計量に入れず、評価だけに使う。
- 学習の途中経過は `kadoka.misere.checkpoint.v1` の JSON として保存する。統計量（XᵀX、Xᵀy、件数）を保存するので、途中で保存して再開しても、一括学習と同じ JSON になる（テストで確認）。
- 学習済みモデルは `kadoka.misere.model.v1` の JSON で保存・復元する。
- 事前・事後の比較は `kadoka.misere.comparison.v1` の JSON にする。`learned_better_than_baseline` は引き分け以外の符号一致率で比べる。

実測（一時実験。リポジトリには含めない）: 黒 Random・白 BaselineGreedy の 400 局（seed 1000）から学習し、保留 4927 サンプルで測った。符号一致率は、固定基準 0.513 に対して学習済み 0.600 だった。WDL の平均二乗誤差は 0.882、石数目的は 0.086。

## Runtime と探索（#322, #323）

- 葉の値は `w × 学習済み値 + (1 − w) × 手作り基準 / kHandcraftedScale` で、`w`（learned_weight）の既定は 0.5、`kHandcraftedScale` は 20。モデルが無ければ手作り基準だけを使い、診断の `fallback_reason` に `model_missing` を残す。読めないモデルは `model_invalid` になり、同じく手作り基準に戻る。
- 探索は根の各合法手について negamax（alpha-beta）で評価する。根の子局面を葉評価するだけの深さ 1 が「探索なし」の 1 手読みで、深さ 2 以上で先を読む。深さ 1 未満は 1 と同じである。
- 終局は負けオセロの規則で採点する。勝ちは `kTerminalWin − 手数`、負けはその負、引き分けは 0 である。両者に手が無い局面は終局、片方だけ無い手番はパスとして同じ深さで続ける。
- 節点数の上限と時間の上限で打ち切る。打ち切られた時は、完了した根の手だけで選ぶ。
- 同点の手は `tie_seed` の乱数で決める。同じ入力・同じ seed なら同じ手を返す。返す手は必ず合法手である。

## 回帰テスト（#324）

ctest の `kadoka_misere_variant_tests` と `kadoka_misere_ai_tests` で、次を固定する。

- 勝者は石が少ない側、同数は引き分け（標準の結果は変わらない）。
- パスと連続パス、終局の通知（`Terminal` が 1 回）。
- 標準と負けオセロで、同じ局面の最善手が違う例がある（石を増やす手と減らす手）。
- 合法手が一つだけの局面では、その手を返す。
- 終局の点数（勝ち・負け・引き分け・早い決着の優先）。
- alpha-beta の根の点数が、素朴な minimax と一致する（4x4 の盤面、深さ 3）。
- 節点上限で打ち切っても合法手を返す。
- モデルの保存・復元、seed の再生で手順が一致する。

## 強さゲート（#325）

`play_gate_match` は 2 方策を組ごとに色を入れ替えて対戦させる。組の seed は共通で、先頭 6 手は組の seed で乱択する。乱択がないと決定的な方策は同じ局を繰り返すため、この乱択は必須である。得点率（引き分けは半分）の 95% Wilson 下限を求め、`passes_strength_gate` は 200 局以上で下限が 0.5 を超えた時に合格とする。

実測（8x8、各 200 局、色入れ替え、開始 6 手の乱択）。学習済み候補は上の実測と同じモデル（400 局から学習、`w` = 0.5）で、探索の深さは 1 を既定とし、探索比較だけ深さ 2 と 1 を使う。

| 対戦（A vs B） | 得点率 | Wilson 下限 | 判定 |
| --- | --- | --- | --- |
| 学習済み vs 固定基準（手作り・モデル無し、深さ 1） | 0.642 | 0.574 | 合格 |
| 学習済み vs Random | 0.718 | 0.651 | 合格 |
| 固定基準 vs Random | 0.482 | 0.414 | 不合格 |
| 石数基準 vs Random | 0.588 | 0.518 | 合格（下限が小さい） |
| 標準反転基準 vs Random | 0.907 | 0.859 | 合格 |
| 学習済み vs 石数基準 | 0.542 | 0.473 | 不合格 |
| 学習済み vs 標準反転基準 | 0.323 | 0.262 | 不合格 |
| 探索あり（深さ 2）vs 探索なし（深さ 1）、学習済み | 0.690 | 0.623 | 合格 |

遅延（この環境の平均、1 手あたり）: 深さ 1 で約 0.25 ms、深さ 2 で約 2.7 ms。節点上限と時間上限で最悪時も打ち切れる。

結論: 学習済み候補は Random・固定基準（手作り）に対しては明確に勝つ。一方で、単純な標準評価の反転基準には負けている。学習データ・特徴量・目的の見直しが必要である。

## 保留（完了条件を満たしていない項目）

- #325 「Random / 石数基準を明確に上回る」: Random には満たすが、石数基準には下限 0.473 で満たさない。
- #325 の「学習済み > 固定基準」は手作り固定基準には満たす。ただし、負けオセロの強さとしては標準反転基準を超えていないため、v1 の強さの完了とは言えない。
- 実対局（人間、外部 AI、10x10）による評価は未実施。
- 学習を一括で回す CLI・定期の学習ジョブは未実装。上の数値は一時実験で得たものである。

## 関連

- 規則の基礎: `doc/architecture.md`
- 既存の基準 AI: `doc/random-ai.md`
- 文書言語: `doc/document-language-policy.md`
