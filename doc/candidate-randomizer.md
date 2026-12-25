# 候補手の randomizer（top-candidate weighted randomizer と seed replay）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIを毎回同じ手にせず、同程度の良手の中から人間らしい揺らぎを持って選ぶ。ただし評価器を壊す明確な悪手は選ばない（Issue #331）。明確な差がある時は揺らさず、近似した候補だけに作用させる（Issue #106）。
- 状態（#107 で強さ帯 profile `low`・`medium`・`high` と Glicko-2 校正の仕組みを追加。実対局の測定は未実施）: 候補の並べ替え（安定順）、eligibility cutoff、softmax 方式・rank 重み方式・決定論方式の選択、one-move fast path、seed の用途 `candidate_choice`、診断（確率の出力）、profile の fingerprint は実装済み。
- 最終確認日: 2026-12-25
- 関連文書: [中盤評価器](midgame-evaluator.md)、[偶数理論 / parity evaluator](parity-evaluator.md)、[終盤評価器](late-evaluator.md)（score を渡す側）、[ScoreValue](score-value.md)、[SeedContext と Seed 導出](seed-context.md)、[定石 adapter](opening-book-adapter.md)（#326 の weighted 選択と別の stream）。
- 範囲: 候補ごとの score（`ScoreValue`）を受け取り、1 手を選ぶ純粋関数。盤面・戦略 feature は見ない。
- 対象外: 候補の score を作ること（#328〜#330 の仕事）、強さの最終調整（#333・#441）、IAIEngine への接続（未接続）、tie の epsilon 判定（導入しない）。

## 入口と基本フロー

```text
候補手ごとの ScoreValue（評価器が出した値）
  -> 有限性・尺度の揃い・手の重複を検査（fail closed）
  -> score の降順・同点は座標の昇順に並べる（安定順）
  -> best との gap と相対 gap を求める
  -> 件数・絶対 gap・相対 gap の閾値で対象（eligible）を決める。best は必ず対象
  -> 候補が 1 つだけ、または対象が best 1 手だけなら確率 1 で返す（乱数を使わない。明確差では不発）
  -> Deterministic なら先頭を返す（乱数を使わない）
  -> Softmax または RankWeights の確率を作り、seed の stream から 1 つ乱数を引いて選ぶ
```

randomizer は戦略 feature を再評価しない。危険性は評価器の score に反映させ、randomizer は「良手の集合の中で揺らす」ことだけを担当する。

## 入力

- 候補手（`RandomizerCandidate`）は `move`（手の位置）と `score`（`ScoreValue`）だけを持つ。
- 候補の `score.value` は有限でなければならない（NaN・±inf は拒否する）。
- 候補の尺度（`semantic`・`perspective`・`certainty`・`scale_id`）は全て揃っていなければならない。揃わない候補は混ぜず、拒否する。
- 手の位置は候補の中で重複してはならない。
- 候補が空なら拒否する。パスは呼び出し側で扱い、randomizer には渡さない。

## eligibility（cutoff）

best の score を `B`、候補 `i` の score を `s_i` とすると、次の値で判定する。

```text
gap_i          = B - s_i                      （0 以上）
relative_gap_i = gap_i / max(|B|, 1.0)
```

profile は次の 3 つを持てる。指定しない項目は無効になる。

| 項目 | 意味 |
|---|---|
| `max_absolute_gap` | `gap_i` がこの値を超えた候補は確率 0 |
| `max_relative_gap` | `relative_gap_i` がこの値を超えた候補は確率 0 |
| `max_candidates` | 安定順の先頭からこの件数までだけを対象にする |

gap は安定順で単調に増えるため、対象になる候補は常に先頭からの連続した範囲になる。best は gap 0 なので必ず対象になる。差が overflow して `+inf` になった候補も対象外にする。

## 選択方式

1 つの profile は 1 つの方式だけを使う。softmax と rank 重みは混ぜない。

- **Deterministic**: 安定順の先頭（最高 score、同点は座標の小さい方）を返す。乱数を消費しない。CI・replay・debug に使う。
- **Softmax**: 対象の候補について `p_i ∝ exp((s_i - B) / T)` とする。
  - `B` を引くため指数は 0 以下で、overflow しない。
  - 指数は `kExponentFloor`（-700）で下から丸め、exp の underflow を避ける。
  - `T` は 0 より大きい有限値（validate で検査する）。`T = 0` 相当は Deterministic を使う。
  - 確率は合計で正規化し、有限でなければ例外にする。
- **RankWeights**: 対象の候補を順位（0 が best）で `rank_weights[rank]` の重みにする。score の尺度に依存しない。score の尺度がまだ校正されていない初期段階向け。先頭の重みは正でなければならない。

## 近似候補だけに作用する（#106）

- 「明確差では不発」: 対象（eligible）が best 1 手だけの時は、方式が Softmax・RankWeights でも乱数を引かず、best を返す（`rng_draws = 0`）。閾値の外の候補を含めて評価器の出力は変えない。
- 「near-equal で多様化」: 対象が 2 手以上の時だけ、従来どおり seed の stream から 1 回乱数を引いて選ぶ。
- 「zero mode 一致」: `deterministic`（randomizer=0 に当たる）は近似候補があっても best を返し、seed の有無に依らず同じ結果になる。
- 「legal-only」: `select_candidate` は合法性を見ない。呼び出し側は `validate_legal_candidates` で候補が現局面の合法手だけであることを確認してから渡す。非合法な手が 1 つでもあれば `std::invalid_argument` で拒否し、別の手へ逃げない。
- 「deterministic replay」: 同じ seed と同じ候補集合なら同じ手が出る（既存の replay 規則）。
- 必須項目: score gap threshold（`max_absolute_gap`・`max_relative_gap`）、temperature（`temperature`）、candidate cutoff（`max_candidates`）、fixed seed（`candidate_choice` の stream）。

## 同点・安定順

- 並べ替えは `score` の降順、同点は手の行・列の昇順とする。入力の順序に依存しない全順序になる。
- 同点の扱いは exact な等号だけとする。epsilon による同点判定は導入しない（導入する時は profile の fingerprint に含める）。
- 等しい score の候補は Softmax では等しい確率になる。RankWeights では安定順の座標で順位が決まる。

## seed と replay（#386 の seed 階層）

- 乱数の stream は `SeedContext` の用途 `kSeedPurposeCandidateChoice`（`candidate_choice`）で作る。`root_seed`・`game_id`・`ply`・`component_id` は呼び出し側が与える。
- `purpose` は関数の中で `candidate_choice` に置き換える。定石の `opening_choice`（#326）とは別の stream になる。
- `candidate_index` と `worker_index` を指定すると拒否する。1 つの選択点につき stream は 1 つだけであり、候補の順序や worker の割り当てで乱数列が変わらないようにするため。
- 乱数は 1 選択あたり 1 回だけ引く。`[0, 1)` の値を `mt19937_64` の上位 53 bit から作り、確率の累積和と比べる。処理系の分布実装には依存しない。
- 候補が 1 つだけの時と Deterministic の時は乱数を引かない（`rng_draws = 0`）。
- 累積和の誤差で選べなかった時は、確率が正の最後の候補を選ぶ。確率 0 の候補は選ばない。

## 安全性

- 対象外（閾値を超えた候補）の確率は厳密に 0 になり、選ばれない。
- 非有限の score、尺度の不一致、手の重複、確率の合計が有限で正でない時は例外にする。ランダム手や別の手へは逃げない（fail closed）。
- randomizer 独自の「この手は絶対禁止」の規則は持たない。危険性は評価器の score へ反映する。
- 評価器の出力を混ぜる時の注意: 終局の exact な score（DiscDifference・Exact）と非終局の heuristic（Heuristic・Estimated）は尺度が違うため、同じ候補集合に混ぜると拒否される。呼び出し側は同じ尺度の候補だけを渡すこと。

## profile

既定の profile は `make_default_profile` で作る。値は初期値であり、最終調整は #333・#441 で行う。

| profile | 方式 | 温度 T | 絶対 gap | 相対 gap | 最大件数 |
|---|---|---|---|---|---|
| `deterministic` | Deterministic | - | - | - | - |
| `dan_like_standard` | Softmax | 1.0 | 4.0 | 0.5 | 4 |
| `low_variance` | Softmax | 0.5 | 2.0 | 0.25 | 2 |

強さの調整を乱数だけに頼らない（#441）。乱数の揺らぎは同程度の良手の中に限り、強さは評価器の score と profile の閾値で決める。

## fingerprint

`profile_fingerprint` は設定の全フィールドを固定順・固定書式（`%.17g`）で連結し、`fingerprint_bytes` で要約する。replay の metadata には `profile_fingerprint` と seed の文字列を残す。設定を変えると fingerprint も変わる。

## 診断

`RandomizerResult` は次を持つ。

- `selected` と `selected_index`（選ばれた手と、安定順での添字）
- `entries`（候補ごとの `gap`・`relative_gap`・`eligible`・`probability`。安定順）
- `rng_draws`（0 または 1）
- `profile_id` と `profile_fingerprint`

確率の合計は 1 になる。対象外の候補の確率は 0 である。

## 評価指標（評価時）

次の指標は、同じ局面を多数の seed で評価して測る。ライブラリの API としては持たず、評価のテストで計算する。

- 同一局面でのユニーク手数
- エントロピー
- 最善手の選択率、top-2・top-3 の選択率
- 選ばれた手の平均・p95 の score gap

## テスト

`src/tests/candidate_randomizer_tests.cpp` で次を確認する。

- 同点の座標による決定論の選択。乱数を消費しないこと
- 候補が 1 つの時の fast path（seed が無くても乱数を消費しない）
- 同じ seed での完全な replay
- `candidate_choice` の用途の固定と、`candidate_index`・seed 不足の拒否
- 入力順の並べ替えに対する選択と確率の安定性
- 異なる seed での多様性
- 同点の確率の等しさ
- 明確差（対象が best 1 手だけ）では乱数を消費せず best を返すこと（#106）
- 近似候補（対象 2 手以上）では乱数で複数の手が出ること（#106）
- randomizer=0（deterministic）は近似候補があっても seed に依らず best を返すこと（#106）
- 合法手だけの検査 `validate_legal_candidates`。非合法な手（石のある所）の拒否（#106）
- 非常に大きい score での overflow の安全性
- NaN・±inf、尺度の不一致、手の重複、空の候補の拒否
- 閾値の外の手の確率 0 と、一度も選ばれないこと
- 選ばれた手が score gap の閾値の内に収まること
- softmax の経験確率が理論値に収まること（2 手、差 1、温度 1）
- rank 重みが score の尺度に依らないこと
- 最大件数の制限
- 既定 profile の多様性（ユニーク数、最善手の選択率、平均 gap）
- profile の検査と fingerprint の変化

## 強さ帯 profile と Glicko-2 校正（#107）

強さ帯は数値の設定ではなく profile の名前で表す。強い順は次の通り。揺らぎ（diversity）はこの逆順に増える。

| 名前 | 方式 | 温度 | max_absolute_gap | max_relative_gap | max_candidates |
|---|---|---|---|---|---|
| `deterministic` | 決定論（乱数を使わない） | - | - | - | - |
| `low` | softmax | 0.4 | 1.5 | 0.15 | 2 |
| `medium` | softmax | 0.7 | 2.5 | 0.3 | 3 |
| `high` | softmax | 1.0 | 4.0 | 0.5 | 4 |

- 値は初期値であり、最終値は #333 / #441 で校正する。`high` は揺らぎが最も大きく、強さ順は最下位。
- `make_default_profile` が 4 つの名前を作り、`strength_calibration` の `make_strength_profile_set` が強い順の一式にする。`dan_like_standard`・`low_variance` は従来の名前としてそのまま残す。
- 一式の版は `kStrengthProfileSetVersion`（`strength-profiles.v1`）。`strength_profile_set_fingerprint` は版・順序・各 profile の `profile_fingerprint` から作る。校正結果と一緒に保存し、取り違えを検出する。

### 校正の仕組み

`calibrate_profile_ratings` は、基準（anchor）の参加者との対局結果（`AnchorGame`：profile 名と得点 1 / 0.5 / 0）から、profile ごとの Glicko-2 を推定する。

```text
profile ごとの対局（基準との 1 局ずつ）
  -> 基準の rating・RD・σ を相手の値として Glicko2Game にする
  -> 1 つの rating period として glicko2_update に渡す（初期値は 1500 / 350 / 0.06）
  -> 強い順に ProfileRatingEstimate（rating・RD・σ・games・wins・losses・draws）を返す
```

- 基準は校正中に固定する。対局がない profile は初期値のまま RD だけが広がる。
- 未知の profile 名、0・0.5・1 以外の得点、不正な基準の値は拒否する（fail closed）。
- 実対局の rating 測定はこの関数の外で行い、結果だけを渡す。この Issue では実対局を行わない。

### テスト（合成データ）

`src/tests/strength_calibration_tests.cpp` は、乱数を使わない合成の勝敗（勝率 0.85・0.70・0.55・0.40、各 400 局）で次を確かめる。

- 強い順に rating が厳密に下がる（ordering test）。勝率が基準を上回る profile は 1500 より上
- 同じ入力なら浮動小数まで同じ結果になる（reproducible）
- 対局がなければ初期値のまま。不正な入力は拒否する
- 一式の揺らぎ（温度・gap・件数）が強い順に単調に増える
- fingerprint は同じ設定で一致し、値や順序を変えると変わる

## 未実装・保留

- IAIEngine への接続は未実装（候補の score を集めて渡す adapter は後続）。Issue #106 の子 Issue #261〜#263 は、この純粋関数の上に載せる接続側の作業として未了。
- 強さ帯の最終的な閾値・温度は #333 と #441 で調整する。
- 強さ帯の実対局による rating 測定（profile 別 rating）、invalid / blunder rate、board size 別の測定は未実施。Issue #107 の子 Issue #264・#265 で行う。
- epsilon による tie 判定、terminal と heuristic の混在の扱いは決めていない。現状は混在を拒否する。
- 実対局での多様性の測定は、実データが必要なため保留。
