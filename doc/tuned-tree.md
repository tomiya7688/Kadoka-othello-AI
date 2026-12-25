# Tuned Tree（UCT/PUCT・prior/value・分散つき選択）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

Tuned Tree は、Pure Tree（`doc/pure-tree.md`）の木と統計をそのまま使い、一様 playout の代わりに PUCT 形の式で子を選ぶ探索です。1 試行は「選択・展開・一様 playout・逆伝播」の 4 段で、試行上限（`playout_limit`）まで繰り返します。選択点数は、平均価値・探索項（`exploration_c · prior · √親訪問 / (1 + 子訪問)`）・任意の分散項（UCB-V 形）の和です。policy prior は任意で、省くと一様分布になります。value は任意で、省くと展開順は prior 順になります。乱数は seed から作るため、同じ入力と seed なら木と結果が一致します。実装は `src/kadoka_othello/tuned_tree.hpp` と `src/kadoka_othello/tuned_tree.cpp`、テストは `src/tests/tuned_tree_tests.cpp`（CTest 名 `kadoka_tuned_tree_tests`）です。親は #6、関連は #73・#5、本 Issue は #115 です。Pure Tree を同じ予算で上回るかの判定の仕組み（`evaluate_tuned_tree_gate`・#117）は入れました。実対局の測定は未了です。

## 状態

| 項目 | 状態 |
| --- | --- |
| UCT/PUCT（探索係数 `exploration_c`） | 実装・テスト済み |
| policy prior（任意。省くと一様） | 実装・テスト済み（合成 prior） |
| value（任意。展開順だけに使う） | 実装・テスト済み（最小） |
| 分散項（`variance_weight`、UCB-V 形） | 実装・テスト済み（式の向きを確認） |
| 試行上限（search limit）と metrics | 実装・テスト済み |
| deterministic fixed seed | 実装・テスト済み（6・8・10 で同一木を確認） |
| config の差替え | 実装・テスト済み（`exploration_c` の変更で木が変わる） |
| 3 盤面（6・8・10） | テスト済み（合成データ） |
| Pure Tree を同じ予算で上回る gate の判定の仕組み（#117） | 実装・テスト済み（合成の集計。Wilson 下限・同予算の検査・対局数の下限） |
| Pure Tree を同じ予算で上回る gate の実測（実対局・色交換・6/8/10） | **未了**（実対局の測定が要る。本 Issue では実施しない） |
| 学習済み prior / value の接続 | 未実装（範囲外） |
| progressive simulation（学習ステップごとの試行上限の段階表） | 実装・テスト済み（合成の段階表。固定・適応の比較は未了） |
| 未訪問 Q の初期化（zero・親・network・兄弟平均・conservative） | 実装・テスト済み（合成局面の式と展開順） |
| 同じ計算量での学習曲線の比較（#169 実験 A・B） | **未了**（学習の実行はしない。計算量の会計用の計測値だけ用意） |
| 終盤ノードの exact 連携と探索内部の Dataset 出力（#116） | 探索の外で木を走査して行う（`doc/tree-exact-bridge.md`）。探索中の exact 値の利用は未実装 |

最終確認日: 2026-12-24

## 範囲

- 範囲: 木の選択（PUCT・分散項）、展開、一様 playout による評価、根の手の選択、計測値、決定的な乱数。
- 範囲外: 学習データ、学習済みの policy・value モデル、実対局による強さの測定、時間制御、重複除去（transposition）。

## 構成

| 型・関数 | 役割 |
| --- | --- |
| `run_tuned_tree_search` | 探索の入口。盤面・手番・規則・設定から、選んだ手と結果を返す |
| `puct_score` | 子 1 つの選択点数（平均価値・探索項・分散項の和） |
| `TunedTreeConfig` | 試行上限・seed・探索係数・分散の重み・任意の prior と value |
| `TunedTreeSearchResult` | 選んだ手・根の合法手ごとの成績・計測値・木の直列化 |
| `TunedTreeMetrics` | 試行数・展開数・最大深さ・ノード数・根の訪問数 |
| `PureTree`（再利用） | 木の記憶。統計の加算と直列化は Pure Tree の実装をそのまま使う |
| `playout::run_random_playout`（再利用） | 葉からの一様 playout（パスを含む） |

## 選択式

親の手番から見た点数を、子 1 つごとに求めます。

```text
score = Q + c · P · √N_parent / (1 + n_child) + v · √( var · ln N_parent / n_child )
```

- `Q`: 親の手番側から見た子の平均価値。勝ち 1・引き分け 0.5・負け 0 の平均です。子の手番が親と違えば `1 - 平均` です（パスの時だけ反転しません）。
- `P`: 子の事前分布（合計 1 に正規化）。prior を省けば `1 / 合法手の数` です。
- `c`: `exploration_c`。0 にすると探索項が消え、Q だけで選びます。
- `var`: 子の価値の母分散。価値は 0・0.5・1 の離散値なので、W/D/L から `E[x²] - 平均²` で求まります。
- `v`: `variance_weight`。0 なら分散項を使いません。
- 子の訪問数が 0 なら点数は無限大です（未訪問を先に選ぶ）。

## 探索の流れ

1 試行は次の順に進みます。

1. 根から、各ノードの合法手を調べます。未展開の合法手があれば 1 手だけ展開して止まります（展開の順は、value があれば親から見た価値の高い順、無ければ prior の大きい順、同じなら合法手の順序）。
2. 全手が展開済みなら、`puct_score` が最大の子へ降ります（同点は辺の追加順が早い方）。
3. 合法手が無いノードは、そこで止まります。
4. 止まった葉から `run_random_playout` で終局させ、石差を `record_result` で葉から根まで加えます。

試行が上限に達したら、根の合法手のうち訪問数が最大の手を選びます（同数なら平均価値、それも同じなら合法手の順序）。

## progressive simulation と未訪問 Q（#169）

既定では、従来の動き（全合法手を 1 手ずつ展開してから PUCT）を保ちます。次の 2 つは `TunedTreeConfig` の設定で有効にします。

### progressive simulation（段階表）

- `progressive_schedule` に `{from_step, playouts}` の段階を昇順で並べ、`training_step` 以下で最大の `from_step` の `playouts` を試行上限にします。
- 先頭より前のステップは先頭の段階を使います。段階が空なら `playout_limit` を固定で使います。
- 関数は `progressive_playout_limit`。不正な表（昇順でない・重複・試行 0）は `invalid_argument` にします。
- 実際に使った上限は `metrics.effective_playout_limit` に記録します（provenance 用）。
- 適応的な段階（エントロピーや value 誤差で増やす）は未実装です。固定の表だけを扱います。

### 未訪問 Q の初期化（`unvisited_q`）

`unvisited_q` を設定すると、未展開の合法手と展開済みの子を、同じ PUCT 形の点数で比べます。未展開の手の点数は `unvisited_puct_score(q, P, 親訪問, c) = q + c · P · √親訪問` です。最大が未展開の手なら、その手を 1 試行で展開します。最大が展開済みの子なら、従来どおり子へ降ります（同点は子）。

| 方式（`UnvisitedQInit`） | 初期 Q |
| --- | --- |
| `zero` | 0 |
| `parent_value` | 親の平均価値（親の手番側から見た値） |
| `network_value` | value 関数による推定。value が無ければ親の平均価値 |
| `sibling_mean` | 展開済みの兄弟の訪問数つき平均。兄弟が無ければ親の平均価値 |
| `conservative` | `max(0, min(親, network) − conservative_margin)` |

- `network_value` と `conservative` だけ value 関数を呼びます。呼んだ回数は `metrics.value_evaluations` に入ります（計算量会計用）。
- 合成の局面では、`network_value` で 1 試行目に展開される手が、value の最も高い手と一致することをテストしています。

## 決定性

- 乱数は `config.seed` から作る `std::mt19937_64` 1 つだけです。playout と（今回は使わない）乱択はこの乱数を共有します。
- 展開順・選択の同点は、すべて合法手の順序か辺の追加順で決めます。浮動小数の比較は固定の順で行います。
- 同じ盤面・手番・規則・設定（seed を含む）なら、`tree_text` と選んだ手が一致します。テストで 6・8・10 の盤面を確認しています。

## 計測値

| 名前 | 意味 |
| --- | --- |
| `playouts` | 実行した試行数。設定の上限と一致する |
| `expansions` | 新しく作った子ノード（辺）の数 |
| `max_depth` | 選択が到達した最大の深さ（根は 0） |
| `node_count` | 探索後の木のノード数（根を含む） |
| `root_visits` | 根の訪問数。合法手がある時は `playouts` と一致する |
| `value_evaluations` | value 関数を呼んだ回数（未訪問 Q の推定と展開順で数える） |
| `effective_playout_limit` | 段階表を適用した後の試行上限 |

## Pure Tree を同予算で上回る gate（#117）

`evaluate_tuned_tree_gate`（`src/kadoka_othello/tuned_tree_gate.hpp` と `.cpp`）は、Tuned Tree と Pure Tree の同予算対局の集計から、Pending・Pass・Fail を返します。テストは `src/tests/tuned_tree_gate_tests.cpp`（CTest 名 `kadoka_tuned_tree_gate_tests`）で、合成の集計だけを使います。

- 予算の検査: `tuned_playouts` と `pure_playouts` が一致しない集計は拒否します。予算の違う比較は統計として扱わないためです。
- 対局数の下限: 対局数が `min_games` に届かなければ Pending です。既定は #333 の `kDanMinGames`（200）です。
- 統計的な判定: 得点率（勝ち 1・引き分け 0.5）の Wilson 下限（#333 の `dan_gate::wilson_lower_bound`、既定 `z` は 1.96）が `score_threshold`（既定 0.5）を超えれば Pass です。点数だけで 0.5 を超えても、対局数が少なく下限が届かなければ Fail になります。
- 整合性: 勝ち・引き分け・負けの合計が対局数と一致しない時、`min_games` が 0 の時、`z` が正でない時は `std::invalid_argument` で拒否します。

判定に使わないもの（別の工程で扱う）: Evaluate との比較、Pure MC との比較、Hall of Fame、latency・node の計測、色交換（先手後手を入れ替えた対局の組み立て）。判定は集計の数だけを見ます。対局の組み立てと計測は実測の設計で入れます。

## 判断記録

- 木は Pure Tree をそのまま使う: 統計の加算・保存・検査を 1 箇所にまとめるため。Tuned Tree 専用の統計は持たない。
- 分散は W/D/L から求める: 価値が離散値なので、別の二乗和の統計を足さなくて済むため。
- value は展開順にだけ使う: 統計を playout の結果だけで決め、Pure Tree の整数統計（W/D/L・石差）との整合を保つため。value を統計へ混ぜると、Pure Tree との比較が成り立たなくなる。
- 全手展開の後に PUCT を使う: 未訪問の子を残さず、選択式の未訪問の扱い（無限大）を使わないで済むため。広い盤面では展開に試行が多く要るが、本段階では盤面を限った測定を優先する。
- 合法手が無い根は探索しない: 試行が無意味なため、`best_move` を空で返す。
- 未訪問 Q は既定で無効にする: 既存の探索結果（テストと比較の基準）を変えないため。有効化は設定だけで行う。
- 未訪問の点数は PUCT 形の式にそろえる: 展開済みの子と同じ尺度で比べ、別の選択規則を増やさないため。
- 段階表は学習ステップで決める: 同じ学習ステップなら同じ試行上限になり、設定の provenance を残せるため。

## 未了

- Pure Tree との gate の実測（同じ予算での実対局の勝率、色交換、6・8・10）は未了です。判定の仕組み（`evaluate_tuned_tree_gate`）は実装済みです（#117）。
- 同じ計算量での学習曲線（#169 の完了条件）は未了です。学習の実行は本 Issue の範囲外で、計算量の計測値（試行・value 評価回数）だけを用意しています。
- 適応的な progressive schedule（エントロピー・value 誤差・強さで増やす）と、Champion gate への接続は未了です。
- 学習済みの policy・value の接続、時間制御（残り時間で試行数を決める）は未実装です。

## テスト

`src/tests/tuned_tree_tests.cpp` は合成データだけを使います（学習データは使いません）。

- 決定性: 6・8・10 で、同じ seed の 2 回の探索が木・選んだ手・計測値まで一致する。
- 試行上限と計測: `playouts` と根の訪問数が上限と一致し、根の合法手の訪問数の合計も上限と一致する。
- 選択: 選んだ手は根の合法手で、訪問数が最大の手である。
- 合法手が無い根: 探索せず `best_move` が空になる。上限 0 は拒否する。
- 式: prior が大きいほど点数が大きい、パスで Q が反転しない、探索係数 0 で Q だけになる、分散の重みで点数が増える、未訪問は無限大。
- 設定の差替え: `exploration_c` を変えると木が変わる。
- prior: 与えた prior が正規化後の値に反映され、長さの合わない prior は拒否する。
- value: 展開 1 回の上限で、value を与えても試行数と展開数が守られる。
- 段階表: 学習ステップに応じた上限、先頭より前の段階、不正な表（昇順でない・試行 0）の拒否。探索は `effective_playout_limit` と試行数で段階を確認する。
- 未訪問 Q: 5 方式の式（conservative の下限 0 を含む）、未訪問の点数の式、`network_value` の展開順（value の最大の手）、5 方式それぞれの決定性と試行上限、既定の動きが従来と一致すること、不正な `conservative_margin` の拒否。

## 関連

- [Pure Tree（node/edge 統計・保存形式・更新器）](pure-tree.md): 木と統計の土台。本書の探索はこの木を使う。
- [AI family の一覧](ai-family-catalog.md): Pure Tree / Tuned Tree 系の位置づけ（#6）。
