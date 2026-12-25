# スライムAI: 魔素記憶（Core）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

- 目的: 局面と指し手の記憶を、有限の魔素（mana）ノードの経路として保持する。記憶の配置・再経験・忘却・想起時間・棋譜の取り込み・保存・検査を、乱数の種で再現できる形で実装する。
- 状態: Core の実装済み（#300〜#308）。#309 は、自己対局の経路長分布の計測と League の強さ artifact を実装した。#146 は、記憶の benchmark の probe suite・JSON・CLI と設定の gate を実装した（対局の強さ曲線は未了）。強さ帯（Maru < Kadoka < Slime）は未判定（Kadoka と Slime の直接対決が雑音の範囲）。理由は「#309 League の強さ artifact」を参照。
- 最終確認日: 2026-12-06
- 関連: 親 Issue #129。局面の同一性は `doc/position-identity.md`、棋譜は `doc/game-record-v1.md`、規則の識別子は `doc/core-api.md`。

## 要約

- 記憶は `局面（PositionIdentity）と指し手（Move）` の組（payload）で、魔素ノードの経路（2〜3ノード）として保持する。
- 総魔素量（ノード数）を超えて記憶を持たない。使用中と空きの和は常に総魔素量に等しい。
- 新規記憶は乱数で選んだ開始点から短い経路を張る。開始点が既存記憶に当たったら衝突とし、既存記憶の経路へ退避用の空きを足して押し出す。
- 押し出せない（空きが無い、または経路上限）時だけ既存記憶を忘れる。時間経過による削除は無い。
- 同じ局面と指し手は複製せず、再経験として古い経路を外し、2〜3ノードの経路を張り直す。
- 想起時間は `base_delay + 経路長 * signal_delay` の仮想時間（tick）。思考期限を超えた記憶は「記憶はあるが想起できない」状態として残す。
- 合法手だけを想起し、局面に記憶が無い・期限切れなら合法手から乱数で弱いフォールバックを選ぶ。
- 保存は `kadoka.slime_memory.v1` の版付きテキスト。読込時に不変条件を検査し、壊れていれば `std::invalid_argument` で拒否する。乱数の状態も保存するので、読込後の配置は元と同じ列になる。

## 全体設計

### 境界

- 実装は `kadoka_othello_runtime`（Core）に置く。Creator 側からは依存しない（`doc/runtime-creator-boundary.md`）。
- 対象ファイル: `src/kadoka_othello/slime_memory.{hpp,cpp}`（記憶表・配置・保存・検査・メトリクス）、`slime_recall.{hpp,cpp}`（想起時間・局面の想起・フォールバック）、`slime_experience.{hpp,cpp}`（棋譜の取り込み）、`slime_ai.{hpp,cpp}`（スライムAI の実体）。
- テスト: `src/tests/slime_memory_tests.cpp`（CTest 名 `kadoka_slime_memory_tests`）。
- 計測: `src/tools/slime_selfplay_main.cpp`（`kadoka_slime_selfplay`）。League の参加者: `official/packages/slime/manifest.json`（id `kadoka.slime`）。強さ帯の判定: `tools/check_slime_band.py`。

### 用語

| 用語 | 意味 |
| --- | --- |
| 魔素（mana）ノード | 総魔素量の単位。0 から `node_count - 1` の番号を持つ |
| 経路（path） | 1記憶が使う魔素の列。先頭が入口（想起の開始点） |
| 押し出し（displacement） | 衝突した既存記憶の経路の先頭へ、退避用の空きを足すこと |
| 忘却（forget） | 押し出せない既存記憶を消し、使っていた魔素を空きに戻すこと |
| 再経験（reexperience） | 同じ記憶を再び経験し、経路を張り直すこと |
| 仮想時間（tick） | 実時間を使わない時計の単位。テストを再現可能にする |

## 機能別の設計

### #300 記憶表・容量・保存（node/path schema）

- `SlimeMemoryStore` は魔素ごとの所有者（`owner_`）と、識別子順の記憶表（`memories_`）を持つ。
- 不変条件（`check_invariants`）: 経路は空でなく上限以下、同じ魔素を2回含まない、各魔素の所有者が経路の記憶と一致、使用中の数が経路の合計と一致し総魔素量を超えない、索引と表が1対1。
- 記憶の同一性は `payload_key`（局面の固定書式 + 指し手の手番と座標）で決める。
- 保存（`serialize`）は `key=value` の行形式。項目は過不足なく揃っていなければならず、経路の魔素番号は総魔素量の範囲内、盤面の文字は `.`、`B`、`W` のみ。

### #301 2〜3魔素の短経路の配置

- 経路長は乱数で 2 または 3。開始点は総魔素の中から一様に選ぶ。
- 開始点が空きなら、残りの経路を空きから選んで伸ばす。空きが足りなければ経路は短くなる。
- 開始点が既存記憶に当たった時は衝突として数える（`collisions`）。

### #302 衝突時の押し出し

- 押し出しは既存記憶の経路の先頭へ空きを1つ足す（経路が1魔素伸びる）。空きは既存経路に含まれないので循環しない。
- 押し出しは何度でも行える（繰り返し押し出し）。経路が上限に達するか空きが無い時は押し出せない。
- 押し出しは記憶の payload を変えない。複製もしない。
- 押し出し後、開始点の魔素はまだ既存記憶のままなので、配置は別の開始点で続ける（試行は `kMaxTargetAttempts` まで）。

### #303 同一記憶の再経験

- 同じ `payload_key` の挿入は再経験になる。古い経路の魔素を空きに戻し、経験回数を1増やし、2〜3魔素の経路を張り直す。
- 件数は変わらず、識別子も変わらない。由来は最初の経験のまま（`source` は上書きしない）。

### #304 忘却と資源の回収

- 忘却は押し出し不能（空きが無い、または経路上限）の時だけ起きる（`DisplacementBlocked`）。
- 再経験で張れなかった記憶は消える（`Unplaceable`）。
- 忘却した記憶の魔素は空きに戻り、`forgets` と理由別の件数が増える。
- 時間経過による削除は無い。テストでは、操作なしで記憶が消えないことを確かめる。

### #305 経路長による想起時間と思考期限

- 想起時間 = `base_delay_ticks + 経路長 * signal_delay_ticks`。経路が長い記憶ほど遅い。
- 思考期限（`thinking_deadline_ticks`）を超える想起時間は届かない。その時の結果は `RememberedNotRecalled` で、記憶は残る。
- 仮想時計（`VirtualClock`）は、想起に成功すれば想起時間だけ、期限切れなら期限まで進む。実時間は読まない。

### #306 局面の想起・最初に届いた手・弱いフォールバック

- 局面の同一性が一致する記憶を探し、今の合法手に無い指し手は想起しない（合法手ガード、`illegal_skipped`）。
- 想起時間が最も短い候補を選ぶ。同時刻は記憶の識別子が小さい方。
- 候補が無い時は `Miss`、期限切れは `RememberedNotRecalled`。どちらも合法手から乱数で1手選ぶ（弱いフォールバック）。合法手が無ければ指し手は返さない。
- 補足: Issue の「Runtime package」は AI package への組込みであり、本作業の範囲外（#145 の関連作業で扱う）。

### #307 棋譜 experience の取り込み

- `GameRecord` の先頭盤面から手順どおりに再生する。`move` 事象の局面（打つ前）と指し手を経験にする。
- パスは、打てる手が無い時だけ受け付ける。経験にはしない（`passes` で数える）。打てるのにパスされていれば拒否する。
- 非合法手、行為者が手番と違う棋譜は拒否する。
- 繰り返し（`repeat_exposure`）は再経験として扱い、同じ局面と指し手の複製は作らない。自分の出力の再取り込みも同じ扱い。

### #308 メトリクス・inspect・保存

- `inspect_slime_memory` は読み取り専用。総魔素量・使用中・空き・経路長の分布・平均経路長・衝突/押し出し/忘却/再経験の累計・想起の成功/不在/期限切れ・成功時の平均想起時間を返す。
- 検査は状態も乱数も変えない（テストで直列化結果が変わらないことを確かめる）。
- 保存と読込は往復で経路・件数・累計・乱数の状態が一致する。

### #309 有限記憶の回帰・経路長の計測・強さ帯

#### 検査済みの性質（回帰）

- テスト（`slime_memory_tests`）で確かめる性質:
  - 容量不変条件: 2000回の挿入で使用中 + 空き = 総魔素量、使用中は総魔素量以下。
  - 学習量を増やしても記憶は総魔素量を超えない（5000回の挿入）。
  - 押し出しで既存記憶の経路が伸びる（直接観測）。頻繁な記憶は再経験で短く保たれる。
  - 有限容量の負荷試験で、挿入と保存の往復を繰り返しても不変条件が保たれる。
  - 衝突と忘却の因果: 余裕のある容量では忘却が 0。容量が小さい時だけ忘却が起きる。

#### 自己対局の経路長分布（recall latency の実測）

- `kadoka_slime_selfplay <games> <board-size> <seed> <node-count> <summary.json|->` は、1つの記憶表を局をまたいで共有し、自己対局（両者ともスライムAI の方針）で学習量を積もらせる。想起が成功した時の経路長と仮想時間、最終的な記憶の経路長の分布（平均・p50・p90・p99・最大）を JSON で出す。
- 方針の既定値: 魔素ノード 256、経路上限 8、想起の定数は基礎 2 tick・魔素 1 つあたり 1 tick・思考期限 16 tick。想起時間は `2 + 経路長` tick なので、遅延の分布は経路長の分布と一対一に対応する。
- ctest（`kadoka_slime_selfplay_reproducible`）は、同じ入力の2回の実行が同じバイト列になることを確かめる。実データと集計の全文はコミットしない。
- 計測結果（seed 固定。局数・盤面以外の設定は既定値）:

| 盤面 | 局数 | 手数 | 想起の成功 | 想起なし | 経路長 平均 / p50 / p90 / p99 / 最大 | 想起時間 平均 (tick) | 忘却 |
| --- | ---: | ---: | ---: | ---: | --- | ---: | ---: |
| 6x6 | 300 | 9,600 | 8,967 | 633 | 3.03 / 3 / 4 / 6 / 8 | 5.03 | 584 |
| 8x8 | 300 | 17,995 | 184 | 17,811 | 5.10 / 5 / 8 / 8 / 8 | 7.10 | 17,381 |
| 10x10 | 100 | 9,599 | 9 | 9,590 | 6.11 / 6 / 8 / 8 / 8 | 8.11 | 9,326 |

- 読み取り: 6x6 では局面の繰り返しが多く、共有した記憶表が想起の大半を当てる。8x8 以上では局面の種類に対して記憶表（256 魔素）が小さすぎ、押し出せずに忘却が多発して想起がほぼ外れる。経路長は上限の 8 に達する記憶があるが、期限切れ（`RememberedNotRecalled`）は 0 件だった（最大でも 10 tick で、期限 16 tick を超えないため）。
- 対局ごとに記憶表を作る設定（League と同じ。#444）では、1局の中に局面の繰り返しがほぼ無く、40 局（seed 1〜40、6x6）で想起は 0 件（1278 手中、全て想起なし）だった。したがって League の Slime は、想起の経路では乱数方針と同じ動きになる。

#### League の強さ artifact

- 参加者: `kadoka.slime`（`official/packages/slime/manifest.json`）。`SlimeAI` は対局ごとに記憶表（256 魔素）を作る。1手は、想起（当たれば想起時間の最も短い候補）→ 外れなら合法手から乱数で1手（弱いフォールバック）→ 選んだ手を Self の経験として記憶、の順で決める。記憶は対局の間で持ち越さない（#444: ClosureAIEngineFactory は読み取り専用の資源だけを捕捉する）。
- 実行（板 6x6、同じ seed）: `registry-add`（Random 9201、Obake Maru 9202、Obake Kadoka 9203、Slime 9204）→ `registry-run round_robin 6 100 9900`（1200 局）→ `summarize` → `tools/check_slime_band.py`。ctest（`kadoka_slime_league_*`、`kadoka_slime_band_*`）が同じ手順を行い、artifact を `src/tests/fixtures/slime/strength-band-artifact-001.json` と照合する。
- 思考時間（`think_us`）を含む集計と、それを含むゲームログの指紋は実行ごとに変わるので、artifact には入れない。artifact は参加者ごとの勝敗・score・石差と、直接対決（pairs）、強さ帯の判定だけを持つ。
- 結果（各参加者 600 局、直接対決は各 200 局）:

| 参加者 | 勝-敗-分 | score | rating（参考） |
| --- | --- | ---: | ---: |
| Kadoka（Obake Kadoka） | 322-250-28 | 0.560 | 1508.26 |
| Slime | 307-259-34 | 0.540 | 1560.28 |
| Random | 260-313-27 | 0.456 | 1484.36 |
| Maru（Obake Maru） | 250-317-33 | 0.444 | 1439.89 |

| 直接対決 | 勝-敗-分 | z（符号検定） | 判定 |
| --- | --- | ---: | --- |
| Kadoka vs Maru | 110-81-9 | 2.10 | 下位（Maru） < 上位（Kadoka）: met |
| Kadoka vs Slime | 95-94-11 | -0.07 | Kadoka < Slime: undetermined |
| Kadoka vs Random | 117-75-8 | - | 参考 |
| Slime vs Maru | 114-72-14 | - | 参考 |
| Slime vs Random | 99-92-9 | - | 参考 |
| Maru vs Random | 97-93-10 | - | 参考 |

- 判定の規則: 強さ帯の各境界（下位 < 上位）は、直接対決の勝数の差を √（決着局数）で割った z で判定する。z >= 2 なら met、z <= -2 なら not_met、その間は undetermined。帯全体は境界の最も弱い判定にする。閾値は `tools/check_slime_band.py` の `Z_THRESHOLD`。
- 強さ帯の結果: 「Maru < Kadoka」は undetermined（z 0.65・Kadoka 100 勝・Maru 91 勝）。Kadoka の `randomizer_temperature` を 0.65 に校正した（#124）後の結果で、校正前は met（z 2.10）だった。この league は 1 組あたり 200 局の標本で、差が小さいため判定が揺れる。6 盤面の 800 局（400 対）の測定では Kadoka 対 Maru の score が 0.5625 で、Kadoka が Maru を上回る（[obake-kadoka.md](obake-kadoka.md) の校正）。「Kadoka < Slime」は undetermined（z -0.07）で、帯全体は undetermined。not_met ではないが、帯は達成していない。
- 判定が足りない理由:
  - Kadoka と Slime の直接対決は 95-94 で、差が雑音の範囲。200 局で z >= 2 にするには、決着局 189 のうち Slime が約 108 勝（約 57%）以上が要る。
  - 対局数で順位が入れ替わる。板 6x6 で 20 局ずつ（240 局）の実行では Slime が最下位（rating 1450）だった。1200 局では rating で首位、score では2位。rating の順位は、この規模の対局数では帯の判定に使えない。
  - 根本の理由: League の Slime は対局ごとに記憶を作るので、想起が起きず乱数方針と同じになる（上の計測の 0 件）。学習の効果が League に現れない設計のため、Kadoka を上回る根拠が無い。帯を判定するには、学習した記憶を対局の前に読み込む（読み取り専用の記憶として、対局ごとにコピーする）設計が要る。これは #309 の範囲外の設計判断として残す。

## 教育側の設計（#141〜#146）

- 要約: スライムの Runtime へ渡すのは通常の棋譜だけ。教師の選別・反復・対称 augmentation・混合は、学習側（`slime_curriculum`）が棋譜の並べ方を決める。Runtime は見たままの局面と指し手を記憶・想起するだけで、評価・対称性の推論・深い探索を持たない。
- 対象ファイル: `src/kadoka_othello/slime_curriculum.{hpp,cpp}`（#141〜#144）、`src/kadoka_othello/slime_benchmark.{hpp,cpp}`（#146）。テスト: `src/tests/slime_curriculum_tests.cpp`（`kadoka_slime_curriculum_tests`）、`src/tests/slime_benchmark_tests.cpp`（`kadoka_slime_benchmark_tests`）。

### #141 教師棋譜の選別と provenance

- `TeacherCandidate` は棋譜・出所（source / model / version / game_id）・盤の一辺・重大悪手の有無を持つ。重大悪手の判定は外部の評価の結果を真偽値で受け取るだけ。
- `select_teacher_games` は盤の寸法（6/8/10 を分離）と重大悪手で除外し、残りを `plain_records` で通常の棋譜だけにする。出所は Runtime へ渡らない。
- テスト: `test_teacher_selection_separates_size_and_blunders`（6/8 と重大悪手、出所の保持）と `test_teacher_selection_separates_10x10`（10x10 を単独で取り出す）。
- `audit_same_position_moves` は全着手を再生し、同一局面の指し手の分布と、指し手が2種類以上ある局面の数を出す。
- 未対応: Dataset Pool からの抽出は呼び出し側の責務（この関数は候補の一覧を受け取る）。

### #142 反復カリキュラム

- `CurriculumRecipe` の方式: `Once`（各棋譜1回、入力順。比較の基準）、`FrequencyReplay`（遭遇頻度に比例して反復）、`FrequencyWithFinalPolish`（頻出を最終フェーズで仕上げ直す）、`RareMixed`（頻度の低い棋譜を最終フェーズへ全体の 1/4 まで残す）。
- 遭遇頻度は、棋譜の各着手が pool 全体で出た回数の平均。反復回数は平均に対する倍率を 1 以上 `max_replay` 以下に収めたもの。
- 順序は seed から決まる Fisher-Yates（処理系に依存しない）で作る。同じ入力と seed なら同じ順序。`ReplaySchedule` を model metadata へ保存すれば完全に再現できる。
- `feed_replay_schedule` は `import_game_record` を使うので、反復は既存の再経験（経路の張り直し）になる。

### #143 対称 augmentation

- 正方形盤の D4 対称群（8 種）。`symmetry_set` は倍率 1 / 2（恒等と水平反転）/ 4（恒等と回転3種）/ 8 を返す。
- `transform_game_record` は全盤面のセルと指し手の座標を同じ写像で変換し、パスと終局はそのまま残す。`game_id` に変換名を付ける。
- テスト: 全変換で棋譜が検証に通り、各着手と盤面が写像どおりになる（6x6 と 8x8）。
- パスを含む棋譜（`test_pass_records_transform_with_passes_kept`）: パスの事象は変換後もパスのまま残し（座標を持たない）、事象の件数・手番・検証・合法な再生の結果が変換前と一致する。
- 投入: 8 倍の対称棋譜（パス込み）を `build_replay_schedule` と `feed_replay_schedule` で通常の棋譜と同じ経路に入れ、着手数が 8 倍になり、記憶表の不変条件が保たれる（同じテスト）。Runtime は対称性を推論しない（`runtime_infers_symmetry` は既定で偽）。
- 未対応: 倍率ごとの記憶使用量・命中率・想起遅延・勝率の比較と、魔素容量が小さい個体で逆効果になる境界の測定は、学習・対局の計測（#146 の実行）で行う。この作業単位では未実施（学習データは使わず、合成データの範囲で完了）。

### #144 教師と自己出力の混合

- `MixRecipe`: 世代数・1世代の教師件数・自己出力件数・最後の教師仕上げの有無・seed。`build_mix_schedule` は各世代で教師と自己出力を seed 付き乱数で一様に選ぶ（重複あり）。
- 自己出力件数を 0 にすると教師のみ（比較の基準）。`mix_teacher_share` で教師の割合を確かめられる。
- 自己出力の重大悪手の除外は、外部の判定で候補一覧を作る時に行う（この層は一覧を受け取る）。

### #145 同一局面の複数着手と first-arrival

- 記憶の同一性は局面と指し手の組（`payload_key`）。同じ局面で異なる指し手は別の記憶として共存する。
- 想起は既存の `lookup_position` を使う。合法手ガードで違法な記憶を飛ばし、想起時間（`base + 経路長 * signal`）が最短の候補を採り、同時刻は記憶の識別子が小さい方（決定的な tie-break）。期限切れは弱いフォールバック。value や石差は比べない。
- テスト `test_first_arrival_prefers_shortest_path` は、結果が走査で求めた最短の到達時刻と一致することを 200 seed で確かめる。
- 測定（200 seed、同一局面に自己の手 1 件と教師の手）: 教師の手が最初に届いた割合は、教師を1回入れた時 48/200、3回入れた時 50/200。反復で教師手の先着率はほぼ上がらない。理由: 再経験のたびに経路長は 2〜3 の乱数で張り直されるため、反復だけでは到達時刻の分布が変わらない。先着率を上げるには、経路長の決め方か、押し出しによる遅延の扱いを変える設計判断が要る（未解決）。

### #146 記憶の benchmark と設定の gate

- `summarize_memory_benchmark` は観測（`MemoryProbeSample`）と記憶表の検査（`inspect_slime_memory`）から、命中率・完全一致率・教師の先着率・想起時間の平均と中央値・95 パーセンタイル（最近傍順位）・期限切れ率・経路長分布・衝突・忘却・使用率を出す。同じ入力は同じ報告になる。
- `evaluate_setting_gate` は設定保持の gate。深い探索・value/policy モデル・Runtime の対称性推論を禁じ、使用魔素が総魔素量を超えないこと、忘却が機能していること、未知局面の弱さ（弱いフォールバックの割合 0.5 以上）、可変と認めたパラメータ名だけを確かめる。
- `is_allowed_tuning_parameter` が認める名前: usable_mana_ratio、initial_path_length、signal_delay、thinking_budget、replay_schedule、teacher_self_ratio、symmetry_multiplier。
- `evaluate_against_baseline` は候補の勝敗の符号検定 z（(勝-負)/√決着数）と、教師の想起率の 2 比率 z を出し、閾値 2 以上で有意とする。Close 基準は「baseline より有意に改善し、かつ gate を通過」。
- `run_memory_probe_suite` は、固定の 8x8 合成局面で記憶表を作り、既知局面と未知局面（4回に1回）の想起を観測する probe suite です。設定（`MemoryProbeConfig`：魔素ノード数・乱数の種・件数・想起の定数）が同じなら、同じ報告になります。学習データは使いません。
- `write_memory_benchmark_json` は、設定（metadata）と報告を `kadoka.slime.memory-benchmark.v1` の決定的な JSON で書きます。小数は6桁固定です。
- CLI `kadoka_slime_benchmark <node-count> <seed> <probes> <out.json|-> [signal-delay] [thinking-deadline]` が上の2つを呼びます。`signal-delay` と `thinking-deadline` は、想起時間の ablation に使える引数です。CTest は同じ引数で2回実行し、JSON が一致することを確かめます（`kadoka_slime_benchmark_reproducible`）。
- 未対応: 次は、対局の実行（学習済み記憶の読込など）が前提のため、この単位では行いません。
  - 対局を回した強さの曲線（Random・まる・かどか・おばけ等との勝率、先後別、盤面サイズ別）。
  - 教師棋譜選別・replay・symmetry 倍率などの教育設定の ablation（学習の実行が要るため）。
  - #129 baseline との比較の実行、#5 Champion/Candidate への接続。
  - 合成局面の probe は経路長と想起時間の確認用で、実際の対局の記憶の命中率は測っていません。

## 保存形式

```text
kadoka.slime_memory.v1
node_count=N max_path_length=M next_id=K
rng <std::mt19937_64 の状態>
counters collisions=.. displacements=.. forgets=.. reexperiences=.. forgets_displacement_blocked=.. forgets_unplaceable=..
recall hits=.. misses=.. timeouts=.. hit_ticks_total=.. hit_ticks_samples=..
memory id=.. source=teacher|self|unknown exposure=.. variant=.. rules_version=.. board_size=.. side=B|W board=.. move=B|W:row,col path=a,b,c
```

- 1行に1記憶。識別子順。項目は過不足なく揃っていること。
- 版を変える時は見出しの版を上げ、読込側は未知の版を拒否する。

## 判断記録

- League の Slime は対局ごとに記憶表を作る（#444 の規則に従う）。対局の間で記憶を共有すると、対局の並びで結果が変わり、可変の共有資源になるため。
- 強さ帯の判定は、比率ではなく符号検定の z（閾値 2）で行う。対局数が少ない時に差を過大に読まないため。
- artifact には思考時間を含めない。思考時間は実行ごとに変わり、固定の照合ができないため。

- 押し出しは「開始点の魔素を奪う」方式にしなかった。奪うと既存記憶の経路が分断されるため、経路を先頭へ伸ばす方式にした。
- 忘却は「押し出せない時だけ」とした。時間経過による削除は、有限容量の学習量を制御する仕組みとして入れなかった（Issue の完了条件）。
- 経路の魔素は、隣接関係を持つ格子ではなく、空きの中から選ぶ抽象的な列にした。空間の意味はまだ決めていない（未解決）。
- 乱数は記憶表が持つ `std::mt19937_64` にした。保存と読込でも状態を引き継ぐため、同じ操作列の結果は同じになる。

## 未解決

- 魔素の隣接関係（どの魔素同士が直接リンクできるか）は、今回は持たない。
- 強さ帯（Maru < Kadoka < Slime）は未達。対局ごとの記憶では League の Slime が想起できないため、学習した記憶を読み込む設計（読み取り専用の記憶を対局ごとにコピーする）を決める必要がある。
- 自己対局で学習する記憶の作り方（勝った側の手だけを入れる等）は未定。
