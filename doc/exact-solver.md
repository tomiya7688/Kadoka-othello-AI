# standard ExactSolver 契約

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

standard Othello の完全読み（exact solver）の入力・出力・値の意味を、1 つの共通契約として定めます。実装は `src/kadoka_othello/exact_solver.hpp`・`exact_solver.cpp` にあり、既存の `bitboard_exact::solve_root` を包むアダプタ `BitboardExactSolver`（一辺 8 以下）を 1 つ用意しました（Issue #382）。状態は「契約と標準 8x8 以下のアダプタを実装済み、#207 の `holdout::solve_exact_root`（一辺 8 以下）はアダプタ経由に切替済み、#185・#274・#163 の consumer は未実装」です。一辺 10 以上は standard 契約の対象外と確定し、配列参照実装 `solve_exact_root_reference` を一辺 9 以上の経路として残します。`solve_exact_root` がそれへ振り分けることをテストで確かめます（#382）。切替では根が pass・終局の局面だけ従来の処理を残し、結果は切替前と一致することをテストで確かめました。#163 で、ビットボード版の完全読みに確定石による枝刈りと、奇数の空き領域を先に読む並べ替えを加えました（後述「枝刈りと並べ替え（#163）」）。空きマス 4 以下の局面には、置換表なしの小さい完全読み `solve_small_root` を加えました（#185、後述「空き 4 以下の小さい完全読み（#185）」）。最終確認日は 2026-12-20 です。関連文書は `doc/score-value.md`、`doc/search-budget.md`、`doc/teacher-label.md`、`doc/misere-ai.md` です。

## 目的

family ごとに exact solver を複製すると、終局値の意味（勝敗引分け・石差・pass・provenance）がずれます。値の意味を 1 か所に固定し、各 consumer が同じ契約を使える形にします。

## 対象と対象外

- 対象は standard Othello（石数の多い方が勝ち）です。
- 対象外は misère です。終局の効用が逆なので、この契約に混ぜません。
- 一辺 10 以上は standard 契約の対象外と確定しました（consumer も無いため）。配列版の参照実装 `solve_exact_root_reference` は、一辺 9 以上の盤の完全読みとして残し、ビットボード版へは載せません（#382）。

## 契約

| 項目 | 規約 |
| --- | --- |
| 名前空間 | `kadoka::othello::standard_exact` |
| 入力 `ExactSolveRequest` | 盤・手番・ノード上限・最善手集合を返すか・合法手ごとの石差を返すか |
| 出力 `ExactSolveResult` | `exact`・`status`・`wdl`・`disc_difference`・`best_moves`・`move_values`・`root_pass`・`terminal`・`nodes`・`provenance` |
| 値の符号 | 手番側視点の石数差（手番側の石数マイナス相手の石数）。空きマスは数えません |
| WDL | `wdl_from_disc_difference` が石差の符号だけから決めます（正は Win、0 は Draw、負は Loss）。他の場所で決め直しません |
| 最善手集合 | 石差が最大の合法手すべて（盤のマス順）。pass・終局・未要求の時は空です |
| pass | 片側だけ合法手が無い局面は pass として扱います。根が pass なら `root_pass` を真にし、相手番で解いた値の符号を反転します。木の内部の pass は既存の探索がそのまま処理します |
| double pass | 両者とも合法手が無ければ終局（`terminal`）で、現在の石数差を返します |
| 打ち切り | ノード上限に達したら `exact` を偽、`status` を `NodeLimit` にし、`wdl`・`disc_difference`・手集合を空にします。部分結果を exact として扱いません |
| ノード上限 0 | 終局の局面でも `exact` にしません（既存 `solve_root` と同じ扱い） |
| 盤サイズ | 一辺が 8 を超えると `std::invalid_argument` を投げます |
| provenance | `solver_name`（`kadoka-bitboard-exact`）、`solver_version`（1）、`max_nodes`、`board_size` |

## 判断

- I/F は抽象クラス `ExactSolver` と `solve` 1 つにし、consumer が solver の実装に依存しないようにしました。
- 根の pass と終局はアダプタで処理し、`bitboard_exact` の挙動は変えませんでした（既存の呼び出し元と結果を変えないため）。
- 名前と版は `kBitboardExactSolverName`・`kBitboardExactSolverVersion` の定数にし、挙動を変える時に版を上げます。配列版の `kExactSolverName`（relabel）とは別の solver として区別します。

- #207（`holdout::solve_exact_root`）の一辺 8 以下の経路を `BitboardExactSolver` 経由に切り替えました（`want_move_values` で合法手ごとの石差を受け取り、`ExactRootResult` へ写します）。一辺 9 以上は配列版の参照実装を残します。
- 根の pass・終局だけは切り替えず、`solve_exact_root` 側で先に処理します。従来は根の手番側に合法手が無ければ探索せず `completed` 真・`moves` 空・`nodes` 0 で返しますが、アダプタは pass の根を相手番で解き、`nodes` を使い、上限を超えると未完了にするためです。教師の記録の意味を変えないよう、従来の挙動を残しました。ノード上限 0 も従来どおり未完了（`budget_exhausted` 真）で返します。

## misère との分離

misère は終局の効用が standard と逆です。そのため `standard_exact` の型・関数を使いません。misère は `kadoka::misere` 名前空間で自前の契約を持ちます。型の名前空間を分けることで、取り違えをコンパイル時に見つけやすくします（`doc/misere-ai.md`）。

## テスト

`src/tests/exact_solver_tests.cpp`（ctest 名 `kadoka_exact_solver_tests`）が、WDL の符号、終局（空きマスを数えない）、pass の根、`solve_root` との一致と最善手集合、provenance、ノード上限 0・部分結果・盤が大きすぎる時の拒否を固定します。

## 切替の一致テスト

`src/tests/holdout_eval_tests.cpp` の `test_exact_adapter_matches_legacy_results` が、切替前と同じ手順（`bitboard_exact::solve_root` の直接呼び出し）の結果と、現在の `solve_exact_root` の結果を、`completed`・`budget_exhausted`・`nodes`・`moves` まで比べます。乱択局面を上限 0・1・50・十分な値で比べ、全マス同色の終局、根が pass の局面も含めます。

`test_exact_root_routes_large_board_to_reference` は、一辺 10 の盤で `solve_exact_root` と `solve_exact_root_reference` が同じ結果になることを、上限 0・50・100000 で比べます。一辺 9 以上が配列版の参照実装へ振り分けられることを確かめます（#382）。

## 枝刈りと並べ替え（#163）

`bitboard_exact::solve_root` は、既定で確定石の枝刈りを使います。枝刈りは値（石差）を変えず、ノード数だけを減らします。並べ替えは `ExactSearchOptions` で指定した時だけ使います。比較テストで 4 通りを比べます。

| 項目 | 規約 |
| --- | --- |
| 確定石の枝刈り（`stability_cutoff`） | 手番側・相手それぞれの確定石の数から石差の範囲を求めます。上限は `盤のマス数 - 2 × 相手の確定石数`、下限は `2 × 手番側の確定石数 - 盤のマス数` です。窓の外に決まるなら、子を読まずにその範囲の値を返します。値は fail-soft の範囲なので、置換表へは書きません |
| 確定石の判定 | `stable_evaluator` の `compute_proven_mask` と同じ保守的な規則を、ビット演算の最小不動点で求めます（`proven_stable_discs`）。辺の接続だけの近似は使いません。`test_stable_discs_match_reference` が参照実装と 1 マスずつ一致することを確かめます |
| 偶数理論の並べ替え（`parity_ordering`） | 空きマスを 8 方向で連結な領域に分け、マス数が奇数の領域へ入る手を、置換表の最善手の次に読みます。並べ替えだけなので値は変わりません。ただし 6x6・8x8 の終盤 60 局面の測定で合計ノード数が約 20% 増えたため、既定は偽にし、オプションとしてだけ残します |
| 値の一致 | 4 通りの設定（両方切る・枝刈りだけ・並べ替えだけ・両方使う）の結果が、配列版の参照実装と手の並びと石差まで一致することをテストで確かめます |
| ノード数 | 6x6 と 8x8 の終盤の固定 seed の局面（60 局面）で、枝刈りを使うと使わない時より合計ノード数が少ないことを確かめます。測定では 11.20M から 9.19M（約 18% 減）でした |

区間の境界は、確定石が反転しないことだけに依存します。相手の確定石は最終的に相手の石のまま残るので、手番側の最終石数は `盤のマス数 - 相手の確定石数` 以下になります。

## 空き 4 以下の小さい完全読み（#185）

空きマスが 4 以下の局面は、`bitboard_exact::solve_small_root` で読みます。置換表・枝刈り・並べ替えを使わず、合法手ごとに枝刈りなしの全探索で最終石差を求めます。空きが少ないので、全探索でも木が小さく済みます。

| 項目 | 規約 |
| --- | --- |
| 対象 | 一辺 8 以下、空きマス 4 以下（`kSmallEmptiesMaxEmpties`）。超えると `std::invalid_argument` を投げます |
| 値 | `solve_root` と同じ（手番側視点の石差。空きは数えない） |
| pass・終局 | 片側だけ打てる時は pass として相手番で読み、符号を反転します。両者とも打てなければ石数の差で終局です |
| 根の合法手が無い | `solve_root` と同じく `completed` を真にし、`moves` を空にします。`nodes` は 0 です |
| ノード上限 | 訪れた局面数の合計が上限に達したら打ち切り、`budget_exhausted` を真にし `moves` を空にします。上限 0 は直ちに打ち切ります |
| 結果の一致 | `solve_root` と、完了・手の並び・各手の石差が一致することを、4x4・6x6・8x8 の空き 1〜4 の固定 seed の局面で確かめます（`test_small_root_matches_root_on_few_empties`）。ノード数は一致しません |

`solve_root` の経路には組み込んでいません。既存の結果とノード数を変えないためです。呼び出し元は `solve_small_root` を直接使います。

## 未実装

- #163 の残り（NWS・置換表の lower/upper の拡張、動的な exact 閾値、10x10 の正しさ）は未実装です。small-empties 専用 solver は #185 で `solve_small_root` として追加しました（上記）。
- #185 の残り: nodes/sec の記録は未実装です（時間を使う測定で、決定的なテストに入れないため）。

- #185・#274・#163 の consumer を本契約へ切り替えること（#207 は一辺 8 以下を切替済み）。
- 一辺 10 以上は対象外と確定（#382）。配列参照実装は一辺 9 以上の経路として残す（上記「対象と対象外」）。
