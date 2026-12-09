# SeedContext と Seed 導出

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- `SeedContext` は、乱数 stream の identity を root seed・対局 ID・手数・部品 ID・候補番号・用途で表す（#455）。
- `derive_seed` は、文脈を正準な書式の文字列にして FNV-1a 64 bit で畳み、SplitMix64 の仕上げ関数を通す。同じ文脈なら常に同じ値になる。
- 用途（purpose）が違えば、同じ root seed でも独立な stream になる。
- 書式は `kadoka.seed.v1|...` と固定し、文字列は長さ付きで書く。版を変えない限り値は変えない。
- 候補手は手の位置の昇順（`move_position_ascending:v1`）に並べる。この規約は artifact の metadata に名前で残せる。
- 既存の乱数経路（League の対局 seed、`RandomAI`、Obake の `base_seed + i`、relabel など）は、この版では変更していない。移行は別の作業で行う。

## 目的

対局・手・部品・用途ごとに乱数を独立させ、同じ root seed から再現できる replay と、並列実行の順序に依らない結果を得られるようにする。どの乱数がどの文脈から来たかを metadata に記録できる形にすることも目的とする。

## 型

| 項目 | 内容 |
| --- | --- |
| `SeedContext` | `root_seed`・`game_id`・`ply`・`component_id`・`candidate_index`（任意）・`worker_index`（任意）・`purpose`・`derivation_version` |
| `kSeedDerivationVersion` | 導出規則の版。現在は 1 |
| `CandidateOrderPolicy` | 候補順序の規約。現在は `MovePositionAscendingV1` だけ |

`game_id` は対局に依らない用途では空にできる。`component_id` と `purpose` は空にできない。

## 用途（purpose）

| 名前 | 定数 | 用途 |
| --- | --- | --- |
| `move_selection` | `kSeedPurposeMoveSelection` | 手の選択 |
| `rollout` | `kSeedPurposeRollout` | ロールアウト |
| `tie_break` | `kSeedPurposeTieBreak` | 同点の決定 |
| `augmentation` | `kSeedPurposeAugmentation` | データ拡張 |
| `sampling` | `kSeedPurposeSampling` | サンプリング |
| `slime_memory_allocation` | `kSeedPurposeSlimeMemoryAllocation` | Slime の記憶割り当て |
| `random_ai` | `kSeedPurposeRandomAI` | ランダム AI |
| `opening_choice` | `kSeedPurposeOpeningChoice` | 定石 adapter の weighted 選択（[定石 adapter](opening-book-adapter.md)、#326）。evaluator の乱数（#331）とは別の stream |
| `candidate_choice` | `kSeedPurposeCandidateChoice` | 有段者型 AI の候補手の weighted 選択（[候補手の randomizer](candidate-randomizer.md)、#331）。定石の `opening_choice` とは別の stream |

新しい用途を足す時は、この表と定数を同時に更新する。

## 導出規則（v1）

書式は次のとおり。`name=<長さ>:<値>` は文字列、`-` は未指定を表す。

```text
kadoka.seed.v1|derivation=1|root=<root>|game=<len>:<game_id>|ply=<ply>|component=<len>:<component_id>|candidate=<n or ->|worker=<n or ->|purpose=<len>:<purpose>|
```

1. 上の書式の文字列を作る。
2. その UTF-8 バイト列に FNV-1a 64 bit を掛ける。
3. SplitMix64 の仕上げ関数（加算、2 回の乗算と xor-shift）を通す。
4. 結果が 0 なら 1 に置き換える。0 は「OS の乱数を使う」という既存の規約と衝突するため。

乱数生成器は `std::mt19937_64` を導出した seed で作る（`make_seed_rng`）。

## golden vector

`src/tests/seed_context_tests.cpp` で次の値を固定する。

| 文脈 | 書式（抜粋） | seed |
| --- | --- | --- |
| root 42・game `g1`・ply 3・component `kadoka.random`・purpose `move_selection` | `...root=42\|game=2:g1\|ply=3\|...` | 18375019214766560110 |
| 上と同じに candidate 5・worker 2 | `...candidate=5\|worker=2\|...` | 2058891572067869014 |
| component `x`・purpose `random_ai`（他は既定値） | `...purpose=9:random_ai\|` | 14645387274480444020 |

上の文脈で作った `make_seed_rng` の最初の出力は 6473547721619300810 である。

## 独立性

- 用途・部品・対局 ID・手数・候補番号・root seed のどれかが違えば、seed は変わる。
- 区切り文字を含む `game_id`（例: `a|ply=9`）が、別の文脈と衝突しないように長さ付きで書く。
- 候補番号の未指定と 0 は別の文脈として扱う。

## 候補順序の規約

候補手を列挙して抽選や同点決めをする時は、手の位置（行優先の盤面 index）の昇順に並べる（`MovePositionAscendingV1`）。候補の列挙順が実装の都合で変わっても、この規約に従えば結果が変わらない。

## worker と決定論モード

`worker_index` は診断用の情報とする。決定論モードでは stream の identity に使わない（呼び出し側は指定しない）。並列の順序に依らず同じ結果を得るための仕組み（worker 単位の分割と結果の集約順）は、この版では実装していない。

## 既存経路との関係

- League の `game_seed`、`RandomAI`、Obake の `base_seed + i`、relabel の sampler seed は、この版では変えていない。値を変えると既存の seed 付き結果が変わるため。
- 移行する時は、移行先の経路ごとに golden 値の変化を記録し、この文書の版を上げる。
- artifact・replay の metadata への記録は、`serialize_seed_context` の文字列を使う想定。実際の書き出しは移行の作業で行う。

## テスト

`src/tests/seed_context_tests.cpp`（CTest 名 `kadoka_seed_context_tests`）で次を検査する。

- 書式と seed の golden vector、乱数列の最初の値。
- 同じ文脈からの同じ乱数列。
- 用途・部品・対局・手数・候補・root のそれぞれで seed が変わること。
- 区切り文字の衝突がないこと、未指定と 0 の区別。
- 空の purpose・component、未対応の版の拒否。
- 候補順序の名前。

## 未対応（#455 の残り）

- worker 単位の決定論モード（並列の結果の集約順の規約と検査）。
- artifact・replay の metadata への書き出しと、読み戻し。
- 既存の乱数経路への移行（値が変わるため、別の作業で版を上げて行う）。

## 再現用の記録（artifact/replay metadata・#455）

- `seed_replay_json` は、再現に使った文脈（root・対局・手数・構成要素・候補・ワーカー・目的・派生版）と、そこから導いた seed を、1行の JSON にします。数は桁落ちを避けるため文字列で書きます。
- `parse_seed_replay_json` は、記録から文脈を読み、seed を導き直して記録と一致することを確かめます。文脈や seed が書き換えられていれば拒否します。
- 成果物には、この記録を一緒に残します。後から同じ乱数の流れを再現できることを確かめるためです。

## 決定的な実行（ワーカーに依らない seed・#455）

- `worker_independent_context` は、文脈からワーカーの番号を外します。
- 外した文脈から導いた seed は、どのワーカーで走らせても同じです。ワーカーの割り当てで結果が変わる実行を避けたい時に使います。

