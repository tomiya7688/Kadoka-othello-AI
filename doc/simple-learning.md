# Simple Learning 10x10 軽量モデル（mlp10）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 10x10 向けの軽量な値・方策モデル（固定 architecture `kadoka.simple_learning.mlp10.v1`）の推論・学習・artifact の保存と読み込みを、外部ライブラリ無しの C++ で作る（Parent #155、Root #153、Issue #313・#314）。
- 状態: 推論・CPU 学習・artifact の save/load・互換性検査・対称性検査（#313）に加え、学習 run の再現情報・checkpoint と再開・局単位の holdout 評価・artifact への run の version と fingerprint（#314）を `src/simple_learning/` に実装した。Runtime の推論（合法手のみ・pass と 1 手の扱い・決定的な選択・エラーコード）と、10x10 の package（`official/packages/simple_learning/`）を追加した（#315、後述の「推論 Runtime」）。テストは `kadoka_simple_learning_mlp10_tests`・`kadoka_simple_learning_trainer_tests`・`kadoka_simple_learning_runtime_tests` を ctest に登録した。大規模学習、exact 最善手の教師、AdamW は未対応（後述）。
- 識別（#316）: model の同一性は名前やパスではなく fingerprint で判定する。identity fingerprint は盤面サイズ・入力契約・MoveEncoding・architecture・重みから作り、package の読み込みは能力 → 盤面 → 契約 → 重み → 識別子の順に検査する。10x10 以外の盤面は拒否する。
- 最終確認日: 2026-12-19

## 目的と範囲

- 含む: 入力の符号化、固定 architecture（301 → 128 → 64、policy 101 logits、value 1 tanh）の推論、CPU の SGD 学習の骨格、artifact（ディレクトリ形式）の保存と読み込み、盤面サイズ・MoveEncoding・入力契約の互換性検査、テスト。
- 含まない: BatchNorm と Dropout（v1 では禁止）、探索木、定石、Python・PyTorch・ONNX の依存、package への登録（`doc/capability.md` の許可一覧への追加は package 化の後続）、大規模学習、exact 最善手の教師データ、AdamW・ミニバッチの抽出・best checkpoint の選択（後述の「学習 run」の節を参照）。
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

## 学習 run（trainer）

学習の実行は `run_training` が受け持ちます（`src/simple_learning/trainer.hpp`、Issue #314）。1 回の学習を run とし、再現に必要な情報を `run.json` に残し、epoch ごとに checkpoint を書きます。

### run の識別情報

run の fingerprint（`sha256:<64桁>`）は、次の材料を固定の順の `key=value` の行にして sha256 を取ったものです。

| 項目 | 内容 |
| --- | --- |
| trainer | 版（`kadoka.simple_learning.trainer.v1`）と seed 導出規則の版 |
| code | trainer の記述の版。git の commit ではなく、版の文字列から作ります |
| contract | 入力契約・MoveEncoding・architecture（`compute_contract_fingerprint`） |
| recipe | 学習データの Recipe（`dataset_recipe`の文字列）の fingerprint |
| dataset | train と holdout の例の内容（入力・合法性・目標）の fingerprint |
| 盤面 | `othello.board_size=10` |
| モデル・seed | model_id、root seed と用途ごとに導出した seed |
| 最適化・損失 | optimizer（`sgd`）、学習率・value 損失の重み・L2 係数（f32 のビット）、損失の記述 |
| 決定性 | `cpu_sequential_bitwise` |

epoch 数は fingerprint に入れません。目標を延ばして、途中の checkpoint から続けられるようにするためです。run の fingerprint の先頭 16 桁が `run_id` です。`run.json` には、これらに加えて状態（running・completed）、学習と holdout の件数、完了時の holdout の評価を書きます。

### RNG の stream

乱数は root seed から、Issue #455 の `derive_seed`（SeedContext の用途）で用途ごとに導出します。

| 用途 | 使い方 |
| --- | --- |
| parameter_init | 重みの初期化（`initialize_network`）。学習の開始時に 1 回だけ使います |
| dataset_shuffle | epoch ごとの例の並べ替え（Fisher-Yates）。状態を checkpoint に残します |
| minibatch_sampling | 予約です。v1 の逐次 SGD では消費しません。状態は checkpoint に残します |

同じ root seed でも用途が違えば stream を共有しません。augmentation の用途は定数だけ用意し、v1 では使いません。

### 損失と更新

- policy の損失: 合法手だけの softmax に対する交差エントロピーです。目標は同値の最善手へ一様に質量を配ります。
- value の損失: tanh 出力と目標の二乗誤差に `value_loss_weight` を掛けたものです。
- 更新: 例を 1 つずつ SGD で更新します。L2 係数が 0 より大きい時は、更新のたびに重みの行列（偏りは除く）へ `1 − 学習率 × L2` を掛けます（decoupled な減衰）。
- 最適化: v1 は SGD だけです。AdamW は未対応です。最適化の名前と設定は run の fingerprint に入るため、後で追加すると別の run になります。
- 損失の記録: epoch ごとの、例の平均のデータ損失です（policy 交差エントロピーと重み付き value 二乗誤差の平均。L2 の項は含みません）。

### データの分け方（holdout）

学習データは局ごとに渡します。局の番号 g について、`g mod holdout_period` が `holdout_period − 1` の局を holdout にし、残りの局を train にします。同じ局の例が両方に入ることはありません。holdout は学習には使わず、評価だけに使います。

### checkpoint と再開

- 1 epoch が終わるたびに、新しい generation（`checkpoints/gen-NNNNNN`）を書きます。generation は immutable で、同じ番号を上書きしません。
- generation は、一時 directory（`.tmp-gen-NNNNNN`）に `weights.f32` と `checkpoint.json` を全部書いてから、rename で正式な名前にします。途中で止まった一時 directory は読みません。
- checkpoint.json には、run と contract の fingerprint、epoch 数、重みの sha256、損失の履歴（f64 のビット）、stream の状態を書きます。重みは f32 のビットのまま保存するので、読み直しても値は変わりません。
- 再開には、run.json と最新の generation が今の run の fingerprint と contract に一致しなければなりません。次の場合は拒否し、黙って別の generation を使うことはしません。
  - fingerprint・contract が一致しない（別の設定・別の学習データ）
  - 重みのサイズや sha256 が一致しない（切り詰め・改ざんの疑い）
  - epoch 数が目標を超える（目標を下げて再開することはできない）
  - run.json が無いのに checkpoint がある
- 目標の epoch 数に達したら holdout を評価し、run.json を completed にします。途中の重みを artifact にすることはできません（`make_artifact_metadata` が拒否します）。
- 決定性: 一括で学習した結果と、途中で止めて再開した結果は、重み・損失・holdout の評価がビット一致します（テストは 1 epoch ずつ 3 回に分けて再開して確かめます）。
- 耐久性: 書き込みは rename で読む側の一貫性を保ちますが、fsync は呼びません。電源断に対する耐久性は保証しません。

### holdout の評価

`evaluate_holdout` は holdout の例に対して次を集計します。

| 指標 | 内容 |
| --- | --- |
| policy_top1_agreement | 合法手の argmax が、目標で質量を持つ手（最善手）である割合（0 以上 1 以下） |
| policy_cross_entropy | 合法手だけの softmax に対する目標分布の交差エントロピーの平均 |
| value_huber | value の Huber 損失（delta = 1）の平均 |
| value_mae | value の絶対誤差の平均 |
| count | 評価した例の数 |

v1 は best checkpoint の選択を行いません。holdout は選択にも使いません。exact 最善手との照合や phase 別の集計は未対応です。

### 識別子と名前空間（#316）

- `SimpleLearningModel::identity_fingerprint()` は `model_identity_fingerprint(board_size, 入力契約の fingerprint, MoveEncoding の版, architecture id, 重みの fingerprint)` の sha256 です（`sha256:<64桁>`）。行の順は固定で、どれか 1 つでも違えば別の識別子になります。名前は含めません。
- package の読み込み（`load_package_model`）の検査の順は、形式 → `board_size`（10 のみ）→ architecture → `input_contract_fingerprint`（実行時の契約と一致）→ 重み（seed から作る fingerprint）→ `identity_fingerprint` です。どこで違っても拒否し、失敗は `simple_learning.<code>` で始まります。
- package の manifest の `board_sizes` に 10 以外があれば、model を読む前に `simple_learning.unsupported_board` で拒否します（`src/package_loader.cpp`）。
- artifact の保存先は人が読める名前にします。`artifact_namespace_dir` は `<root>/othello/standard/10x10/simple_learning/<run_id>` を作ります（run_id は run fingerprint の先頭 16 桁）。盤面が 10 以外、または fingerprint の形が不正なら拒否します。パスは読みやすさのためで、正しさは `load_artifact` の検査と fingerprint で判定します。
- 昇格（Champion）の識別子は `promotion_identity_key(系統, 盤面, fingerprint)` で作ります（例: `simple_learning/othello/standard/10x10/sha256:...`）。同じ fingerprint でも系統が違えば別の識別子になります。名前の別名（alias）は比較に使いません。

### artifact の version

`ArtifactMetadata` は `trainer_version`・`run_id`・`run_fingerprint` を持ちます。3 つは揃えて設定するか、3 つとも空にします。空の時は metadata.json に書かないので、#313 の artifact と形は同じです。読み込み時、これらは任意です。あれば fingerprint の書式と、run_id が先頭 16 桁であることを検査します。

`init_seed`・`training_seed` は 64bit の値で、10 進数で 20 桁になりえます。読み込みは桁数ではなく u64 の範囲で検査します。

## 推論 Runtime（#315）

推論は `src/simple_learning/runtime.*` と `src/simple_learning/simple_learning_ai.*` に実装する。package の AI 識別名は `kadoka.simple_learning`（`SimpleLearningAI`）。

### 手の導出と手順

`think` は次の順に行う。

| 順 | 条件 | 結果 |
| --- | --- | --- |
| 1 | 盤面が無い | `Error`（`simple_learning.invalid_input`） |
| 2 | 盤面の一辺が 10 でない | `Error`（`simple_learning.unsupported_board`） |
| 3 | 規則が標準でない | `Error`（`simple_learning.unsupported_rules`） |
| 4 | 合法手が 0 | `Pass`（推論しない） |
| 5 | 合法手が 1 | その手を返す（推論しない） |
| 6 | それ以外 | 301 入力を符号化し、ネットワークを通す。出力の有限性を検査し、合法マスクを掛けて argmax（同点は小さい添字）で手を選ぶ |

- 合法手は `compute_legal_mask` が、動的な確保をせず 8 方向の走査で求める。`rules::legal_moves` と同じ結果になることをテストで固定する。
- 符号化（`encode_into`）は `encode_position`（学習側）と同じ値を書く。テストで固定する。
- 返す手は必ず合法手である。固定の重みと同じ盤面なら、必ず同じ手になる（乱数は使わない）。
- value は手の選択に使わないため、`think` では計算しない。inspect も同じ経路で同じ手を返す。
- 1 手の推論の経路は動的な確保をしない（符号化・推論・選択は固定サイズのバッファで行う。テストで確保の回数が 0 であることを確かめる）。

### エラーの扱い

Random への fallback はしない。失敗は例外ではなく、安定したコードの `Error` 判断で返す。

| コード | 意味 |
| --- | --- |
| `simple_learning.invalid_input` | 盤面が無い |
| `simple_learning.unsupported_board` | 盤面の一辺が 10 でない |
| `simple_learning.unsupported_rules` | 規則が標準でない |
| `simple_learning.non_finite_output` | 推論の出力（policy または value）が NaN・Inf |
| `simple_learning.inference_failed` | 想定外の内部の失敗（pass が選ばれる等） |

読み込み時の失敗は例外（`runtime_error`）で、メッセージは `simple_learning.<code>:` で始まる。

| コード | 意味 |
| --- | --- |
| `simple_learning.invalid_model` | 書式が違う・必要な項目が無い・seed が 10 進でない |
| `simple_learning.contract_mismatch` | architecture の識別名が一致しない |
| `simple_learning.weights_fingerprint_mismatch` | seed から作った重みの fingerprint が宣言と一致しない |
| `simple_learning.unsupported_board` | model の `board_size` が 10 でない（package の盤面一覧に 10 以外がある時も同じ） |
| `simple_learning.identity_mismatch` | 宣言の `identity_fingerprint` が、盤面・契約・重みから作った値と一致しない |
| `simple_learning.corrupted_weights` | 重みに NaN・Inf がある（形が違う重みは `invalid_argument` で拒否する） |

### package

- 場所: `official/packages/simple_learning/`（`manifest.json` と `model.json`）。manifest の `board_sizes` は `[10]`、`entry` は `builtin:kadoka.simple_learning`。
- `model.json`（形式 `kadoka.simple_learning.package_model.v1`）は、`init_seed`（文字列の 10 進数）から `initialize_network` で重みを作り、その fingerprint（`sha256:<64桁>`、canonical tensor order の little-endian f32 の sha256）が `weights_fingerprint` と一致する時だけ使う。学習済みの重みはコミットしない。
- `model.json` には `board_size`（文字列 `"10"`）・`input_contract_fingerprint`・`identity_fingerprint` も書く（#316）。これらが無い、または一致しない model は読み込まない。
- 10x10 の許可一覧（`src/capability.cpp`）に `kadoka.simple_learning` を入れた。プレイヤーとして 10x10 の対局に選べる。9x9 など他の盤面と misere は拒否される（`unsupported_board_size`・`unsupported_variant`）。
- Headless では `kadoka_othello_headless <games> 10 - <seed> <black_manifest> <white_manifest>` で指定する。

### latency（この環境の実測）

計測環境: Linux、Release 相当（`-O3 -DNDEBUG`）、CPU のみ。ランダムな自己対局の局面 2000 件（合法手が 2 つ以上の局面、推論を行うもの）で `think` を 1 回ずつ測った（計測プログラムは scratchpad に置き、リポジトリには含めない）。

| 項目 | 値 |
| --- | --- |
| 件数 | 2000 |
| 平均 | 約 26.9 µs |
| 中央値（p50） | 約 26.3 µs |
| p90 | 約 27.3 µs |
| p99 | 約 43.6 µs |
| 最大 | 約 65〜95 µs（2 回の実行） |

推論の本体（forward）と符号化・合法手の導出の合計であり、ヘッダの `last_inference_ns`（Runtime が外側で測る値）と同じ範囲を測っている。

### 計測（telemetry）

`SimpleLearningAI::telemetry()` は、think の呼び出し回数・推論の回数・強制手（推論を省いた回数）・pass の回数・失敗の回数・直近の推論の経過時間（ナノ秒）を返す。経過時間は Runtime が測り、AI の報告は使わない。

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
- 符号化: 初期局面の石数・合法手・段階（96 ÷ 100）。全マスが埋まった局面では pass だけが選べる。盤面の一辺が 8 なら拒否する。100 マスの角（0・9・90・99）と辺の代表マスの自石・相手石の入力は、行優先の添字（row × 10 + col）に入る（#156、`test_corner_and_edge_squares_map_to_expected_indices`）。
- 対称性: 色反転と手番反転をした局面は、入力と合法性マスクが一致する（20 局面）。
- 推論の決定性と有界性。選択は合法な添字の中の最大 logit で、同点は小さい添字。
- save/load の往復はビット一致。推論結果も保存の前後で一致する。既存の artifact は上書きしない。
- 互換性: 盤面の一辺 8・MoveEncoding の版違い・入力契約の名前違い・tensor の形違い・model_id 不一致を拒否する。
- 破損: 切り詰め・余分なバイト・欠落・NaN（sha256 を作り直して NaN の検査そのものを通す）を拒否する。
- 学習 run（#314）: 派生 seed の独立性、局単位の分離（同じ局が混ざらないこと）、run の fingerprint が同一性の項目で変わり epoch 数では変わらないこと、holdout の集計が直接の計算と一致すること、一括の学習と 3 回に分けた再開がビット一致すること、別の run・改ざんされた重みや checkpoint・欠けた run.json・途中の run からの artifact を拒否すること、artifact が version と fingerprint を持って読み直せること（`src/tests/simple_learning_trainer_tests.cpp`）。
- 学習: 逆伝播の解析的勾配を有限差分と比べる（活性な ReLU を選んだ 8 つの重みと偏り）。同じ seed の学習はビット一致する。小さい合成データでは最後の epoch の損失が初回より小さい。不正な設定と例を拒否する。
- 目標の検査: 合法でない添字・重複・空・範囲外の value を拒否する。同値の最善手は一様に配る。

## 未対応と残り

- package の重みは学習済みではない。`official/packages/simple_learning/model.json` は seed 315 から作る固定の重みを宣言する（学習済みの重みはリポジトリにコミットしない）。強さの評価は #317 の suite で行った（対 Obake Kadoka で score 0.6563・下側信頼限界 0.6237・Glicko +123.5。詳細は [regression-10x10.md](regression-10x10.md)）。
- exact 最善手の教師データ（bitboard exact の結果から同値最善手を求める接続）と、大規模な学習は未対応。
- Creator 側の学習 UI・データ変換への接続は未対応。
- 強さの評価（対局・League 登録）は #317 で実装した。学習済みの重みでの評価と、昇格（#5・#398）への引き継ぎは未対応。
- 最適化は SGD だけで、AdamW とミニバッチの抽出（minibatch_sampling の stream の消費）は未対応です。
- value の目標が無い例（policy だけで学習する例）と、sample confidence の重みは未対応です。
- best checkpoint の選択と、その選択に使う validation（holdout とは分ける）は未対応です。
- code fingerprint は trainer の版の文字列から作ります。git の commit は埋め込みません。
- 学習データは合成の自己対局だけです。#312 の Recipe（misere の DatasetRecipe）からの読み込みは、教師データの接続とともに後続で行います。
- 親 #155 の残りの作業（教師データと学習の実行、学習済みの重みの package 化）は後続の Issue で行う。
