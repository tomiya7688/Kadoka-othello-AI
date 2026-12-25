# KLENT 型 regularized self-play（Candidate 学習器）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 探索（search-in-training）に依存せず、正則化した model-free self-play で policy と action-Q を学習する KLENT 型の学習器を、Kadoka Best の Candidate 学習レーンとして比較できるようにする（Issue #171、Parent #152、関連 #77・#95・#170・#5）。
- 状態: 目標方策（逆 KL・エントロピー正則化の閉形式）・λ-return・action-Q head・joint 損失の SGD・正則化した方策からの自己対局・既存の trainer へ渡す経路を `src/simple_learning/klent.{hpp,cpp}` に実装した。テストは `kadoka_simple_learning_klent_tests` を ctest に登録し、合成データだけで確かめる。
- 未対応: state diversification（開始局面の reset・hard-example pool・curriculum）、同一 compute の学習曲線、#152 search 内での強さ比較、#5 の promotion gate。大規模な学習と実対局の計算は行っていない。
- 最終確認日: 2026-12-25

## 目的と範囲

- 含む: 目標方策の構成（逆 KL とエントロピーの正則化）、λ-return、action-Q head（trunk を共有）、policy・value・action-Q の joint 損失の 1 回の SGD、正則化した方策からの合成の自己対局、局単位の例を既存の `split_by_game` と `train` に渡す変換、テスト。
- 含まない: Network の architecture と artifact 形式の変更（`kadoka.simple_learning.mlp10.v1` は変えない）、探索（PUCT・Gumbel）、大規模な学習、state diversification、Mine Learning 側の実装（#462 で別に扱う）。
- 本番推論で探索を捨てる設計ではない。学習器として強い policy/Q を安価に作れれば、#152 の search prior/value として使う。

## 設計

### 構成

- policy head と value head は既存の `Network`（`simple_learning/mlp10`）をそのまま使う。
- action-Q head は `KlentHeads`（101 x 64 の重みと 101 個の偏り）として別に持つ。`Network` の trunk（第二隠れ層、64 次元）を共有し、artifact には入れない。よって既存の artifact・package・推論の経路は変わらない。
- 「policy と action-Q の joint 学習」は、3 つの head の勾配を trunk（第二隠れ層）で足し合わせて 1 回の SGD で更新する形で実現する。

### 目標方策（逆 KL とエントロピーの正則化）

- 目標は次の最大化の解として閉形式で与える。

  max over π of E_π[Q] − α·KL(π ‖ π_ref) + β·H(π)

- 解は π(a) ∝ exp((Q(a) + α·log π_ref(a)) / (α + β))。π_ref は現在の policy logits を合法手だけで softmax したもの。
- α は逆 KL の係数（`reverse_kl_weight`）、β はエントロピーの係数（`entropy_weight`）。どちらも論文の値に固定せず、Othello 向けに sweep できるよう呼び出し側が指定する。
- α = 0 なら Q の softmax、β = 0 なら参照方策そのもの（Q が一様な時）になる。

### λ-return

- 報酬は終局まで 0。最後の時刻は終局の値で bootstrap する。
- G_{T−1} = r + γ·b、それより前は G_t = r_t + γ·((1 − λ)·b_t + λ·G_{t+1})。b_t は打った側の視点での次の局面の値。
- λ = 1 がモンテカルロ、λ = 0 が 1 手先の値になる。

### 損失

- policy: 合法手の softmax と目標方策の交差エントロピー。
- value: tanh 出力と終局の WDL（手番側視点）の二乗誤差（既存の trainer と同じ目標）。
- action-Q: 実際に打った手の Q と λ-return の Huber 損失（δ = 1）。他の手の Q は更新しない。
- 総損失 = policy + `value_loss_weight`·value + `q_loss_weight`·Q。

### 自己対局

- 初期局面から、各手番で目標方策を求め、その分布から手を 1 つ選ぶ（pass は合法手が無い時だけ）。
- 手の選択は SplitMix64 の seed で決まるので、同じ seed・同じ重みなら同じ局になる。
- 各局面について、value の目標は終局の WDL、Q の目標は打った手の λ-return（[-1, 1] に丸める）。

### 既存の学習器への経路

- `to_training_games` で局ごとの例の `base`（入力・合法性・方策の目標・value の目標）を取り出す。
- その結果は既存の `split_by_game`（局単位の holdout）と `train`（既存の SGD）にそのまま渡せる。Candidate の登録（#216）・checkpoint（#314）の仕組みは変えていない。

## 検査

- `kadoka_simple_learning_klent_tests` が次を確かめる（すべて合成データ）。
  - α = 0 の目標方策が Q の softmax になり、β の温度に従う。Q が一様で β = 0 なら参照方策に一致し、β > 0 なら π_ref^(α/(α+β)) になる。
  - λ-return の λ = 1（モンテカルロ）・λ = 0（1 手先）・混合の手計算。
  - 設定と head の検査、head の初期化が seed で決まる。
  - 合成の自己対局で、打った手は合法、目標方策の合計は 1、同じ seed なら同じ結果。
  - 1 例の joint 損失が学習で減り、打った手の Q 以外の行は変わらない。合法でない手は拒否する。
  - KLENT の学習が seed で再現し、既存の `split_by_game` と `train` に渡せる。
  - 空の例と epoch 0 は拒否する。

## 比較計画（未実施）

- 同一 training compute で、現在の Evaluate Learning pipeline・AlphaZero/PUCT 型の教師・Gumbel/progressive・KLENT candidate を比べる。
- state diversification（normal 初期局面・dataset からの中盤/終盤 reset・exact endgame の curriculum・hard-example pool・board-size 別 curriculum）は未実装。reset 局面の provenance を保存する規則を、実装時に決める。
- #152 の search stack へ載せた強さの比較と、#5 の promotion gate は、学習の計算を回せる段階で行う。

## 関連文書

- [Simple Learning 10x10 軽量モデル（mlp10）](simple-learning.md)：Network・trainer・checkpoint の仕様。
- [Kadoka Best 昇格ゲート](kadoka-best-promotion-gate.md)：Candidate の昇格の判定。
