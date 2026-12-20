# 探索の回帰 suite（cross-check・決定性・診断 schema）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 探索の最適化（置換表・手の並べ替え・PVS・窓の調整など）を足しても、答え（根の値・最善手）が壊れないことを、固定の小さい合成局面で継続的に検査する。
- 状態: 一部実装（cross-engine・決定性・診断 schema・固定 fixture を `kadoka_search_regression_suite_tests` で検査）。未実装: 手の並べ替え（ordering）・PVS・aspiration の on/off（依存 Issue が未着地のため対象外）、診断の一部（cutoff 数・fail-low/high 数・re-search 数・nodes/sec・elapsed）、性能回帰値の保存。
- 最終確認日: 2026-12-20
- 親ページ: [設計書の目次](README.md)
- 関連機能: [SearchBudget / SearchDeadline](search-budget.md)、[置換表](transposition-table.md)、[強い教師（反復深化探索）](teacher-label.md)。Issue #186（親 #93・根 #76）

## 背景と範囲

- 解決する問題: 探索の高速化は、同じ局面で答えが変わる危険を伴う。個々の機能のテストだけでは、機能どうしの組み合わせで起きる不一致（例: 置換表を入れた時だけ最善手が変わる）を見逃す。
- 対象: 盤面の一辺 4・6・8 の合成局面。`search_core::search_root_fixed_depth`、`strong_search::negamax_fixed_depth`（alpha-beta、置換表の有無）、`strong_search::run_iterative_deepening`。
- 対象外: 実際の棋譜・学習データ（コミットしない）、時間による打ち切りの統計、性能の測定値の保存（別 Issue）。

## 要件

- 利用者が達成すること: 同じ局面・同じ設定なら、どの探索経路（全探索・alpha-beta・置換表あり・なし）を使っても根の値と最善手が一致する。打ち切った結果は exact として扱われない。
- 機能要件:
  - cross-engine: 根の各手の値が、枝刈りなしの全探索・alpha-beta（置換表なし・あり）で一致する。
  - 窓の境界: 窓が値を含めば正確な値、窓が外れれば境界の向き（fail-low は窓の下限以下、fail-high は窓の上限以上）を守る。
  - 決定性: 同じ入力で、値・最善手・ノード数が再現する。
  - 診断 schema: 完了した結果は、状態 `Complete`・深さ・値・ノード数・フラグ（forced・passed・terminal）・最善手（パス・終局の時は空）・PV の長さ（深さ以下）を満たす。置換表の統計は 参照 ≥ 命中 ≥ 再利用 ≥ 打ち切り を守る。
  - 打ち切り: ノード上限 0 の探索は `NodeLimit` で返り、値・最善手・根の手を出さない。期限切れは `Deadline` で返り、ノードを使わない。
- 品質要件・制約:
  - 固定の局面は、種と手数を固定した乱数の進行から、述語（パス・合法手1つ・角の手・置換表の再利用など）を満たす最初の局面を選ぶ。同じ種と手数なら必ず同じ局面になる（決定的）。
  - 既存の `search_core`・`strong_search`・`transposition_table` のテストは変えない。本 suite は重複を避け、「複数の探索経路の一致」と「診断の形」だけを検査する。
  - 外部データ（棋譜・学習データ）は使わない。合成の局面のみ。

## 設計

### 構成要素と責務

| 要素 | ファイル | 責務 |
| --- | --- | --- |
| 回帰 suite | `src/tests/search_regression_suite_tests.cpp` | 固定 fixture の生成、cross-engine・窓・決定性・診断 schema・反復 trace・timeout smoke の検査 |
| 基準の全探索 | 同ファイル `naive_minimax` | 枝刈りも置換表もない全探索（検査の基準） |
| CMake 登録 | `CMakeLists.txt` の `kadoka_search_regression_suite_tests` | ctest から実行する |

### 固定 fixture

| 名前 | 盤面 | 述語（選び方） | 検査内容 |
| --- | --- | --- | --- |
| pass | 6×6 | 手番に合法手が無く、相手にはある | パス局面の値・`passed` フラグ |
| double pass | pass と同じ局面 | 直前もパス（`previous_pass = true`） | 終局として石数差を返す |
| forced | 6×6 | 合法手がちょうど1つ | `forced` フラグ・最善手 |
| corner tactical | 8×8 | 角へ打てる手を含み、合法手が2つ以上 | cross-engine・窓 |
| transposition-heavy | 6×6 | 深さ4の置換表探索で再利用が1回以上 | 置換表あり・なしの一致 |
| parity endgame | 6×6 | 空きマス数が奇数（5〜9） | 奇数の終盤での一致 |
| exact endgame | 6×6 | 空きマス数が6〜8 | 残り全部を読む深さで全探索と一致 |
| timeout smoke | 8×8（corner tactical と同じ） | 期限を開始時点で過ぎさせる | `Deadline`・ノード0 |

4×4・8×8 の乱数局面（種 1〜3）も、同じ形の cross-engine で検査する。

## 動作フロー

1. 固定 fixture を選ぶ（種 1〜300、手数の範囲を順に試し、最初に述語を満たした局面）。
2. 根を置換表なしで読み（exact を確認）、置換表ありで読み、値・最善手・根の手ごとの値を比べる。
3. 置換表なしでもう一度読み、値・最善手・ノード数が一致することを確認する。
4. 根の各手の値を、全探索・alpha-beta（置換表なし・あり）と比べる。
5. 各子局面で、値を含む窓・値より上の窓（fail-low）・値より下の窓（fail-high）の結果を確かめる。
6. 診断 schema と、上限・期限での打ち切りを確かめる。
7. 反復深化の trace を2回実行し、各反復の深さ・最善手・ノード数が一致し、根の値の最大が固定深さの根の値に一致することを確かめる。

## インターフェース

テストの入口は CLI ではなく ctest（`kadoka_search_regression_suite_tests`）。失敗時は `test requirement failed` と行番号を出して非0で終わる。

## 検証

- 正常系: 上の fixture すべてで、cross-engine・窓・決定性・診断 schema が成り立つ（`ctest -R kadoka_search_regression_suite_tests`）。
- 異常系: 上限 0 の打ち切り・期限切れが exact にならないこと、置換表の統計の関係が崩れないこと。
- 完了条件（Issue #186）:
  - [x] cross-engine search assertions（全探索・alpha-beta（置換表あり・なし）・根の手ごとの値）
  - [x] deterministic tests（同じ入力で値・最善手・ノード数が再現、3 盤面サイズ）
  - [x] diagnostics schema（完了・打ち切り・置換表統計の形）
  - [x] fixed fixtures（pass・double pass・corner tactical・forced pass 相当・transposition-heavy・parity endgame・exact endgame・timeout smoke）
  - [ ] CI（この suite は ctest に入るが、CI の設定そのものは変更していない。既存の ctest 実行で走る）
  - [ ] performance regression 値の保存（未着手。別の計測 Issue で扱う）

## 失敗時・運用

- 失敗パターン: fixture の述語を満たす局面が見つからない（探索の打ち切り・乱数の変化で前提が崩れる）→ `find_fixture` が失敗し、どの fixture かは分からないことがある。名前を変えて追うこと。
- 確認方法: `ctest -R kadoka_search_regression_suite_tests --output-on-failure` で、失敗した行番号を見る。
- ロールバック: 新規 suite は既存の挙動を変えない。CMake の block を外せば無効になる。

## 未解決事項

- 手の並べ替え（ordering）・PVS・aspiration の on/off の一致は、対応する探索が着地した後に追加する（依存 Issue #183〜#185）。
- 診断項目のうち、cutoff 数・fail-low/high 数・re-search 数・nodes/sec・elapsed・root ordering は、まだ `SearchResult` に無いので検査していない。
- 性能の回帰値（ノード数・時間）の保存は未実装。

## 関連資料

- テスト: `src/tests/search_regression_suite_tests.cpp`（CMake の `kadoka_search_regression_suite_tests`）
- 既存テスト（重複させない）: `src/tests/search_core_tests.cpp`、`src/tests/strong_search_tests.cpp`、`src/tests/transposition_table_tests.cpp`
- 関連: [SearchBudget / SearchDeadline](search-budget.md)、[置換表](transposition-table.md)、[強い教師（反復深化探索）](teacher-label.md)
