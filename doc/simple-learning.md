# Simple Learning 10x10 軽量モデル（mlp10）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 10x10 向けの軽量な値・方策モデル（固定 architecture `kadoka.simple_learning.mlp10.v1`）の推論・学習・artifact の保存と読み込みを、外部ライブラリ無しの C++ で作る（Parent #155、Root #153、Issue #313）。
- 状態: 推論・CPU 学習・artifact の save/load・互換性検査・対称性検査を `src/simple_learning/` に実装し、`kadoka_simple_learning_mlp10_tests` を ctest に登録した。大規模学習、exact 最善手の教師、package への登録は未対応（後述）。
- 最終確認日: 2026-12-07

## 目的と範囲

- 含む: 入力の符号化、固定 architecture（301 → 128 → 64、policy 101 logits、value 1 tanh）の推論、CPU の SGD 学習の骨格、artifact（ディレクトリ形式）の保存と読み込み、盤面サイズ・MoveEncoding・入力契約の互換性検査、テスト。
- 含まない: BatchNorm と Dropout（v1 では禁止）、探索木、定石、Python・PyTorch・ONNX の依存、package への登録（`doc/capability.md` の許可一覧への追加は package 化の後続）、大規模学習、exact 最善手の教師データ。
- 対象は 10x10 だけ。盤面の一辺が 10 でなければ、符号化・学習・読み込みのすべてで拒否する。

## 入力と符号化

常に手番側の視点で符号化する。入力は 301 次元の float32 で、並びは次のとおり。

| 区間 | オフセット | 長さ | 内容 |
| --- | --- | --- | --- |
| own | 0 | 100 | 手番側の石（row-major: 位置 = 行 × 10 + 列） |
| opponent | 100 | 100 | 相手側の石 |
| legal | 200 | 100 | 手番側の合法手（マスク） |
| phase | 300 | 1 | 空きマス数 ÷ 100 |

- 手番側専用の plane は持たない。色反転と手番反転をした同じ局面は、同じ入力と同じ合法性マスクになる（`encode_position` の対称性テストで固定）。
- 手の表現は既存の `kadoka.move.row_col.v1`（#407）を使う。policy の添字は 0〜99 が row-major の位置、100 が pass。
- 合法手が無い時だけ pass（添字 100）が選べる。それ以外では pass は選べない。
- 入力契約は既存の `kadoka.core_state.v1` の意味で読む。

## 固定 architecture

| 層 | 形（出力 × 入力） | 活性化 | 要素数 |
| --- | --- | --- | --- |
| dense1 | 128 × 301 | ReLU | 38,656 |
| dense2 | 64 × 128 | ReLU | 8,256 |
| policy | 101 × 64 | なし（raw logits） | 6,565 |
| value | 1 × 64 | tanh | 65 |

合計は 53,542 要素（重みと偏りの合計）。

- policy は raw logits を保存する。runtime は softmax を使わず、合法性マスクを掛けた後の argmax で手を選ぶ（同点は小さい添字）。softmax は学習の交差エントロピーだけで使う。
- value は手番側視点の期待 WDL で、範囲は [-1, 1]（勝ち +1・引き分け 0・負け -1）。石数の差をそのまま入れない。
- 重みの初期化は Xavier/Glorot uniform。乱数は自前の SplitMix64 を使い、処理系の分布実装に依らず同じ seed で同じ重みになる。偏りは 0。

## artifact の形式

`save_artifact` が書き出し、`load_artifact` が読む。ディレクトリ構成は次のとおり。

```text
simple_learning_10x10/
  manifest.json        各ファイルのサイズと sha256（最後に書く）
  model.json           engine・architecture id・参照先・model_id
  metadata.json        model_id・seed・学習の件数と更新数（seed は文字列）
  input_contract.json  入力契約・盤面の一辺（10）・入力の並び・MoveEncoding
  network.json         形式・dtype・層・活性化・tensor order・MoveEncoding・重みの参照と sha256
  weights.f32          canonical tensor order の little-endian IEEE float32
```

tensor order は次の順で固定する（row-major、[出力, 入力] の形）。

1. dense1.weight [128, 301]
2. dense1.bias [128]
3. dense2.weight [64, 128]
4. dense2.bias [64]
5. policy.weight [101, 64]
6. policy.bias [101]
7. value.weight [1, 64]
8. value.bias [1]

読み込み（`load_artifact`）は次の順に検査し、一つでも違えば例外（`runtime_error`）で拒否する。

1. manifest に載るファイル名は既知のものだけで、必須の 5 ファイルが揃う。各ファイルのサイズと sha256 が一致する。
2. input_contract: 形式・入力契約の名前・盤面の一辺（10）・入力の長さ・MoveEncoding の版・視点が一致する。
3. model.json: engine・architecture id・参照先・model_id が一致する。metadata.json の model_id も一致する。
4. network.json: 形式・版・architecture id・dtype（f32）・endianness（little）・入力の長さ・MoveEncoding・tensor order（名前と形）・重みの要素数・バイト数・sha256 が一致する。
5. weights.f32: バイト数が要素数 × 4 と一致する（切り詰めと余分なバイトを拒否）。NaN と Inf を拒否する。

保存（`save_artifact`）は、形・有限性・model_id を検査してから書く。既存の manifest.json があれば上書きせず拒否する。

## 学習

- CPU のみ。1 例ごとに SGD で全重みを更新する（逆伝播を自前で実装）。
- policy の損失は合法な添字だけの softmax の交差エントロピー。目標は同値の最善手へ一様に質量を配る（exact の最善手が複数ある時の規則）。
- value の損失は tanh 出力と WDL 目標の二乗誤差。
- 例の順番は SplitMix64 の seed で Fisher-Yates により決める（同じ seed なら同じ結果）。
- 学習は入力と目標を検査する（目標の合計は 1、合法でない添字に質量を置かない、value は [-1, 1]）。
- 現状の合成データ（`make_synthetic_examples`）は、ランダムな自己対局の局面に、policy は合法手への一様分布、value は終局の石数から求めた WDL を付ける。配線と決定性を確かめるためだけに使い、大規模な学習には使わない。exact 最善手の教師は未導入。

## 測定（この環境の実測）

計測環境: 本リポジトリのビルド（Release、`-O3`）、CPU のみ。`scratchpad` の計測プログラムで測った（リポジトリには含めない）。

| 項目 | 値 |
| --- | --- |
| パラメータ数 | 53,542 |
| weights.f32 のバイト数 | 214,168（約 209 KiB） |
| artifact 全体（6 ファイル）のバイト数 | 216,814（約 212 KiB） |
| 推論 1 回（forward のみ） | 27.5 µs |
| 符号化 + 推論 + 合法手の選択（1 手分） | 30.6 µs |
| save（書き出し） | 2.4 ms |
| load（読み込みと全検査） | 1.7 ms |

artifact のサイズは 1 MiB 未満（テストで検査）。推論は決定的で、同じ入力と重みなら同じビットの結果になる。

## 検証（テスト）

`src/tests/simple_learning_mlp10_tests.cpp`（`kadoka_simple_learning_mlp10_tests`）で次を確かめる。

- 固定 architecture の要素数と static_assert の一致。runtime 側に写した MoveEncoding・入力契約の識別名が Creator 側の定義と一致する。
- 固定 seed の初期化が再現する（同じ seed はビット一致、違う seed は不一致）。Xavier の範囲に入る。
- 符号化: 初期局面の石数・合法手・段階（96 ÷ 100）。全マスが埋まった局面では pass だけが選べる。盤面の一辺が 8 なら拒否する。
- 対称性: 色反転と手番反転をした局面は、入力と合法性マスクが一致する（20 局面）。
- 推論の決定性と有界性。選択は合法な添字の中の最大 logit で、同点は小さい添字。
- save/load の往復はビット一致。推論結果も保存の前後で一致する。既存の artifact は上書きしない。
- 互換性: 盤面の一辺 8・MoveEncoding の版違い・入力契約の名前違い・tensor の形違い・model_id 不一致を拒否する。
- 破損: 切り詰め・余分なバイト・欠落・NaN（sha256 を作り直して NaN の検査そのものを通す）を拒否する。
- 学習: 逆伝播の解析的勾配を有限差分と比べる（活性な ReLU を選んだ 8 つの重みと偏り）。同じ seed の学習はビット一致する。小さい合成データでは最後の epoch の損失が初回より小さい。不正な設定と例を拒否する。
- 目標の検査: 合法でない添字・重複・空・範囲外の value を拒否する。同値の最善手は一様に配る。

## 未対応と残り

- package（`src/package*.cpp`）と manifest への登録、`src/capability.cpp` の許可一覧への追加は未対応。artifact は独立したディレクトリとして読み書きできる状態まで。
- exact 最善手の教師データ（bitboard exact の結果から同値最善手を求める接続）と、大規模な学習は未対応。
- Creator 側の学習 UI・データ変換への接続は未対応。
- 強さの評価（対局・League 登録）は未対応。
- 親 #155 の残りの作業（教師データと学習の実行、package 化）は後続の Issue で行う。
