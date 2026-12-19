# 10x10 の 4 family regression suite

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 10x10 の 4 family（Evaluate Learning・Simple Learning・Obake Kadoka・Obake Maru）の強さ・character・性能を、同じ開始局面・同じ seed 集合・色の入れ替えで測り、結果を不変の artifact `kadoka.10x10_regression.v1` に残す（Issue #317、Parent #157）。
- 状態: suite の実装（開始局面 64 局面・信頼限界・Simple Learning と Obake の gate・結果 artifact・実行ツール）を追加し、この環境で実測した。Simple Learning の gate は合格。Obake の gate は、Kadoka の校正（randomizer_temperature 1.65 → 0.65・#124）の後に合格（実測）。Evaluate Learning は 10x10 版の package が無く、未対応として記録する。
- 最終確認日: 2026-12-19

## 構成

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| suite 本体 | `src/regression_10x10.cpp`・`src/kadoka_othello/regression_10x10.hpp` | 開始局面・対局・集計・gate・結果 artifact |
| 実行ツール | `src/tools/regression_10x10_main.cpp`（`kadoka_regression_10x10`） | profile を実行して artifact を書く。1 手あたりの確保の回数も実測する |
| テスト | `src/tests/regression_10x10_tests.cpp`（`kadoka_regression_10x10_tests`） | 判定・schema・決定性・fixture・admission |
| fixture | `src/tests/fixtures/regression_10x10/` | Obake の固定 seed の振る舞い（Kadoka・Maru 各 2.6 KB） |

対局は League の仕組み（`run_league_schedule`・Glicko-2・`summarize_league_games`）で行います。League に開始手順（`LeagueRunConfig::opening_moves`、Headless の `HeadlessConfig::opening_moves`）を加え、対局の先頭で開始手順を打ってから AI を呼びます。開始手順を使う時は、`opening_set` に集合の fingerprint が必要です（無ければ拒否します）。

## benchmark profile

| profile | 対象 | 内容 |
| --- | --- | --- |
| `10x10.simple.lightweight.v1` | Simple Learning の昇格 | 探索なし。モデル 1 MiB 未満・latency・確保の上限。Obake Kadoka との対戦 |
| `10x10.evaluate.standard.v1` | Evaluate Learning | 同じ時間・探索の予算で baseline と比べる。**10x10 版の package が無く未対応** |
| `10x10.obake.character.v1` | Obake Kadoka・Maru | target band と振る舞いの回帰。Random・Maru・Kadoka・Simple Learning の総当たり（6 組） |

## 開始局面 artifact（`10x10_opening_set_v1`）

- 64 局面。ply 4〜12。固定 seed（`0x10A0E10C0FFEE`）から、位置の重みで選ぶ強い側とランダムな側を混ぜて作ります。
- パスが必要な手順・終局・合法手が 1 手以下の局面は除き、対称変換（8 通り）で同じになる局面は重複として除きます。
- 強い側は盤面の位置の重みだけを使い、モデルを使いません。そのため `source_model_fingerprints` は空です。
- fingerprint は出所（seed・生成器）を含む sha256 です。現在の値は `sha256:afad32f6eac0630bb0b4b21d3b0885e074fa3ab93f53d5d5b831358454ccd5b2` で、テストが固定します。変えるときは v2 として別の artifact にし、過去の結果と混ぜません。

## schedule

- 1 対 = 同じ開始局面・同じ seed で、色を入れ替えた 2 局。信頼区間は対を 1 標本として計算します（色の偏りを打ち消す）。
- 決定的な AI（Simple Learning）は開始局面 × 色の入れ替え。確率的な Obake は、これに seed 集合を掛けます。1 つの seed 集合が 64 対です。
- 最小の証拠は 256 対（seed 集合 4 つ）。信頼区間が 0.5 から外れなければ 2 倍ずつ増やし、標準の上限は 2048 対です。上限でも 0.5 をまたぐ時は「未判定」です。「256 paired-game 相当」は、2 局を 1 対として 256 対（512 局）と解釈しました。
- seed の列は決定的で、個数を増やしても先頭の値は変わりません。holdout の seed は主評価と別の領域から作ります。

## 信頼限界

- 対の得点（0・0.25・0.5・0.75・1）の平均と、不偏分散から求めた標準誤差で、`平均 ∓ z × 標準誤差` を 0〜1 に収めます。z は片側 95% の 1.645。
- 標本が 0 なら 0〜1、1 なら分散が決まらないので 0〜1 とします。

## strength gate（Simple Learning Candidate）

全ての検査を満たした時だけ合格です。`Pass`・`Fail`・`Undetermined`（未判定）・`Unsupported`（未対応）のいずれかになり、合成は Unsupported > Fail > Undetermined > Pass の順です。

| 検査 | 合格の条件 | それ以外 |
| --- | --- | --- |
| score の下側信頼限界（対 Obake Kadoka） | 256 対以上で下限が 0.5 を超える | 上限が 0.5 以下なら Fail、区間が 0.5 をまたぐ・証拠不足なら Undetermined |
| Glicko の差 | Simple Learning の rating − Kadoka の rating > 0 | Fail |
| RD | 120 以下 | Undetermined |
| 不正な提案・失敗 | 0 | Fail |
| holdout | 別 seed の score が主評価の score − 0.10 以上 | 未実施は Undetermined、下回れば Fail |
| モデルの大きさ | 1 MiB 未満（f32 の parameter 数 × 4 バイト） | Fail。測れなければ Undetermined |
| latency（p95・絶対） | profile の上限（2000 マイクロ秒）以下 | Fail |
| 1 手あたりの動的確保 | 0 | Fail。未実測は Undetermined |
| latency（Champion との相対） | 同じ環境で baseline の 1.5 倍以下 | baseline が無ければ対象外。環境が違えば Undetermined |
| 実行環境の fingerprint（#402） | 入力がある | Undetermined |

Evaluate Learning の gate（#97 と、10x10 の standard pool での監視）は、`evaluate_evaluate_gate` が常に `Unsupported`（理由 `evaluate_learning_10x10_package_missing`）を返します。推測で合格・不合格を作りません。

## Obake の gate

単純な優勢では昇格しません。Random・Maru・Kadoka・Simple Learning の総当たりから、同じ pool の rating を作ります。

| 検査 | 内容 |
| --- | --- |
| 順序（直接対戦） | Kadoka 対 Maru の下側信頼限界が 0.5 を超える（Maru < Kadoka） |
| 順序（rating） | Maru の rating < Kadoka の rating |
| Maru の帯 | Random の近傍（±120、暫定）かつ Kadoka 未満（[target-band gate](character-band-gate.md)） |
| Kadoka の帯 | Maru より上かつ通常の学習 AI（Simple Learning）より下。さらに Random + 400 を超えたら reject（強くなりすぎも不合格） |
| fixed-seed の振る舞い | 16 局面 × 12 回の記録が fixture と一字一句一致する |
| diversity の下限 | 0.30 以上（異なるマスの数 ÷ 呼び出し数） |
| 不正な試行の分布 | 1 呼び出しあたり 0.25〜1.25 の範囲 |
| reject-memory | 同じ盤面が続く間、初回は推定なし・2 回目以降は推定あり |
| character の投了率 | 0.02 以下（再試行の上限による投了は性格の一部なので、範囲で見る） |

帯・範囲・下限の数値は、下の実測 1 回から決めた**暫定値**です。測定を重ねたら見直します。

## 結果 artifact（`kadoka.10x10_regression.v1`）

`kadoka_regression_10x10 run <profile> <out.json> --packages official/packages [--fixtures <dir>] [--max-pairs N]` が書きます。既存のファイルは上書きせず（排他的に作成）、書いた後は読み取り専用にします。

含む内容: suite と profile の版、参加者ごとの fingerprint（package・実効設定・参加者）、`RatingPoolKey`、開始局面の fingerprint、seed 集合の fingerprint、実行環境の fingerprint、時間設定と実効設定の fingerprint、対数・勝敗・score・信頼区間、Glicko の rating・RD・差、石差、latency の中央値と p95、失敗率、不正な提案、モデルの大きさ、character の指標、gate の結果と理由。

fingerprint は 2 つあります。

- `result_fingerprint`: 決定的な内容（latency・資源の実測・gate を除く）の sha256。同じ入力（同じ seed・開始局面・参加者）なら、何度実行しても同じ値になります。
- `report_fingerprint`: 全体（latency・gate を含む）の sha256。

## 実測（この環境）

環境: `compiler=gcc-13.3;os=linux;pointer_bits=64;assertions=off;optimized=1;hardware_threads=4`。Release ビルド。

### Simple Learning（`10x10.simple.lightweight.v1`）: 合格

| 項目 | 値 |
| --- | --- |
| 対数・対局数 | 256 対・512 局（最小の証拠で判定が付いたため、増やしていない） |
| 勝・分・負（対 Kadoka） | 326・20・166 |
| score | 平均 0.6563、下側信頼限界 0.6237（> 0.5） |
| Glicko の差 | +123.5（Simple Learning 1561.8、Kadoka 1438.2、RD 62.5） |
| holdout（別 seed・128 対） | 平均 0.6328（主評価 − 0.10 以上） |
| 不正な提案・失敗 | 0・0 |
| モデルの大きさ | 214168 バイト（1 MiB 未満） |
| latency | 中央値 約 32 マイクロ秒、p95 約 35〜47 マイクロ秒 |
| 1 手あたりの確保 | 0 |

注意: package の重みは学習済みではなく、seed 315 から作る固定の重みです。参照の Obake Kadoka は 10x10 で Random よりも弱く出ます（下記）。「Kadoka を上回る」ことは確かめられましたが、強い AI であることは意味しません。

### Obake（`10x10.obake.character.v1`）: 合格（校正後・#124）

6 組 × 256 対（計 3072 局）。Kadoka の `randomizer_temperature` を 1.65 から 0.65 に校正した後の測定です（`--fixtures` を付けて、固定 seed の fixture も検査）。

| 組（先に書いた側から見た score） | 平均 | 区間 |
| --- | --- | --- |
| Kadoka 対 Maru | 0.6045 | 0.5668〜0.6422 |
| Kadoka 対 Random | 0.4893 | 0.4535〜0.5251 |
| Maru 対 Random | 0.4258 | 0.3908〜0.4608 |
| Simple Learning 対 Kadoka | 0.5781 | 0.5437〜0.6125 |
| Simple Learning 対 Random | 0.5830 | 0.5498〜0.6162 |
| Simple Learning 対 Maru | 0.6650 | 0.6316〜0.6985 |

rating は Maru 1459.2・Kadoka 1551.7・Simple Learning 1689.8。Kadoka 対 Maru は 303 勝・13 分・196 敗（512 局）。

| 検査 | 結果 |
| --- | --- |
| Kadoka は Maru より強い（score の下限 0.5 超・rating の順序） | pass（下限 0.5668・1551.7 > 1459.2） |
| Maru は Random 近傍（Random との距離 95.1、半径 120 以内） | pass |
| Kadoka は Maru より上・Simple Learning 参照より下 | pass（参照 1689.8） |
| Kadoka は Random + 400 を超えない（上限 400） | pass |
| fixture（Kadoka・Maru の固定 seed の trace） | pass（`matches`） |
| diversity・不正な試行・reject の記憶・投了率 | すべて pass |

**残る注意**: Kadoka は Random に対して 0.4893（ほぼ互角）です。rating の上では Maru より強く、Simple Learning より弱いですが、直接対戦の強さは Random とほぼ同じです。帯の判定（rating）は満たしますが、「Maru より明確に強い」という直接対戦の印象は弱いです。

校正の前（`randomizer_temperature` 1.65）の実測は、Kadoka 対 Maru 0.4375（0.4009〜0.4741）で、順序の検査は不合格でした。温度を下げると Kadoka の選択が決定的になり、Maru より強くなります。校正の手順と全候補の値は [obake-kadoka.md](obake-kadoka.md) の「強さの校正（#124）」を参照してください。

### Evaluate Learning（`10x10.evaluate.standard.v1`）: 未対応

10x10 版の package（`official/packages/` に Evaluate Learning が無い）が無いため、対局せず、gate は `Unsupported` を記録します。10x10 の許可一覧（`doc/capability.md`）にも Evaluate Learning は入っていません。package 化された時点で `run_evaluate_standard_suite` を実装します。

## 対局数を抑えた理由

標準の上限は 2048 対ですが、この環境では最小の 256 対（Simple Learning は 2.6 秒、Obake は 6.3 秒）で判定が付きました。判定が付いた時点で止める段階実行なので、これ以上増やしていません。上限（2048 対）まで増やす経路は `--max-pairs` で選べます。

## admission regression

strength の suite とは別に、次をテストで固定します（`kadoka_regression_10x10_tests`）。

- 対応する 3 family（Simple Learning・Obake Kadoka・Obake Maru）は 10x10 の Player と Benchmark で開始できる。
- Random は 10x10 の Player では拒否し、内部の Benchmark では宣言に従って許可する。
- 盤面違い（Simple Learning を 8x8 へ）は拒否する。
- 盤面違いのモデルの読み込みの拒否は [Simple Learning](simple-learning.md) のテストが固定している。

## package の修正

`official/packages/simple_learning/model.json` に `model_kind` と `engine` を足しました。League は package の同一性を作る時に、model.json を共通のモデル記述（`model_id`・`model_kind`・`engine`）として読むためです。無いと League の参加者として読み込めませんでした。重み・fingerprint は変えていません。

## 未完了

- Evaluate Learning の 10x10 版（package・gate の実測）。
- 帯・範囲の数値の見直し（実測を重ねてから）。
- 昇格（#5・#398）での、評価した exact Candidate fingerprint の引き継ぎは、昇格側の作業。
