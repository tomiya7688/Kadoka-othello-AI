# 上位候補の verification lane（PVS・NWS による再検証）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 浅い全窓の読みで並べた根の候補のうち上位 k 件を、深い PVS・NWS で読み直し、最善手が一致するか・値がどれだけ動いたかを報告する。
- 状態: 実装済み（上位 k 件・全根手の検証、NWS、上界の記録、未完了の破棄、テスト）。Kadoka Best への接続と強さ gate（#112）は未実装。
  - [x] alpha-beta baseline（`strong_search::negamax_fixed_depth`・`search_core::search_root_fixed_depth` を再利用）
  - [x] PVS（`strong_search::negamax_pvs_fixed_depth` を候補の読みに使う）
  - [x] NWS（2つ目以降の候補を空窓で読み、最善を超えた時だけ全窓で読み直す）
  - [x] top-k / all-root mode（`top_k = 0` で全根手）
  - [x] pass / 1 legal / terminal の扱い（候補無しの完了、1手だけの検証）
  - [x] 未完了の検証を最善手として使わない（ノード上限・キャンセルで結果を空にする。テストあり）
  - [ ] 検証の途中で期限が切れる場合の試験（偽の時計での試験は未追加）
  - [x] diagnostics（最善手の一致・値の差・NWS の回数・ノード数）
  - [ ] iterative deepening・aspiration window を候補の検証に組み込む（未実装。下の「未実装」を参照）
  - [ ] 10x10 の検証（今回のテストは 6x6・8x8 のみ）
  - [ ] 6x6 / 8x8 / 10x10 の強さ比較と #112 の gate へ渡す結果（未実装）
  - [ ] Kadoka Best の入力（融合 score・policy prior・Selective MC の score・routing・残り時間）への接続（未実装）

## 目的

評価関数・盤面 ML・Selective Monte Carlo で得た上位候補を、決定論的な深い探索でも確認する。Monte Carlo の推定だけに頼らず、alpha-beta 系の探索を「最終候補の確認器」として使う。

この文書の範囲は、探索器（根の候補を深く読み直す部分）だけである。Kadoka Best の既定 component へ昇格させるかどうかは、強さ gate（#112）の比較で決める。

## 背景と範囲

- 解決する問題: 浅い読みの最善手が、深く読むと別の手になることがある。その差を、同じ局面で決定的に検出する。
- 対象: 根の合法手の並べ替え、上位候補の深い読み、最善手の一致と値の差の報告。
- 対象外: Monte Carlo の score・policy prior・routing との接続、時間配分（#111）、強さの比較（#112）、学習データの生成。

## 要件

- 同じ深さで全候補を全窓で読むと、同じ深さの `search_root_fixed_depth` と最善手・根の値が一致する。
- NWS を使っても、厳密な候補の値は全窓の値と一致する。
- NWS で最善を超えなかった候補は、真の値以上・最善値以下の上界として記録する。厳密な値とは区別する。
- 期限・ノード上限・キャンセルで止まった検証は、部分的な最善手や値を最善として返さない。
- 合法手が無い（パス・終局）なら、候補無しの完了を返す。合法手が1つなら、その手だけを検証する。
- 同じ入力なら結果は同じになる（決定的）。置換表を使っても最善手と値は変わらない。
- 既存の探索結果（`search_root_fixed_depth`・`negamax_fixed_depth`・反復深化）は変えない。検証は新しい関数として追加する。

## 設計

### 構成要素と責務

- `kadoka::othello::candidate_verification::verify_top_candidates`（`src/kadoka_othello/candidate_verification.hpp`・`.cpp`）:
  - 浅い読みで根の手を並べる（`search_core::search_root_fixed_depth`）。
  - 浅い値の大きい順に並べ、上位 k 件（または全部）を選ぶ。同点は浅い読みの生成順を保つ（`stable_sort`）。
  - 1つ目の候補は全窓で読み、厳密な値にする。
  - 2つ目以降は、今の最善値 `best` を超えるかを、空窓 `[best, best+1]` の根の読みで調べる（NWS）。
    - 上界が `best` 以下なら、その候補は最善にならない。上界として記録する。
    - 上界が `best` より大きければ、全窓で読み直して厳密な値にする。
- `search_core::make_counter`: 文脈（ノード上限・期限・時計）を探索計数へ写す関数。検証と浅い読みで同じ写し方を使うため、無名名前空間から外して公開した（動作は変えない）。

### 順序と同点の扱い

- 候補の検証順は、浅い読みの値の大きい順である。同点は浅い読みの生成順を保つ。
- 厳密な候補だけで最善を更新する。同点の候補は後から出ても最善を置き換えない。そのため、同点の時の最善手は「候補の並びで先の手」になる。
- 同じ深さで全候補を検証すると、並びは `search_root_fixed_depth` の並びと同じになり、最善手も一致する。深さが違う時は、深い読みの同点の中で浅い並びの先の手が選ばれる。

### 入力・出力

- 入力: 根の盤面・手番・`VerificationOptions`（浅い深さ・検証の深さ・top_k・NWS の有無）・`SearchContext`（ノード上限・期限・時計）・任意の置換表。
- 出力: `VerificationResult`。
  - `status`: 停止理由。`Complete` の時だけ検証は完了している。
  - `shallow_best`・`shallow_value`: 浅い読みの最善手と根の値。
  - `verified_best`・`verified_value`: 検証の最善手と厳密な値。
  - `same_best`: 検証の最善手が浅い読みの最善手と一致するか。
  - `value_shift`: 検証の最善手について、深い値から浅い値を引いた差。
  - `candidates`: 検証した候補（浅い値・検証の値・厳密かどうか・NWS で読み直したか）。
  - `nodes`・`null_window_probes`・`re_searches`: 診断。

### 予算と打ち切り

- ノード上限・期限は、浅い読みと検証で別々の計数に掛かる。同じ `SearchContext` を両方に渡すため、上限は各段で同じ値になる。
- 期限が切れていれば、検証を始めずに `Deadline` を返す（新規の深い探索を始めない）。
- 検証の途中で止まったら、検証の最善手・候補を空にする。浅い読みが完了していれば、その最善手と値は `shallow_best`・`shallow_value` に残る。

### 置換表

- 置換表は任意。使う時は浅い読みと検証で同じ表を共有する。表は探索量だけを変え、最善手と値は変えない（テストで確認する）。

## 動作フロー

```mermaid
flowchart LR
    A[根の局面] --> B[浅い全窓の読み]
    B -->|未完了| X[未完了を返す]
    B -->|完了| C[浅い値の順に並べ上位 k 件]
    C --> D[1つ目を全窓で読む]
    D --> E[2つ目以降: 空窓で最善を超えるか調べる]
    E -->|超えない| F[上界として記録]
    E -->|超えた| G[全窓で読み直す]
    F --> H[次の候補]
    G --> H
    H -->|残り| E
    H -->|なし| I[最善手と値を報告]
```

図の意味: 矢印は処理の順。`未完了` と `完了` は浅い読みの停止状態による分岐。

## インターフェース

- 呼び出し元: 今後の Kadoka Best の検証経路（未接続。現在はテストと将来の比較の呼び出しだけ）。
- 呼び出し先: `search_core::search_root_fixed_depth`・`search_core::make_counter`・`strong_search::negamax_pvs_fixed_depth`。
- API・永続化: 永続化はしない。結果は呼び出し側が報告 JSON などへ書く。
- 互換性: 既存の関数の戻り値・既定の挙動は変えない。`make_counter` は公開範囲だけが変わる。

## 失敗時・運用

- 失敗パターン:
  - `shallow_depth` または `verify_depth` が 0: `std::invalid_argument` を投げる。
  - 期限・ノード上限・キャンセル: `status` に理由を書き、最善手・候補は空にする。呼び出し側は `is_exact()` が偽なら結果を最善手として使わない。
- ログ・監視: 診断（ノード数・NWS の回数・再探索の回数）を `VerificationResult` に持つ。
- ロールバック: 呼び出し側が使っていなければ、この lane を外しても探索の既定値は変わらない。

## 検証

- 正常系（`tests/candidate_verification_tests.cpp`・ctest の `kadoka_candidate_verification_tests`）:
  - 同じ深さで全窓・全根手を検証すると、`search_root_fixed_depth` と最善手・各候補の値が一致する（6x6・8x8）。
  - NWS を使っても、厳密な候補の値は全窓と一致する。上界の候補は真の値以上・最善値以下である。上界の経路が実際に通ることも確かめる。
  - 浅さ2・検証深さ4の結果は、深さ4の全窓探索の最善値と一致する。
  - top_k は候補の数を決め、浅い値の大きい順に並ぶ。1件なら浅い最善手をそのまま検証する。
- 異常系:
  - パス・終局は候補無しの完了。合法手が1つなら、その手だけを検証する。
  - ノード上限で止まったら、最善手・候補は空になり、浅い読みの結果だけが残る。
  - 不正な深さは例外になる。
- 決定性: 同じ入力で結果（最善手・値・ノード数）が同じになる。置換表を使っても最善値は変わらない。
- 性能: 今回は計測していない。強さと時間の比較は #112 の gate で行う。

## 未実装（この単位の外）

- iterative deepening と aspiration window を、候補の検証の中で使うこと。今は候補ごとに深さ `verify_depth` を1回だけ読む。
- 6x6 / 8x8 / 10x10 の強さ比較、同時間（wall-clock）での A/B（#152 のみ と #152 + 検証）。
- Kadoka Best の入力（融合 score・policy prior・Selective MC・routing・残り時間）との接続と、結果を別 component として保存すること。

## 関連資料

- 親ページ: [設計書の目次](README.md)
- 関連: [反復深化探索（PVS / NegaScout・aspiration window）](iterative-deepening.md)・[SearchBudget / SearchDeadline](search-budget.md)・[置換表](transposition-table.md)
- 実装: `src/kadoka_othello/candidate_verification.hpp`・`src/kadoka_othello/candidate_verification.cpp`・`src/kadoka_othello/search_core.cpp`（`make_counter` の公開）
- テスト: `src/tests/candidate_verification_tests.cpp`（CMake の `kadoka_candidate_verification_tests`）
