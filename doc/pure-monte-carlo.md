# Pure Monte Carlo AI

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 評価関数・定石・通常探索を使わず、一様ランダム playout の勝率だけで着手を決める純粋モンテカルロ AI（`kadoka.pure_monte_carlo`）を実装する。後続の選択的 Monte Carlo・MCTS 系 AI の比較基準であり、共通 playout 基盤の reference user でもある（#139）。
- 状態: `PureMonteCarloAI`（`src/pure_monte_carlo.cpp`）と共通基盤 `playout`（`src/playout.cpp`）を実装した。時間制限は設定（profile の識別子）だけで変え、コードは複製しない。候補への配分は既定の round-robin に加えて、Gumbel Top-k と Sequential Halving の配分（`GumbelSequentialHalving`、#166）を選べる。既定は無効で、既定の挙動は変えない。
- 最終確認日: 2026-12-23

## 目的と位置付け

「最強の AI」を目指すのではなく、評価関数なしの Monte Carlo だけでどこまで強くなるかを測る基準になる。そのため次の性質を変えないことを目的とする。

- 着手の評価に使うのは、一様ランダム playout の終局結果（勝敗・石差）だけ。
- 合法手の生成、着手、パス、終局判定は `rules` の共通実装を使う（ルール処理は評価ではない）。
- 同じ seed と同じ playout 上限なら、同じ手になる。

## 要素の分担

| 要素 | 所在 | 責務 |
| --- | --- | --- |
| 共通 playout 基盤 | `src/kadoka_othello/playout.hpp`、`src/playout.cpp` | 一様ランダム playout（`run_random_playout`）、成績の集計（`PlayoutStats`、`record_playout`） |
| Pure Monte Carlo 本体 | `src/kadoka_othello/pure_monte_carlo.hpp`、`src/pure_monte_carlo.cpp` | 候補への round-robin 配分、期限・上限の管理、最良手の選択、`IAIEngine` の実装 |
| 時間制限 profile | `pure_monte_carlo_profile_id`、`parse_pure_monte_carlo_profile_id` | `kadoka.pure_monte_carlo.<ms>ms` の識別子と制限時間の相互変換 |
| League 登録 | `src/package_loader.cpp` の `make_native_factory` | profile の識別子から対局ごとの AI 実体を作る |

後続の選択的 Monte Carlo（#75）や MCTS 系は、`playout` 基盤を再利用し、候補の配分（bandit / UCT）だけを差し替える。Pure 版の一様 playout と配分は残す。

## Playout

| 項目 | 内容 |
| --- | --- |
| 手の選び方 | 合法手から一様ランダムに1手（`std::uniform_int_distribution`） |
| パス | 合法手が無い手番はパスし、相手番へ移る |
| 終局 | 両者が続けてパスした時、または盤が埋まった時 |
| 対応盤面 | 6・8・10（共通 I/F。盤面サイズは `Board` の規則に従う） |
| 乱数 | 呼び出し側の `std::mt19937_64` を使う。同じ状態から同じ seed なら同じ終局 |
| 盤面 | 出発局面は複製して使い、呼び出し側の盤面は変えない |

## 候補手の評価と選択

- 合法手の全てを候補にする。候補ごとに `PlayoutStats`（試行数・勝ち・負け・引き分け・視点側の石差の総和）を持つ。
- 勝率は `(勝ち + 引き分け / 2) / 試行数` とする。引き分けは 0.5 勝として数える。
- 最良候補は次の順で決める（`select_best_candidate`）。
  1. 勝率が最も高い候補
  2. 勝率が同じなら、平均終局石差（視点側から見た符号）が大きい候補
  3. それも同じなら、試行数が多い候補
  4. それも同じなら、合法手の順序（添字）が小さい候補
- 試行数が 0 の候補は選ばない。石差は主評価に混ぜず、同点時の tie-break にだけ使う（主評価へ混ぜる設定は持たない）。

## 候補への試行配分

配分方式は `PureMonteCarloConfig::allocation` で選ぶ。既定は `RoundRobin`。

### RoundRobin（既定）

候補を順に1回ずつ playout し、期限か上限に達するまで round を繰り返す。これにより候補間の試行数の偏りを作らない。

- 上限が候補数より少ない時は、先頭側の候補ほど試行が多くなる（上限を候補数以上に置くのが前提）。
- bandit / UCT 方式は使わない（選択的 Monte Carlo 側の責務）。

### GumbelSequentialHalving（#166、既定では無効）

少ない試行数でも最善手を比べやすくするため、Gumbel AlphaZero の root 配分を純粋モンテカルロへ移す。Gumbel の雑音は探索資源の配分にだけ使い、最終的な手の決め方（`select_best_candidate` と同じ規則）は変えない。

1. **Gumbel Top-k**: 候補ごとに Gumbel(0) の標本 `g = -log(-log(U))` を1つずつ引き、`g` の大きい順に `m = min(gumbel_top_k, 合法手数, 試行上限)` 個を選ぶ（`gumbel_top_k` 既定 16）。事前分布は一様とする（純粋モンテカルロに policy が無いため）。
2. **Sequential Halving**: 段階数は `ceil(log2 m)`。各段階で残り候補ごとに `試行上限 / (段階数 × 残り候補数)`（最低 1）回 playout し、成績の順（勝率 → 平均石差 → 試行数 → 添字）で上位の半分（切り上げ）を残す。試行上限が無い時は、1段階あたり候補ごとに 8 回とする。
3. **選択**: 最後まで残った候補の中から `select_best_candidate` と同じ規則で選ぶ。期限切れで途中で止まった時は、その時点で残っている候補から選ぶ。

永久除外の条件: Top-k に選ばれなかった候補は一度も playout を受けず、その手は選ばれない。`gumbel_top_k` を合法手数より小さくした時だけ起きる。診断の `gumbel_candidates` で考慮数を、`halving_rounds` で半減の回数を確認できる。

低予算の fallback: 試行上限が 2 未満（考慮できる候補が 2 未満）の時は round-robin に戻す。`gumbel_candidates` は 0 になる。

固定 seed の再現性: 同じ seed と試行上限なら、Gumbel の雑音も playout も同じ順に引かれ、同じ手になる。

## 時間管理

| 項目 | 決め方 |
| --- | --- |
| 制限時間 | `time_limit_ms`（壁時計、`std::chrono::steady_clock`）。手ごとに開始時刻から数える |
| 対局側の期限 | `input.time_control.decision_deadline` があれば、制限時間と早い方を使う |
| 期限の判定 | 新しい playout を始める前に行う。始めた playout は最後まで実行し、その結果を集計する（1 playout は盤面の残り手数で有限） |
| 試行上限 | `max_simulations` を指定した時は、その数で止める（テストと再現実験用） |
| 単一の合法手 | playout を省略して、その手を返す（`total_playouts` は 0） |
| パス局面 | 合法手が無ければ `Pass` を返す |
| fallback | 期限切れで1回も playout できなかった時は、先頭の合法手を返す（`fallback` を true にする） |

`elapsed_ms` と `simulations_per_sec` は診断用の計測であり、判断には使わない。

### 実測（参考、テストではない）

合成局面（上の8x8・黒番）で、seed 1〜200 の最善手発見率（参照手 (0,0) を選んだ回数）を測った。参照手は 30000 試行の round-robin で求めた。参照の勝率差は 0.08 しかなく、参照自体にも誤差がある。

| 試行上限 | round-robin | Gumbel 配分 |
| --- | --- | --- |
| 32 | 29 / 200 | 42 / 200 |
| 64 | 43 / 200 | 41 / 200 |
| 128 | 46 / 200 | 59 / 200 |
| 256 | 54 / 200 | 81 / 200 |

試行上限 64 では差が無く、他の上限では Gumbel 配分の方が高い。この結果は1局面だけの測定であり、一般の強さの改善を示すものではない。強さの比較は League で行う。

## Profile（時間制限の設定）

AI 実装は1本で、時間制限だけを設定で変える。

| 識別子 | 制限時間 |
| --- | --- |
| `kadoka.pure_monte_carlo.100ms` | 100 ms |
| `kadoka.pure_monte_carlo.500ms` | 500 ms |
| `kadoka.pure_monte_carlo.1000ms` | 1 秒 |
| `kadoka.pure_monte_carlo.5000ms` | 5 秒 |
| `kadoka.pure_monte_carlo.30000ms` | 30 秒 |

識別子は `kadoka.pure_monte_carlo.<ms>ms` の形式だけを受理する。ms は 1 以上 60000 以下の 10 進数で、先頭の 0・符号・空白は拒否する。標準の時間は `kPureMonteCarloStandardTimeLimitsMs` にある。

## 診断と League

- `inspect()` は候補ごとに `value`（勝率、尺度は `WinDrawLoss`、視点は手番）と `policy`（試行割合）を返す。試行数が 0 の候補の `value` は 0.5（中立）、`policy` は 0。
- 診断 `candidate` に、候補ごとの試行数・勝ち・負け・引き分け・平均石差を文字列で入れる。`simulations` に総試行数を入れる。
- `GumbelSequentialHalving` の時だけ、診断 `allocation`（`gumbel_sequential_halving` または `round_robin_fallback`）・`gumbel_top_k`・`gumbel_candidates`・`halving_rounds` を追加する。既定の診断項目は変えない。
- AI League へは `kadoka.pure_monte_carlo.<ms>ms` の package id で登録する（対局ごとに実体を作る）。League の記録項目（candidate 別の試行数・勝率・平均石差、総試行数、simulations/sec）は診断から読める。

## テスト

`src/tests/pure_monte_carlo_tests.cpp`（`kadoka_pure_monte_carlo_tests`）で次を固定する。すべて合成の局面と固定 seed を使う。

- playout の終局は、勝ち・負け・引き分けの合計が試行数と一致し、出発局面を変えない。
- 同じ seed の playout は同じ終局になる。
- 勝率は引き分けを 0.5 勝として数え、平均石差は視点側の符号になる。
- 同点時の tie-break（勝率 → 石差 → 試行数 → 添字）が固定の順序で働き、試行数 0 の候補は選ばれない。
- 合法手が無い局面は `Pass` を返す。合法手が1つの局面は playout を省略する。
- 同じ seed と上限なら、手と候補別の成績が一致する。
- 候補別の試行数の合計が `total_playouts` と一致し、上限ちょうどで止まる。
- 選んだ手は、候補の成績から `select_best_candidate` で決めた手と一致する。
- 6・8・10 の盤面で合法手を返す。
- 制限時間 1 ms でも合法手を返す（fallback を含む）。
- `inspect` は全合法手を候補にし、policy の和は 1 になる。
- profile の識別子は形式を厳密に検査し、標準の時間制限は設定だけで作れる。
- 制限時間 0 と試行上限 0 は拒否する。
- Gumbel 配分: Sequential Halving の段階数・1段階の試行数・半減の規則（切り上げ）が仕様どおりになる。
- Gumbel Top-k は固定 seed で同じ部分集合を返し、k が候補数以上なら全候補を返す。
- Gumbel 配分の試行数は、4 候補・上限 64 で 8 → 16 回の二段になり、上限ちょうどで止まる（24・24・8・8 回）。
- Top-k に選ばれなかった候補は一度も playout されない（永久除外）。
- 試行上限 1 の低予算は round-robin へ戻る（`gumbel_candidates` は 0）。
- Gumbel 配分も同じ seed と上限なら同じ手・同じ成績になる。既定の配分は `RoundRobin`。
- Gumbel の k が 2 未満は拒否する。
- 合成局面（8x8、黒番、合法手 12）で、試行上限 256・seed 1 なら、round-robin は (0,0) を選び、Gumbel 配分は別の手を選ぶ（同じ試行数でも選ぶ手が変わることの確認）。
- 候補の手は盤面の合法手集合と一致する（重複・非合法手なし）。6・8・10 の全てで確かめる（#86）。
- 合法手ごとの統計（試行数・勝ち・負け・引き分け・石差の総和）は、同じ seed と上限なら 6・8・10 の全てで一致する（#86）。

### 共通 playout 基盤のテスト（#223）

`src/tests/playout_tests.cpp`（`kadoka_playout_tests`）で、共通 playout（クローン・合法手・着手・パス・終局・石数）を合成の局面で固定する。学習データは使わない。

- 終局（6・8・10 の全て）: 全マス埋まった盤面は即終局し、石数と勝者が固定される。同数の全埋めは標準・ミゼールのどちらも引き分け。
- 二連続パス（6・8・10）: 白石が無く空きマスだけが残る盤面は、両者とも打てず、黒石数と白 0 の固定結果で終わる。
- パス後に続く終局: 4x4 の上段 `W B B .` は黒番が最初にパスになり、白が (0,3) に打って両者とも打てなくなる。seed によらず黒 0・白 4、勝者は白。ミゼールでは黒が勝つ。白番から始めても同じ結果になる。
- クローン: `run_random_playout` は出発局面を変えない（6・8・10）。
- 石数の整合: 終局の石数は出発の石数以上で、盤の広さ以下（seed 30 通り）。同じ seed は同じ終局になる。
- 成績: 上の固定終局に対する `record_playout` の勝敗と石差（視点側の符号）。

## 未対応

- 石差を主評価に混ぜる設定は持たない。
- biased playout は追加しない（Pure 版は一様ランダムのまま）。
- Gumbel 配分の事前分布は一様のみ。policy prior 付きの Sequential Halving と、fused-score prior 付きの variant は #166 の後続で扱う。
- 時間制限だけで動く Gumbel 配分（試行上限なし）は、段階の試行数を固定値（候補ごと 8 回）にし、全段階が終わった時点で手を決める。残り時間は使い切らない。
- 強さの比較（same simulation / same time ablation、seed 分散、#112 への promotion）は League の実行で行う。
- 実測の simulations/sec を比較する benchmark 本体と、時間増加に対する強さの比較ランは、League の実行で行う（このコミットでは計測値の出力まで）。
