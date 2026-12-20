# Teacher Label（教師品質・派生値・昇格履歴）

## 目的と状態

- 目的: relabel 記録から、教師の品質（T0〜T4）・候補ごとの regret / policy / rank を派生し、より強い教師への昇格を履歴付きで残す。
- 状態: 実装済み（第1単位: 教師品質・派生値・昇格。第2単位: 候補 coverage の選択。第3単位: D4 canonical family の family_id と手・値の対応づけ。第4単位: family 単位の train/validation 分割規則。第5単位: ラベルへの family_id の持たせ方と分割への接続。第6単位: T1 の割り当て。第7単位: 同一 family の重複ラベルの統合。第8単位: 着手位置の正準形の書き出し。第9単位: family 単位の分割の Dataset Pool への接続点の設計。第10単位: 危険そうな手の hard negative の判定と、coverage の relabel runner への接続。第11単位: work item の識別・budget 判定・checkpoint と再開の純粋規則。第12単位: relabel runner への budget・checkpoint の接続、checkpoint のファイル書き出しと読み込み、run_id の採番。第13単位: 6・8・10 の盤面サイズごとの統合検証（テストのみ）。第14単位: 探索側の深さごとの書き出し（`StrongSearchTrace`）と、Dataset Pool 向けの family 単位の分割つき書き出し）。第15単位: exact holdout による teacher 精度評価（対局単位の分割・残り空き範囲の局面抽出・厳密読みと教師の手の照合・集計ツール）。第16単位: 決定的な反復深化探索（`strong_search`。深さごとに `StrongSearchTrace` を書く）と、強い教師の exact holdout 評価（参照教師と並べて集計）。第17単位: family 単位の派生 Dataset Entry（train は Training、validation は Validation）の作成と、側ごとの JSON Lines・分割の記録・派生 Entry の書き出し（「派生 Entry の作成と書き出し」の節。Dataset Pool への接続点は実装済み）。実データでの評価の結果は下の「exact holdout による teacher 精度評価」の節を参照。
- 最終確認日: 2026-12-05
- 関連文書: [multi-engine-relabeling.md](multi-engine-relabeling.md)（親ページ）、[confidence-uncertainty.md](confidence-uncertainty.md)、[dataset-pool.md](dataset-pool.md)

## 要約

`RelabelRecord`（`kadoka.relabel_record.v2`。v1 は読み込みのみ）は、engine 別の結果と exact 結果を保存する。この文書の `TeacherLabel`（`kadoka.teacher_label.v1`）は、その記録を教師として使う形へ派生する。

- 品質は T0〜T4 で表し、完全読みを最優先する。
- 候補ごとに、評価元の平均値・不一致（標準偏差）・regret・policy 目標・rank を持つ。
- 昇格は親より強い品質へだけ許し、版番号・親 ID・履歴を残す。T0 を下位のラベルで上書きしない。

派生の処理は AI Creator / Dataset Tooling 側に置く。Game Runtime の `think()` hot path には依存させない。

## 品質階層

| 品質 | 値 | 割り当て条件 | 状態 |
| --- | --- | --- | --- |
| T0 Exact | `T0_exact` | exact が完了し、候補がある | 実装済み |
| T1 Strong deterministic | `T1_strong_deterministic` | exact が完了していない時、決定的な反復深化探索の記録が「T1 の判定」を満たす（下記） | 実装済み |
| T2 Strong ensemble | `T2_strong_ensemble` | 合法なエンジン結果が2件以上 | 実装済み |
| T3 Single engine | `T3_single_engine` | 合法なエンジン結果が1件 | 実装済み |
| T4 Outcome only | `T4_outcome_only` | 合法なエンジン結果が0件 | 実装済み（候補なし） |

小さい値ほど強い教師である。`TeacherQuality` の順序で昇格可否を判定する。

## 派生ルール

1. exact が完了していれば、exact の候補だけを使う（T0）。exact が未完了なら、決定的探索の記録（`StrongSearchRecord`）で T1 を判定し、T1 と認められなければエンジン結果へ戻る（T2・T3・T4）。
2. エンジン結果は `selected_move_legal` が真のものだけを数える。不正な提案は票にも候補にもしない。
3. 評価値は、最初に見つかった有限の評価値の「意味・視点・尺度」に合うものだけを採用する。合わないもの・NaN は捨て、`excluded_value_count` に数える。
4. 手ごとに評価元の平均を取る。`engine_count` は評価元の数、`value_stddev` は2件以上のときの母集団標準偏差とする。
5. 最善値と同点の手を `teacher_best_set` に全部残す。`selected_move` は、exact の最善手が含まれればそれ、無ければ先頭とする。
6. `regret = 最善値 - value`、`rank` は値の降順（同値は同順位、1始まり）とする。
7. `policy_target` は、評価元の平均方策を候補の中で合計1に正規化する。方策が無い、または合計が0なら作らない。

## T1 の割り当て（決定的な反復深化探索）

T1 は、exact が完了していない局面で、深い決定的な反復深化探索（PVS・alpha-beta・TT 等）の記録が十分に深く安定している時に割り当てる。判定は盤面を使わない純粋関数 `judge_strong_search()` が行い、ラベルの作成は `build_strong_teacher_label()` が行う。

### 入力（`StrongSearchRecord`）

- `depths`: 完了した反復ごとの結果（`StrongSearchDepthEntry`）。深さ（1始まり・連続）、最善手、PV、その深さを完了した時点の累計ノード数（計測できなければ空）を持つ。途中で止まった反復は入れない。
- `root_values`: 最終深さで評価した全候補（`StrongSearchRootValue`）。評価値（`ScoreValue`）と下限・上限を持つ。

### 探索側の書き出し（`StrongSearchTrace`）

探索は反復ごとに `StrongSearchTraceIteration`（深さ・最善手・PV・累計ノード数・`completed`・根の値）を `StrongSearchTrace` に書く。完了していない反復（`completed` が偽）も書く。

### 反復深化探索（`run_iterative_deepening()`）

- 実装: `src/kadoka_othello/strong_search.hpp` / `src/kadoka_othello/strong_search.cpp`。深さ d の反復は、根の全合法手を全窓で d 手まで読む。各手の値はその深さの厳密な値（根の手番側視点の重み付き評価）になり、下限と上限は値そのものにする。
- 決定性: 乱数と時間を使わない。前の反復の最善手を先頭に置き、同点は並びで先に出た手を残す。同じ局面と同じ上限なら、記録は一致する。
- 予算: 探索全体のノード数の上限（`StrongSearchOptions::max_nodes`）だけで止める。上限に達した反復は `completed` を偽にして書き、そこで止める。上限が0なら反復を1つも完了しない。
- 評価: 葉は参照教師と同じ重み付き盤評価（8x8 は標準の重み、それ以外は全マス1）を使う。終局は石数差に `kTerminalScale`（1000）を掛けて勝敗を優先する。パスは深さを減らさない。
- 枝刈り: alpha-beta だけで、置換表は持たない。深さごとの PV は窓の内側の値に対して正確である。
- 参照教師との共有: 静的評価・固定深さ alpha-beta（`negamax_fixed_depth()`）は holdout の参照教師と共有し、重複させない。予算なし（`kUnlimitedNodes`）で呼ぶ参照教師の結果は、共有前と同じである。
- 記録の使い方: 書いた `StrongSearchTrace` は `strong_search_record_from_trace()` と `judge_strong_search()` に渡して T1 を判定する。教師の手は `last_completed_best_move()`（完了した最後の反復の最善手）で取る。

- `strong_search_record_from_trace()` は完了した反復だけを `depths` に写し、根の値は最後に完了した反復のものを使う。止まった反復は記録に入らないため、その前後で深さが連続しなければ `judge_strong_search()` が `DepthNotContiguous` で拒否する。
- `build_strong_teacher_label_from_trace()` は変換して `build_strong_teacher_label()` に渡す。exact の T0 優先と、T1 の判定・T2〜T4 への戻りは従来どおりである。
- 反復深化の実行そのものは `run_iterative_deepening()` が行う（上の「反復深化探索」）。relabel の engine 結果（`RelabelEngineResult`）を深さごとに分けて書く経路はまだ無い。T1 ラベルの保存は `teacher_label_to_json()` が行う。

### 閾値（定数）

| 定数 | 値 | 意味 |
| --- | --- | --- |
| `kT1MinCompletedDepth` | 10 | 最終深さ（完了深さ）がこれ以上 |
| `kT1MinStableDepthCount` | 3 | 最終深さから末尾へ、最善手が最終と同じ深さが続く数（安定深さ数）がこれ以上 |

閾値の選び方: 10 手は教師として「深い」探索の下限の目安である。3 深さは、最善手が1〜2深さだけ同じで終わる偶然の一致を除くための最小の連続数である。どちらも既定値であり、変える時は `kTeacherLabelFormat` の版ではなく、この表と検査を同時に更新する。

### 判定の順序

`judge_strong_search()` は次の順で確かめ、最初に外れた理由を返す。

| 判定 | 理由（`StrongSearchVerdict`） | 条件 |
| --- | --- | --- |
| 通過 | `Accepted` | 下の全条件を満たす |
| × | `NoDepth` | 完了した深さが無い |
| × | `DepthNotContiguous` | 深さが1から連続していない |
| × | `DepthTooShallow` | 完了深さが `kT1MinCompletedDepth` 未満 |
| × | `BestMoveUnstable` | 安定深さ数が `kT1MinStableDepthCount` 未満（深さで最善手が反転した） |
| × | `PvInvalid` | 最終深さの PV が空、または先頭が最善手と違う |
| × | `NodesMissing` | 最終深さの累計ノード数が無い |
| × | `RootValuesIncomplete` | 根の値が空、手が重複、評価値が有限でない、下限・上限が無い、値が境界の外、尺度が最初の値と違う、最善手が最大値でない |

- 根の値の境界は全候補に必須とする（不完全な境界から T1 を作らない）。
- 最善手の同点は許す。最善手が最大値（許容差 1e-9 内）であることだけを求める。
- 安定深さは「最善手が同じ」だけで数える。値の揺れは、根の値の境界と score gap の記録で残す。

### 要約（`StrongSearchSummary`）

採用した記録から、次をラベルの `strong_search` に残す。

- `completed_depth`: 完了した最後の反復の深さ
- `best_move`・`pv`: 最終深さの最善手と主要変化
- `nodes`: 最終深さを完了した時点の累計ノード数
- `stable_depth_count`: 安定深さ数
- `score_gap`: 最終深さで最善手と別の手の最大値との差（候補が1手だけなら空）
- `best_lower_bound`・`best_upper_bound`: 最善手の値の境界

### ラベルの作り方

1. `exact` が完了し候補があれば、`build_teacher_label()` の T0 をそのまま返す（T0 を優先し、T1 の判定はしない）。
2. 判定が `Accepted` なら T1 とする。候補は最終深さの根の値だけから作り、エンジン結果は使わない。`engine_count` は1になる。
3. 代表手（`selected_move`）は最終深さの最善手とし、最善値の同点集合に含まれる時だけ採用する。
4. 判定が通らなければ `build_teacher_label()`（T2・T3・T4）へ戻る。

T1 は `strong_search` を必ず持つ。JSON 読み込みでは、T1 なのに `strong_search` が無いものを拒否する。

## 候補 coverage（評価する手の選択）

`select_candidate_coverage()`（`kadoka.candidate_coverage.v1`）は、1局面で評価する手を決める純粋関数である。盤面を持たず、合法手・棋譜の着手・点数・budget・seed だけで決まる。RelabelRecord の形式は変えない。

### 決定

| 条件 | モード | 決定理由 | 選ぶ手 |
| --- | --- | --- | --- |
| 合法手が0 | `none` | `no_legal_move` | 無し |
| 合法手 ≤ `max_candidates` | `full` | `within_budget` | 全合法手（理由 `full`） |
| 合法手 > `max_candidates` | `partial` | `budget_limited` | 下記の順で選ぶ |

### 部分選択の順序（partial）

1. 棋譜の着手（合法な時だけ）を理由 `played` で入れる。
2. 負例の枠 `negative_quota` を先に確保する。目標は `合法手数 × negative_ratio_percent / 100` を切り上げた数で、残りの上限と合法手の残りを超えない。
3. 方策の点数がある手から、点数の高い順（同点は位置の昇順）に `policy_top_k` 手を理由 `policy_top` で入れる。
4. 並び順の点数（無ければ位置の昇順）の上位を理由 `top_k` で入れる。点数の無い手は後ろに回る。
5. 残りの手（上位以外）から、負例の枠の数だけを理由 `negative` で選ぶ。

負例は `SeedContext`（`purpose=sampling`、`component_id=candidate_coverage`、`game_id`・`ply`・`root_seed`）から作る乱数で選ぶ。乱数は `mt19937_64` の出力を剰余で使う部分 Fisher-Yates とし、標準ライブラリの分布実装に依存させない。同じ入力と `root_seed` なら同じ結果になる。

負例の枠を上位より先に確保するのは、上位だけで候補が埋まり「上位以外を一定割合で評価する」規則が崩れるのを防ぐためである。

負例の数を計画から固定する時（#205）は、`CandidateCoverageBudget::negative_count` に目標数を入れる。割合の代わりに、その数を枠にする。上限や残りの手で届かない分は水増しせず、`decision.negative_shortfall` に残す。全合法手を評価する時の目標は 0 である。詳細は `doc/multi-engine-relabeling.md` の「負例数の固定（#205）」を参照する。部分選択では、1手の理由は原則として最初に選ばれた1つになる（`full` と `played` の併記だけは例外）。

### 危険そうな手（hard negative）

危険そうな手は、盤面と手だけから決まる単純な基準で判定する（`src/kadoka_othello/hard_negative.hpp` の `dangerous_looking_moves()`、判定の名前は `kHardNegativeCriterion` = `opponent_corner_reply:v1`）。学習器の評価には依らない。

- 基準: 手を指した後に、相手が新たに取れる角（盤の四隅）の数が `kHardNegativeMinNewCorners`（= 1）以上なら危険とする。「新たに」とは、手を指す前に相手が既に取れた角を除くことを指す。相手が既に取れる角は、この手による危険ではないため数えない。
- 手が合法でなければ危険とは判定しない。角は盤のサイズ（6・8・10）に合わせて四隅を求める。
- 既定値は安全側の小さな割合にする。`CandidateCoverageBudget::hard_negative_ratio_percent` の既定は 5%（切り上げ）である。
- 危険な手の一覧は `CandidateCoverageInput::dangerous_moves` で `select_candidate_coverage()` に渡す。coverage 自体は盤面を持たない。

負例の枠（`negative_quota`）のうち、hard negative 用の分（`hard_negative_quota` = 合法手数 × hard 割合を切り上げ、負例の枠を超えない）は、上位以外の危険な手から先に選ぶ。残りの負例の枠は、hard negative を除いた上位以外の手から選ぶ。危険な手が枠より少なければ、残りは通常の負例で埋める。どちらも同じ `SeedContext` の乱数を使い、同じ入力と seed なら同じ結果になる。負例の総数は従来どおり `negative_quota` である。危険な手が無い入力では、従来と同じ乱数列で同じ結果になる。

理由は `hard_negative`（`CandidateReason::HardNegative`）として残す。`full` の時は危険な手があっても hard negative は選ばない。

### relabel runner への接続

`RelabelCandidateMode::Coverage` を追加し、`RelabelBudget::coverage_budget`（`CandidateCoverageBudget`）を使う。既定の候補モードは従来どおり `AllLegal` であり、既定の挙動は変わらない。

- 1局面・1エンジンごとに、エンジンの評価値（並び順）と方策（policy）を合法手の候補から取り、`select_candidate_coverage()` で選ぶ。
- 棋譜の着手は元のラベルの `selected_move`、乱数の根は `relabel_positions()` の `sampler_seed`、`game_id`・`ply` は局面のものを使う。
- 選ばれた手だけを `RelabelCandidateEvaluation` として残す。エンジンが返していない選ばれた手は値の無い評価にする。
- 選択の決定と理由は `kadoka.candidate_coverage.v1` の1行 JSON として、エンジンの診断（キー `candidate_coverage`）に残す。`RelabelRecord` の形式は変えない。
- `max_candidates` が 0 の時は `std::invalid_argument` で拒否する。
- `kadoka_relabel_tool` の候補モードに `coverage` を追加した。この時 `<top-k>` の引数は `coverage_budget.max_candidates`（1局面あたりの候補上限）として使う。

### 入力の不正

- 合法手に重複がある、`max_candidates` が 0、`negative_ratio_percent` が 100 を超える、点数が有限でない、方策が負。いずれも `std::invalid_argument`。
- 合法手でない手の点数は無視し、`ignored_score_count` に数える。棋譜の着手が合法手でなければ候補に入れず、`played_included` を false にする。

### 出力

- `candidates`: 選ばれた手を位置の昇順（`move_position_ascending:v1`）で並べ、`reasons`（`full`・`top_k`・`played`・`policy_top`・`negative`・`hard_negative`）を持つ。
- `decision`: `mode`・`decision_reason`・`branching`・使った budget（`hard_negative_ratio_percent` を含む）・`negative_quota`・`hard_negative_quota`・`dangerous_count`・`played_included`・`ignored_score_count`・`seed_context`・`candidate_order`。

既定の budget は `max_candidates` 12、`top_k` 6、`policy_top_k` 2、`negative_ratio_percent` 20、`hard_negative_ratio_percent` 5 である。

## 昇格

`upgrade_teacher_label(parent, stronger, label_id)` の規則:

- 昇格先の品質は親より強いこと。同格や下位は `std::invalid_argument`。
- 昇格先は親と同じ `game_id`・`ply`・`board_size` であること。
- `label_version` は親より1増える。`parent_label_id` は親の ID を指す。
- `history` は親の要約（版・ID・品質・exact・手）を古い順に追加する。

過去のラベルの全内容は、親ラベルの artifact（`label_id` で参照）に残す。履歴には要約だけを置く。

## D4 canonical family

盤面の8通りの対称変換（D4）で同じになる局面を、同一の family として追跡する。正準化そのものは `PositionIdentity` の `canonicalize_position_identity()` を使い、ここでは family の識別子と、手・値の対応づけを追加する。

- 実装: `src/kadoka_othello/canonical_family.hpp` の `make_canonical_family()`。
- `family_id` は正準形の `position_identity_hash()`（FNV-1a 64 bit）。規則・手番は同一性に含むため、色の入れ替えや別の規則は別の family になる。
- `transform_from_raw` は元の局面から正準形へ移した変換を残す。盤面が対称な局面では、この変換は一意ではない。それでも正準形は一致する。
- 着手位置は `map_move_to_canonical()` で正準形へ移し、`map_move_from_canonical()` で元へ戻す。逆変換は、90 度回転の逆を 270 度回転とし、それ以外は自分自身とする。
- 手ごとの値（方策・評価など）は `map_move_values_to_canonical()` で位置だけを写し、値と並び順は変えない。

検査（`src/tests/canonical_family_tests.cpp`）:

- 6x6 / 8x8 / 10x10 の局面で、8つの像がすべて同じ `family_id` と同じ正準形になること。
- 合法手の集合を正準形へ写すと、正準形の合法手と一致すること。
- 手ごとの値を正準形へ写すと、正準形でその手を指した時の値と一致すること（評価が D4 不変な時）。
- 逆写像が元に戻ること、盤面の外の手を拒否すること。

補足: family は学習データの分割で使う識別子である。同じ `family_id` を train と validation へ跨がせない規則は次の「family 単位の train/validation 分割」で実装する。

## family 単位の train/validation 分割

同じ D4 family（8対称形を含む）のラベルを train と validation に跨がせないため、分割は `family_id` 単位で決める。

- 実装: `src/kadoka_othello/family_split.hpp` / `src/kadoka_othello/family_split.cpp`。
- 規則（`FamilySplitRule`）: `seed`（利用者が与える乱数の seed）と `validation_permille`（validation に回す family 数の割合、千分率、0 以上 1000 以下）。
- 決め方（`assign_family_splits()`）:
  1. ラベルの `family_id` を重複なしで集める。
  2. `family_split_key(seed, family_id)` の鍵（seed を splitmix64 で撹拌し、family_id と混ぜてさらに撹拌した 64 bit）の昇順に並べる。同じ鍵なら `family_id` の昇順。
  3. 先頭から `floor(family 数 × validation_permille / 1000)` 個の family を validation、残りを train とする。
  4. 各ラベルには、その `family_id` の側を渡す（入力と同じ順）。
- 保証: 同じ family の全ラベル（D4 の8対称形を含む）は必ず同じ側に入る。同じ seed と同じ family 集合なら、ラベルの並びに関係なく同じ分割になる。
- 比率: family 数に対して守る。ラベル数は family ごとに違うため、ラベル単位の比率はおおむねになる。
- 検査: `find_cross_split_families()` が両方の側に現れた family_id を昇順で返す。`require_no_cross_split_families()` は1つでもあれば `std::runtime_error` で拒否する。
- 記録: `family_split_to_json()` が `kadoka.family_split.v1` の1行 JSON を返す。規則（seed を文字列で、validation_permille）、決め方、ラベル数・family 数、train/validation それぞれの件数、`cross_split_families`（検査結果、正常なら 0）を含む。
- 撹拌式（`splitmix64`）を変えると分割が変わるため、変える時は分割の版を上げて扱う。
- 検査（`src/tests/family_split_tests.cpp`、`kadoka_family_split_tests`）: 6/8/10 の局面の8対称形が同じ側に入ること、seed 固定で再現し seed が違えば変わること、validation の比率が family 数の床と一致すること（同じ family_id の重複を含む場合も含む）、跨がりを検出し拒否すること、比率の範囲外と空の入力、JSON の形式名と件数。
- 第5単位で `TeacherLabel` への接続（`assign_teacher_label_splits()`）を実装した。Dataset Pool への接続点は後述の「Dataset Pool への接続点」に設計した。

## family_id のラベルへの持たせ方

`TeacherLabel` は `family_id`（`std::optional<std::uint64_t>`）を持つ。局面の D4 family を表し、family 単位の分割に使う。

- 導出: `teacher_label_family_id(board, side_to_move, rules)` が盤面・手番・規則から `make_canonical_family()` の `family_id` を返す。8対称形は同じ値になり、手番や規則が違えば別の値になる。
- 作成: `RelabelRecord` は盤面を持たないため、`build_teacher_label(record, label_id, family_id)` の第3引数で呼び出し側が渡す。盤面が無い記録からは family_id を決めない（空のまま作る）。
- 昇格: 昇格先が `family_id` を持たなければ親から引き継ぐ。両方にあって値が違えば `std::invalid_argument`（別の局面の系譜を混ぜない）。
- 旧データ: JSON に `family_id` の項目が無い、または `null` のラベルは、空の family_id として読む。`kadoka.teacher_label.v1` の版は上げない（項目の追加で、旧形式も読めるため）。旧データへ後から family_id を付けるには、盤面が分かる元データが必要である。
- 分割への接続: `assign_teacher_label_splits(labels, rule)` は全ラベルの family_id を `assign_family_splits()` に渡し、ラベルごとの側を返す。family_id が空のラベルが1件でもあれば `std::invalid_argument` で拒否する（family を決められないまま分割しない）。
- 検査: 返された側と family_id を `require_no_cross_split_families()` に渡すと、跨がりが無いことを確認できる。

検査（`src/tests/teacher_label_tests.cpp`、`kadoka_teacher_label_tests`）:

- `family_id` を含むラベルの JSON 往復。uint64 の最大値も文字列で往復し、書き直すと同じ文字列になること。
- 昇格で family_id を引き継ぐことと、違う family への昇格を拒否すること。
- family_id の無い旧形式（項目を削除した JSON）を読めること。読み直して書くと `null` が入ること。旧形式を分割すると拒否されること。
- family_id を数値や数字でない文字列で書いた JSON を拒否すること。
- 盤面の8対称形が同じ `family_id` を持つこと。手番・規則・石の位置が違えば別の値になること。
- 6 局面（それぞれ8対称形）を分割すると、跨がりが0件で、train と validation の両方に入ること。側を1件だけ反転させると跨がりとして検出されること。

## 着手位置の正準形（canonical_move）

`TeacherLabel` は、着手位置（`selected_move`）を D4 の正準形へ写した手（`canonical_move`）と、その写像に使った対称変換（`canonical_transform`）を持つ。元の手（`selected_move`）は従来どおり残す。

- 付与: `with_canonical_position(label, family)` が `make_canonical_family()` の結果から、`family_id`・`canonical_transform`（`family.transform_from_raw`）・`canonical_move`（`map_move_to_canonical()` で写した `selected_move`）を入れる。`selected_move` が無ければ `canonical_move` は空になる。
- 別の family: ラベルに既に別の `family_id` があれば `std::invalid_argument`（別の局面の正準形を混ぜない）。
- 対称変換の識別子: `board_symmetry_name()` が `identity`・`rotate90`・`rotate180`・`rotate270`・`flip_horizontal`・`flip_vertical`・`transpose`・`anti_transpose` の固定文字列を返す。`board_symmetry_from_name()` は既知の名前だけを受け付け、それ以外は `std::invalid_argument` で拒否する。
- 逆写像: `map_move_from_canonical(canonical_transform, canonical_move, board_size)` で `selected_move` へ戻せる。
- 昇格: 昇格先が `canonical_transform` を持たず、`family_id` が親と同じ時は、親の変換を引き継ぎ、`canonical_move` は昇格先の `selected_move` から作り直す。
- 読み込み: `canonical_move` があるなら、`canonical_transform` と `selected_move` が必要で、`canonical_move` は `map_move_to_canonical(canonical_transform, selected_move)` と一致しなければ拒否する。`canonical_transform` と `selected_move` があるのに `canonical_move` が無い JSON も拒否する。
- 旧形式: 両方の項目が無い、または `null` の JSON は空として読む。書き直すと `null` が入る。`kadoka.teacher_label.v1` の版は上げない（項目の追加で、旧形式も読めるため）。
- 対称形の一致: 盤面の8対称形の像（同じ局面）で、石の位置を写した手の `canonical_move` は全て同じになり、正準形の盤面でその石と同じ色のマスを指す。盤面が対称な局面では変換が一意ではないが、この検査は非対称な盤面で行う。
- 検査（`src/tests/teacher_label_tests.cpp`、`kadoka_teacher_label_tests`）: 8対称形で正準手が一致すること、JSON 往復と逆写像で元の手へ戻ること、旧形式（両項目が無い・family だけある）の読み込み、未知の対称変換の識別子・正準手の不一致・変換の欠落の拒否、昇格での変換の引き継ぎ、別の family_id の付与の拒否。

## 同一 family の重複ラベルの統合

同じ D4 family（8対称形を含む）の局面に、複数の `TeacherLabel` があることがある。例えば、同じ局面を別の対称形で記録した2件や、再評価で作られた版の違うラベルなどである。この節は、そのうち残すものを決める規則を定める。

- 実装: `src/kadoka_othello/family_label_merge.hpp` / `src/kadoka_othello/family_label_merge.cpp`。純粋関数 `merge_family_labels()` と、決定を残す `family_label_merge_to_json()`。
- 入力（`FamilyLabelInput`）: ラベルと、元の局面から正準形へ移した対称変換（`transform_from_raw`）の組。`TeacherLabel` は盤面を持たないため、変換は呼び出し側が `make_canonical_family()` の結果から渡す。
- 群の作り方: `family_id` と `selected_move` の両方がある時だけ、着手位置を変換で正準形へ写し、`(family_id, 正準手)` の群を作る。
  - 同じ family でも正準手が違えば別の群になり、統合しない。不一致の手を潰さないため。
  - `family_id` か `selected_move` が無いラベルは統合の対象外として、そのまま残す（`unmerged_count` に数える）。
- 代表の選び方: 群の中で次の順に比べ、最初に差がつくもので決める。
  1. 品質: T0 > T1 > T2 > T3 > T4（品質の値が小さい方が強い）。
  2. 版（`label_version`）: 大きい方（新しい方）。
  3. `label_id`: 小さい方。
- 除外の扱い: 代表以外は残さず消すのではなく、`exclusions` に全内容（昇格履歴を含む）と代表の `label_id`、除外理由を入れて返す。上書きしない原則を守るため、呼び出し側はこれを保存する。
- 除外理由（`kadoka.family_label_merge.v1` の `reason`）:
  - `lower_quality`: 代表より品質が低い。
  - `older_version`: 同じ品質で、代表より版が古い。
  - `larger_label_id`: 同じ品質・同じ版で、代表より `label_id` が大きい。
- 結果: `kept`（残すラベル。入力と同じ順。群の代表と統合対象外を含む）と `exclusions`（除外したラベル。入力と同じ順）。`kept` と `exclusions` を合わせると入力件数と一致する。
- 不正な入力: `label_id` が空、または同じ `label_id` が2件以上ある時は `std::invalid_argument`。代表を一意に決められないため。`selected_move` が盤面の外にある時も `std::invalid_argument`（`map_move_to_canonical` と同じ）。
- JSON: `kadoka.family_label_merge.v1` の1行 JSON。`counts`（`input`・`kept`・`excluded`・`groups`・`unmerged`）、`kept`（`label_id`・`family_id`（10進数の文字列）・`teacher_quality`・`label_version`）、`exclusions`（`reason`・`representative_label_id`・`family_id`・`canonical_move`・`label`（`teacher_label_to_json()` の全内容））。除外したラベルの全内容を含むため、統合の前の情報を JSON から戻せる。
- 検査（`src/tests/family_label_merge_tests.cpp`、`kadoka_family_label_merge_tests`）: 90度回転した対称形の重複が1件に統合されること、T0 が新しい版の T2 より優先されること、品質の順（T1 が T2 より強い）、同じ品質で版が新しい方が残ること、同じ版で `label_id` が小さい方が残ること、除外したラベルの履歴が残り JSON にも出ること、family_id が違うものは統合されないこと、同じ family でも正準手が違えば統合されないこと、family_id や着手が無いラベルは統合されないこと、空入力、JSON が厳密に読めること、不正な入力の拒否。
- 規則を変える時は、代表の選び方を変えた版として扱い、既存の統合結果と比べられるように `kadoka.family_label_merge.v1` の版を上げる。

## 3 board size 統合検証

- 目的: 盤面サイズごとに、盤面から JSON までの一連（canonical family → TeacherLabel → 候補 coverage → 重複統合 → family 単位の分割 → JSON 往復）が破綻なく動くことを、統合テストで確かめる。
- 対象サイズ: 6x6・8x8・10x10。Issue #3 の本文は盤面サイズを指定していないため、校正・昇格・confidence の検査（`is_valid_board_size()`・`supported_board_size()`・`ConfidenceBoardParameters`）と `current-state.md` が対象とする6・8・10に合わせた。4x4 は既存の規則と文書に無いため対象外とする。
- 検査（`src/tests/teacher_label_tests.cpp`、`kadoka_teacher_label_tests`）:
  1. パイプライン: 盤面から `make_canonical_family()` で family を作り、2エンジン合意の T2 ラベルを作る。着手は family の変換で正準形へ写り、逆写像で元の手へ戻る。正準形の盤面で正準手は合法である。coverage は着手を含み、上限以下・重複なし・全て合法手である。hard negative は危険と判定された手からだけ選ばれ、1件以上選ばれる。JSON 往復で family_id・正準手・変換・盤面サイズが保たれ、書き直すと同じ文字列になる。
  2. 重複統合: 8対称形のラベルを `merge_family_labels()` に渡す。群の数は（family_id, 正準手）の組の数と一致し、残りは除外として残る。
  3. 分割: 3サイズ・各2標本・8対称形のラベルを `assign_teacher_label_splits()` で分ける。`require_no_cross_split_families()` が通り、同じ family_id は同じ側に入る。
  4. family_id の衝突: 3サイズの標本で、正準形の同一性（`serialize_position_identity()`）と family_id が1対1に対応する。正準形の文字列には `|size=N|` が含まれる。
- 検査の設定: 既定の上限12以下の局面は全合法手（full）になり、負例と hard negative の枠が生じない。そのため統合検証の coverage は上限6・方策の上位1・並び順の上位2・負例50%・hard negative 100%の予算で行い、制限付きの選択を通す。
- family_id の衝突（決めたこと）: 盤面サイズは `serialize_position_identity()` の `size=` に含まれ、盤面の文字列の長さも変わるため、別サイズの局面は同じ正準形にならず、同じ family_id を持たない。衝突は起きる設計ではないため、`canonical_family` の導出規則は変えていない。衝突の対応は不要と判断した。
- 制限: 標本は seed 固定の対局の途中局面である。FNV-1a 64 bit のハッシュは理論上は衝突しうるが、この検査の標本内では衝突しなかったことを確かめるに留まる。エンジンの値は検査用の合成値であり、探索の強さは検証しない（exact holdout 評価は残件）。

## budget・checkpoint・resume（work item の二重計上の防止）

### 目的と範囲

再ラベルは局面単位の作業（work item）の集まりである。中断後に再開すると、同じ作業を二重に実行・計上しうる。この節は、work item を一意に識別し、完了済みの消費量を checkpoint に残し、再開時に二重計上しない規則と、上限の判定を純粋関数として定める（実装: `src/kadoka_othello/relabel_checkpoint.hpp` / `.cpp`）。探索エンジンの実行そのものは含めない。relabel runner への接続・checkpoint のファイル書き出し・run_id の採番は後の節で定める。

### work item の識別（`work_item_key()`）

- 形式: `<family_id の10進数>/<engine_id>/<exact または engine>`
- `family_id` は正準 family なので、D4 対称の同じ局面は同じ key になる。
- `engine_id` は1文字以上128文字以下とし、`/` と制御文字を含めない（拒否する）。

### 上限（`WorkBudgetLimits`）

position 単位（1局面）と run 単位（relabel の1回の実行）で、同じ5項目を別々の値で持つ。0 は「無制限」を表せないため拒否する。`exact_nodes` が `max_nodes` を超える設定も拒否する。

| 項目 | position 単位の意味 | run 単位の意味 | 既定値（position / run） |
| --- | --- | --- | --- |
| `max_nodes` | 1局面の累計ノード数 | run 全体の累計ノード数 | 1,000,000 / 100,000,000 |
| `max_elapsed_ms` | 1局面の累計経過時間（ms） | run 全体の累計経過時間（ms） | 30,000 / 3,600,000 |
| `max_engines` | 1局面で評価するエンジン数 | run で使うエンジンの種類数 | 4 / 4 |
| `full_legal_cap` | 合法手数の上限（超えたら全合法手を使わない） | full-legal を使う局面数の上限 | 32 / 1,000 |
| `exact_nodes` | exact に使う累計ノード数（`max_nodes` 以下） | run 全体の exact ノード数 | 200,000 / 10,000,000 |

既定値はすべて安全側の小さめの値とし、超過時は理由付きで拒否する。

### 判定

- `check_budget_usage()` は累計の消費量を、ノード数・経過時間・エンジン数・exact ノード数の順に調べ、最初に超えた上限を `BudgetVerdict` で返す。
- `check_full_legal_admission()` は、局面の合法手数が position 単位の `full_legal_cap` を超えるか、run 単位の full-legal 局面数が上限に達しているかを調べる。拒否後に別の候補モードへ落とすかどうかは呼び出し側が決める。
- 消費量の加算は `charge_work_item()` が行う。exact の作業は消費ノードを `exact_nodes` にも数え、engine の作業は engine_id を使用エンジンの集合へ加える。

### checkpoint（`kadoka.relabel_checkpoint.v2`）

```text
{"format":"kadoka.relabel_checkpoint.v2","run_id":"<run の識別子>","completed":[{"family_id":"<10進数>","engine_id":"<エンジン>","kind":"engine","nodes":"<10進数>","elapsed_ms":"<10進数>","result":"<結果の JSON オブジェクトの文字列>"}]}
```

- `completed` は完了済みの work item と、その消費量・結果の組の並びである。key の昇順に並べ、同じ key は2件入れない。
- `result` は完了した work item の結果（engine は `RelabelEngineResult`、exact は `RelabelExactResult` を JSON にした文字列）である。空、または JSON オブジェクトでない結果は拒否する。再開時は、この結果を記録へ戻し、完了済みの work item を再実行しない（#209）。
- `family_id`・`nodes`・`elapsed_ms` は精度を失わないよう、10進数の文字列で書く。
- `format` が無い、または `kadoka.relabel_checkpoint.v2` 以外の旧形式・未知の形式は読み替えず拒否する（安全側）。v1 は結果を持たないため、再開に使わず最初から実行する。

### 再開の規則（`plan_resume()`）

1. checkpoint の `run_id` と今回の `run_id` が一致しなければ拒否する。別の run の消費量を混ぜないため。
2. 今回の計画に同じ work item が2件あれば拒否する。
3. 計画の各 work item について、key が `completed` にあれば `skipped`（再実行しない・消費量を加えない）、無ければ `pending`（実行する）に入れる。
4. `carried_usage` は `completed` の消費量を1件ずつ1回だけ加えた値とする。`pending` の分は含めない。
5. `pending` を実行したら、`record_completed_work_item()` で checkpoint に記録してから計上する。同じ key をもう一度記録すると拒否する。これにより、消費量は一度だけ数えられる。

### 拒否された時の扱い

- 旧形式・破損・読めない checkpoint は使わない。完了集合は空にし、run_id は「入力の指紋（後述）」に「-」と破損した内容の FNV-1a 64 bit の hex 16桁を付けた新しい値にして、最初から実行する。拒否された checkpoint の消費量は、新しい run の予算に含めない。
- 読めた checkpoint の run_id が今回の入力の指紋と一致しない時は、別の run の checkpoint として拒否する。この時は上書きせずエラーで止まる（別の run の消費量を失わないため）。

### run_id の採番

- 既定は決定的な採番とする。乱数は使わない。同じ入力と同じ設定から、同じ run_id が得られる。
- 指紋は次の内容を1行ずつ並べた文字列の FNV-1a 64 bit（16桁の小文字 hex）とする。`sampler_seed`、候補モード・`top_k`・coverage 予算・exact の有効設定、盤面サイズごとの閾値、各 engine の manifest の id と version・seed・rating・rating deviation・search_config、選ばれた局面の入力番号・game_id・ply・family_id・source。
- 計画（teacher_plan）が有効な時は、候補モードと coverage の代わりに `candidate_mode=teacher_plan` と計画の設定（`teacher_plan=要求レベル,負例,nodes,elapsed,exact`）を入れ、選ばれた局面ごとに `plan=<計画の JSON>` を続ける（#205）。計画が無効な時は従来の行だけで、既存の run_id は変わらない。
- exact の版と投入判定の版（`exact_solver=<名前>/<版>;handoff=<版>`）も入れる。版が変わった checkpoint は再利用しない（#207）。
- 上限値（`max_*`、checkpoint の上限）は指紋に含めない。含めると、上限を上げてから再開できなくなるため。
- 再開時は、checkpoint の run_id が指紋で始まり、その後ろが空か「-」で続くことを確かめる。

### runner への接続（`relabel_positions()`）

- 有効化: `RelabelBudget::checkpoint.checkpoint_path` が空でない時だけ有効になる。既定は無効で、従来の挙動と出力は変わらない。CLI（`kadoka_relabel_tool`）は、engine の指定と並べて `--checkpoint=<path>` を受け付ける。
- 計画: 選ばれた局面ごとに、エンジンの work item（入力順）と、exact 候補の時は exact の work item を並べ、`plan_resume()` に渡す。exact 候補は既存の判定と同じ式で決める。同じ family の局面が2件以上あると、key が重複するため拒否する。
- 順序（局面ごと）: (1) 全合法手を使う局面（AllLegal、または Coverage で合法手が上限以下）で、未完了があり完了済みが無い時だけ、`check_full_legal_admission()` で確かめる。超過した時は別の候補モードへ落とさず run を打ち切る。(2) work item ごとに「完了済みなら飛ばす」→「実行前に上限を確かめる」→「実行」→「消費を charge する」→「checkpoint に記録し、ファイルへ書き出す」→「上限を確かめる」の順で行う。
- 打ち切り: run 全体の超過は run を止める。局面単位の超過は、その局面の残りの work item だけを止め、次の局面へ進む（記録の provenance に `checkpoint_budget=<上限名>` を残す）。exact が途中で `max_exact_nodes` の予算切れになった時は、その exact を完了として記録せず run を止める（理由 `exact_budget_exhausted`）。止まった時の残りは、次の再開で実行される。
- 消費量: engine は、AI が報告した nodes（無ければ 0）と Runtime が測った経過時間。exact は探索のノード数と、Runtime が測った経過時間。
- 出力: 今回実行した work item の結果だけを records に入れる。計画に項目があるのに今回1件も実行しなかった局面（前の run で完了済み、または実行前に打ち切られた）は出力しない。計画が空の局面（エンジンも exact も無い）は従来どおり出力する。checkpoint は結果の本体を持たないため、完了済みの結果は前の run の出力に残っている前提とする。
- 結果の欄（`RelabelBatchResult`）: `checkpoint_status`（disabled・fresh・resumed・restarted_after_invalid_checkpoint）、`checkpoint_run_id`、`checkpoint_rejection`、`skipped_work_items`、`completed_work_items`、`work_usage`（再開前の分を含む run 全体の消費量）、`budget_stop_reason`。
- CLI の表示: `checkpoint_status`・`run_id`・`skipped_work_items`・`completed_work_items`・`budget_stop` を1行で標準出力へ出す（checkpoint が有効な時だけ）。

### checkpoint のファイル

- 書き出し: JSON と改行を `<path>.tmp` に書いて flush し、状態を確かめてから `std::filesystem::rename()` で `<path>` へ置き換える。同じ親ディレクトリ内の置き換えなので、読む側は古いか新しいかのどちらかの完全な内容を見る。work item を1件記録するたびに書き出す。
- fsync は行わない。対象はプロセスの中断に対する耐性だけで、電源断への耐性は対象外とする。
- 読み込み: ファイルが無ければ fresh。読めて検証が通れば resumed。読めない・旧形式・破損は restarted（前述）。

### 既知の制限

- 同じ family の局面を、checkpoint 付きの1回の run に入れられない。重複する局面は事前に取り除く。
- 全合法手を使う局面で合法手数が局面の `full_legal_cap`（既定 32）を超えると、run を打ち切る。別の候補モードへは落とさない。
- CLI は上限値の個別指定を持たず、既定値を使う。ただし `max_engines` だけは、指定された engine の数にする。
- engine の work item の識別は manifest の id を使う。同じ id の engine を2つ指定すると、key が重複して拒否される。
- checkpoint ファイルの排他（ロック）は行わない。同じ checkpoint を複数のプロセスで同時に使うことは対象外とする。

### 残件

- 上限値を CLI から指定する手段（現在は既定値のみ）。
- 電源断に備えた fsync。

## JSON

`teacher_label_to_json()` は1行の `kadoka.teacher_label.v1` を返す。`teacher_label_from_json()` は同じ形式を読む（未知の項目は無視し、family_id の無い旧形式も読む）。主なフィールドは次の通り。

- `format`, `label_id`, `label_version`, `parent_label_id`
- `game_id`, `ply`, `board_size`
- `family_id`（10進数の文字列。空は `null`。uint64 を number で書くと精度を失うため文字列にする）
- `canonical_transform`（対称変換の識別子の文字列。空は `null`）と `canonical_move`（正準形の手。空は `null`）
- `teacher_quality`, `exact`, `selected_move`, `teacher_best_set`
- `best_value`（意味・視点・確からしさ・尺度を含む）, `final_disc_difference`
- `excluded_value_count`
- `strong_search`（T1 の要約。他の品質では `null`。`completed_depth`, `best_move`, `pv`, `nodes`（10進数の文字列）, `stable_depth_count`, `score_gap`, `best_lower_bound`, `best_upper_bound`）
- `candidates`（`move`, `engine_count`, `value`, `value_stddev`, `q`, `regret`, `policy_target`, `rank`）
- `history`

値が無い項目は `null` にする。NaN や無限大は書かない。

## Dataset Pool への接続点

Dataset Pool（[dataset-pool.md](dataset-pool.md)）の現状と、family 単位の分割をどこで使うかを決める。

### 現状

- Dataset Pool の train/validation は Dataset Entry の `usage`（entry 単位）で決まる。局面やラベル単位で振り分ける仕組みは無い。
- 重複防止は `game_id` 単位の global dedupe（`DatasetRegistry::resolve()`）で行う。同じ局面が別の対局に現れる場合や、8対称形が別の局面として現れる場合は防げない。
- 局面単位の出力は `write_relabel_jsonl()`（`RelabelRecord` の1行 JSON）と `make_relabelled_dataset_entry()`（派生 Entry）にある。`TeacherLabel` を局面単位で書き出す経路は無い。

### 決めたこと

- 接続点は「局面単位の学習サンプルを書き出す時」とする。書き出し前に `assign_teacher_label_splits()` で側を決め、`require_no_cross_split_families()` で跨がりが無いことを確認する。跨がりがあれば例外で拒否し、ファイルを書かない。
- 既定は family 単位の分割とする。理由: 8対称形や同一局面を含む別対局は、entry 単位の `game_id` 重複除去では train と validation に跨がりうる。Issue #3 の「同一 family を train と validation へ跨がせない」に従う安全側の既定値である。
- entry 単位の `usage` による既存の挙動は変えない。局面単位の分割は派生 Entry の中で使い、Recipe の `usage` 検査は従来どおり行う。
- 分割の記録（manifest）は、`family_split_to_json()` の1行（`kadoka.family_split.v1`）を書き出し artifact として保存する。派生 Entry の `relabel_history` には次の形式で1行残す。

```text
family_split=kadoka.family_split.v1;seed=<seed>;validation_permille=<permille>;train_families=<n>;validation_families=<n>;cross_split_families=0
```

### 順序

1. 局面単位のラベルを family_id で分けるため、`assign_teacher_label_splits()` で側を得る。
2. `require_no_cross_split_families()` で跨がりを検査する。失敗時は書き出さずに拒否する。
3. 学習サンプルの artifact と `family_split` の1行を保存し、派生 Entry の `relabel_history` に上の1行を追加する。

### 実装（書き出しの形式）

- 関数: `build_family_split_teacher_artifact(labels, rule)`（`TeacherLabelSplitArtifact` を返す）。上の順序（分割・跨がり検査・記録）を行い、ファイルへは書かない。保存は呼び出し側が、戻り値を確かめてから行う。
- 形式: 側ごとに別の JSON Lines（`train_jsonl`・`validation_jsonl`。各行は `teacher_label_to_json()` の1行）。分割の記録は `split_manifest`（`kadoka.family_split.v1` の1行）と、派生 Entry へ残す `relabel_history_line` の2つ。側を文字列の段階で分けるため、学習と評価の混入を防ぐ。
- 拒否: family_id の無いラベルは `std::invalid_argument`。跨がりは `std::runtime_error`。どちらも内容を返さない。
- entry 単位の `usage` の既存挙動は変えない。

### 既定値の決め方

- 分割の既定は family 単位（`FamilySplitRule` の seed と validation 千分率）。seed と validation 千分率は利用者が渡す。
- 空の入力は、両側が空で family 数 0 の記録を返す。

### 派生 Entry の作成と書き出し（第17単位で実装）

- 作成: `make_family_split_teacher_datasets(parent, train_id, validation_id, run_id, created_at, labels, rule)`（`src/kadoka_othello/teacher_label_dataset.hpp`）が、`build_family_split_teacher_artifact()` で分割と跨がり検査を行い、側ごとの派生 Entry 2件を `derive_dataset()` で作る。ファイルへは書かない。
- usage: **分割の側に応じて決める**（この関数だけの規則）。train 側は `Training`、validation 側は `Validation`。親の usage は継承しない。理由: 1つの親から学習用と評価用の2件を作る時、親の usage を両方に入れると、学習用 Recipe に評価側が混ざるか、評価側が学習に使われるため。Recipe の usage 検査（`training` の Recipe に `validation` を混ぜない）と合わせて、用途分離を保つ。entry 単位の既存の規則（`make_relabelled_dataset_entry()` は親の usage を継承する）は変えない。
- 派生の元: `provenance.source_type = "derived"`、`parent_dataset` は親の `dataset_id`、`derivation_tag` は `teacher_label`。`game_ids` は側ごとに、その側のラベルの `game_id` を入力の順に重複なく集めた値（親の `game_ids` に含まれること）。どちらの側も1件以上なければ拒否する（空の Dataset は作らない）。
- 履歴: 両側の `relabel_history` に次の2行を残す。
  - `run=<teacher_run_id>;format=kadoka.teacher_label.v1;labels=<件数>`
  - `family_split=kadoka.family_split.v1;seed=<seed>;validation_permille=<permille>;train_families=<n>;validation_families=<n>;cross_split_families=0`
- 書き出し: `write_family_split_teacher_datasets(directory, entries)` は、次の4ファイルを `<名前>.tmp` へ書いてから、すべて書けた後に rename で正式な名前へ置き換える。
  - `<train id>.teacher_labels.jsonl`（train 側の教師ラベル、1行1件）
  - `<validation id>.teacher_labels.jsonl`（validation 側）
  - `<train id>.family_split.jsonl`（分割の記録、`kadoka.family_split.v1` の1行）
  - `<train id>.dataset_entries.jsonl`（派生 Entry 2行、`kadoka.dataset_entry.v1`。Dataset Pool の registry へ追加する材料）
  - 派生 Entry の `artifacts` には、両側の JSON Lines・分割の記録・派生 Entry の JSON Lines の名前を入れる。
- 拒否: 入力の検査（空・ID の重複・family_id の欠落・側が空）と跨がりの検査は、ファイルを書く前に行う。同名のファイルが書き出し先にあれば拒否し、既存の内容は変えない。
- 制限: rename は4つを順に行うため、rename の途中で失敗した場合は一部だけ新しい名前になりうる（fsync はしない）。Dataset Pool の registry への追記は行わない（呼び出し側が `dataset_entries.jsonl` を読んで登録する）。

### 未決（残件）

- 派生 Entry を Dataset Pool の registry へ登録し、`dataset_entries.jsonl` から追記する操作（CLI）は未実装。

## exact holdout による teacher 精度評価

### 目的と範囲

- 目的: 人間の対局から取った局面（holdout）で、厳密読み（exact）の最善手・勝敗・最終石差を正解として、教師の手の精度（最善手一致率・regret・勝敗の符号の一致）を測る。
- 範囲: holdout の分割、局面の再生と抽出、厳密値の求め方、教師の手との照合、集計と CLI。教師の手は、固定深さの参照教師と、強い教師（決定的な反復深化探索）の2つを同じ局面で評価し、並べて集計する。
- 対象の盤面は 8x8 の標準規則の対局だけ（PGN 取り込みの規則に従う）。

### 対局単位の分割（`assign_game_split()`）

- 分割は対局 ID（`game_id`）で決める。同じ対局のすべての局面は同じ側（train か holdout）に入るため、同一対局が両方に混ざらない。
- 規則: `game_id` を FNV-1a 64 bit で畳み込み、`seed` を splitmix64 で混ぜ、その値を 1000 で割った余りが `holdout_permille` 未満なら holdout、それ以外は train。乱数の状態を持たず、同じ入力なら常に同じ結果になる。
- 既定値は `holdout_permille=100`（約 10%）、`seed=1`。`holdout_permille` が 1000 を超えれば拒否する。
- 局面単位での振り分けはしない。

### 局面の再生（`replay_game_states()`）

- `convert_pgn_game()` が返す `GameRecord` の `board_states` は初期局面の1件だけである。途中の局面は、`aux_events` の `move`・`pass` を初期局面から順に再生して作る。
- 各事象の後の局面を、その事象の ply をそのまま ply にして並べる（事象の ply は指した後の手数）。`terminal` で止める。
- 手番側に合法手が無い局面（パスが必要な局面）は、パスの事象が記録される前の状態として残る。評価では `excluded_no_move` として外す。

### 厳密読みの規約（`solve_exact_root()`）

- 手番側の全合法手について、その手を指した後の局面を全窓の alpha-beta で完全読みし、終局時の石数差（手番側の石数マイナス相手の石数）を求める。空きマスは石数に数えない（`relabel` の exact と同じ規約）。
- 上限はノード数だけで決める（合法手の合計ノード数が `--max-nodes` に達したら打ち切り、`completed` を偽にする）。時間では決めないため、同じ入力なら結果は再現する。
- 探索の改善（#207）: 置換表（局面を D4 対称の代表形にそろえた鍵。上限 2^22 件を超えたら全て消す）、相手の合法手が少ない順の並べ替え（置換表の最善手を先頭）、2 手目以降の null window 探索（PVS）を使う。値は、置換表と並べ替えの有無によらず変わらない（素朴な全探索との照合テスト `test_exact_6x6_matches_naive_search` と、既存の参照実装との照合で確かめる）。
- 一辺 8 以下の盤（4・6・8）は、ビットボード版の完全読み（`src/kadoka_othello/bitboard_exact.cpp`、`bitboard_exact::solve_root`）で求める（#207）。`solve_exact_root()` の値・ノード上限の意味は配列版と同じで、配列版は `solve_exact_root_reference()` として参照実装に残す。一辺 8 以下の呼び出しは `standard_exact::BitboardExactSolver` 経由に切り替え済みで、根が pass・終局の局面だけは従来どおり探索せず完了扱いで返す（`doc/exact-solver.md`、#382）。ビットボード版は、合法手生成と反転をビット演算で行い、PVS・相手の合法手数による並べ替え（置換表の最善手を先頭）・D4 対称の代表形を鍵にした置換表（2^10〜2^22 件、上限はノード数から決まる）を使う。
- 照合: 4x4・6x6・8x8 の固定 seed 局面（残り空き 4〜16）で、ビットボード版と配列版の全合法手の石差が一致する（`kadoka_bitboard_exact_tests`）。6x6 の残り 6 では素朴な全探索とも一致する。CTest は中盤（6x6、残り空き 16）の照合までとし、初期局面は含めない。
- 6x6 初期局面（残り空き 32、先手番）の既知値（後手の勝ち、石差 -4）の照合は未達である。CTest の外で `kadoka_bitboard_exact_tool`（引数: 盤の一辺、ノード上限）により実測する。実測（Release、1 ノードあたり約 0.6 μs）:

| ノード上限 | 完了 | 経過時間 | 備考 |
|---|---|---|---|
| 2,000 万 | 未完了 | 約 12 秒 | 約 170 万ノード/秒 |
| 2 億 | 未完了 | 約 116 秒 | |
| 10 億 | 未完了 | 約 565 秒 | 約 177 万ノード/秒。-4 は未確定 |

- 必要なノード数は、この実測では確定していない（10 億ノードでも未完了）。配列版は空きが 1 増えるごとに約 2.1 倍のノードを要するため、初期局面はさらに多くのノードを要する見込みである。探索の改善（例: 置換表の大きさ・並べ替えの改良）は残件である。
- 改善の実測（6x6、中盤の局面、ノード数。同じ局面を同じ上限で読んだ時の完了の有無）: 空き 16 で約 25 万ノード（完了）、空き 20 で約 530 万ノード（完了）。空き 32（6x6 の初期局面）は 5,000 万ノードでも完了しない（PVS と置換表の最善手を入れた後も同じ）。空きが 1 増えるごとに約 2.1 倍になるため、初期局面は桁違いに多くのノードが要る見込みである。既知の石差 -4 の照合は、この上限では実行できないため、テストにしていない。
- 計算時間の実測（作業データ、1局面あたり。ノード数は約 6.6 μs/ノード）:

| 残り空き | 1局面の計算時間（目安） | 扱い |
|---|---|---|
| 6 | 約 1 ms | 評価対象 |
| 8 | 約 4 ms | 評価対象 |
| 10 | 約 84 ms | 評価対象 |
| 12 | 約 0.8 秒（最大 約 6 秒） | 評価対象（上限は `--max-nodes 2000000`、約 14 秒以内） |
| 14 | 約 127 秒（1,870 万ノード） | 対象外（1局面でも時間が大きすぎる） |

- 残り空き 14 以上は評価の対象から外す。残り空き 12 以下の範囲で、ノード上限に達した局面は `excluded_budget` として数える（今回の実測では 0 件）。

### 参照教師と照合

- 参照教師（`reference_teacher_move()`）は、合法手を1手指した後の固定深さ（既定 3 手）の alpha-beta で、標準の 8x8 重み付き盤評価により手を選ぶ。同点は合法手の並びで先の手。
- これは非 exact の基準線であり、relabel の強い教師（engine manifest を使う教師）の代わりではない。強い教師は下の「強い教師の評価」で、同じ局面に対して測る。
- 照合（`score_teacher_move()`）: 最善値を全合法手の厳密値の最大とし、教師の手の厳密値との差を regret（0 以上）とする。`best_match` は教師の手が最善値と同点なら真（最善手の集合に含まれる）。`wdl_match` は教師の手の厳密値の符号（勝ち・引き分け・負け）と最善値の符号が一致するか。教師の手が合法手に無い時は照合できず `illegal_teacher` として数える。

### 強い教師の評価

- 強い教師の手は `run_iterative_deepening()` の探索（`strong_search`。深さ1から最大深さまで、完了した反復の最善手）から取る。手は `last_completed_best_move()` で求め、同じ局面の厳密読みの結果と `add_to_summary()` で照合する。参照教師と同じ集計の規則を使う。
- 探索の打ち切りはノード数だけで決める（1局面の上限 `--strong-max-nodes`、既定 1,000,000）。上限に達した反復は完了しないため、最後に完了した深さの手を使う。1つも完了しなければ教師の手は無く、評価から外す（`excluded_no_move` と同じ扱いの局面数は、合法手が無い局面の数と一致する）。
- 同じ探索の記録は `strong_search_record_from_trace()` と `judge_strong_search()` に渡し、T1 の判定の理由を数える（`strong_verdict_<理由>`）。判定は創作支援ライブラリ（`kadoka_othello_creator_support`）にあるため、holdout の CLI もその gate の中でビルドする。
- 参照教師と強い教師の厳密読みの時間は共通の厳密読みの時間として1回だけ数える。強い教師の計算量は `strong_search_nodes_total`・`strong_search_ms_*` として別に出す。
- 強い教師の集計は `strong_` の接頭辞、残り空きマス数ごとは `strong_empties_<k>_` の接頭辞で出す。

### 集計と指標

| 指標 | 意味 |
|---|---|
| `positions` | 入力の局面数 |
| `excluded_budget` | 厳密読みがノード上限に達した局面数（評価から外す） |
| `excluded_no_move` | 手番側に合法手が無い局面数（評価から外す） |
| `evaluated` | 教師の手と照合した局面数（率と平均の分母） |
| `best_match_rate` | 最善手（最善値と同点の手を含む）と一致した割合 |
| `wdl_match_rate` | 勝敗の符号が一致した割合 |
| `regret_mean` | regret の平均（regret MAE。最善との石差の平均） |
| `regret_max` | regret の最大値 |
| `exact_nodes`・`exact_ms_total`・`exact_ms_max` | 厳密読みのノード数・経過時間（合計と最大） |

- 残り空きマス数ごとの集計を `empties_<k>_` の接頭辞で併せて出す。
- 強い教師の集計は、`--strong-depth` を指定した時だけ `strong_` の接頭辞で追加する（既定の出力は変えない）。

### CLI

- `kadoka_holdout_extract_tool`: PGN（引数で受ける。リポジトリ内のデータは使わない）から、残り空き範囲の局面を抜き出し、対局単位で holdout と train の BoardState JSONL に分けて書く。`--empties MIN-MAX`（既定 1-16）・`--holdout-permille`（既定 100）・`--seed`（既定 1）・`--holdout-out`・`--train-out` を受ける。件数を key=value で出す。
- `kadoka_holdout_eval_tool`: holdout の BoardState JSONL を読み、厳密読みと参照教師の手を照合して集計を key=value で出す。`--max-nodes`（既定 2000000）・`--teacher-depth`（既定 3）・`--limit` を受ける。`--strong-depth D`（既定 0 = 強い教師を評価しない）と `--strong-max-nodes N`（既定 1000000）を指定すると、強い教師の集計を同じ出力に並べて追加する。

### 作業データでの実行（リポジトリ外）

- 作業データは年別の PGN 50 件（138,599 局。変換できた局は 138,186 局）。出力は作業用ディレクトリに置き、リポジトリには入れない。
- 抽出（残り空き 1〜16、`holdout_permille=100`、`seed=1`）: holdout は 13,776 局・234,619 局面、train は 124,278 局・2,117,037 局面。両者に共通の対局は 0 件（対局 ID の交わりで確認）。残り空きごとの holdout 件数は 1 空きで 16,918、16 空きで 13,915 である。
- 評価（残り空き 1〜12 の各 60 局面、計 720 局面を `seed=1` で無作為抽出。残り空き 13 以上は計算時間の都合で抽出しない）:

| 残り空き | 評価 | 手番パス（除外） | 最善手一致率 | regret 平均 | regret 最大 |
|---|---|---|---|---|---|
| 1 | 51 | 9 | 1.000 | 0.00 | 0 |
| 2 | 53 | 7 | 1.000 | 0.00 | 0 |
| 3 | 45 | 15 | 1.000 | 0.00 | 0 |
| 4 | 52 | 8 | 1.000 | 0.00 | 0 |
| 5 | 52 | 8 | 0.481 | 5.35 | 26 |
| 6 | 58 | 2 | 0.707 | 3.33 | 40 |
| 7 | 58 | 2 | 0.690 | 2.26 | 18 |
| 8 | 59 | 1 | 0.373 | 5.75 | 24 |
| 9 | 58 | 2 | 0.569 | 2.57 | 16 |
| 10 | 57 | 3 | 0.439 | 4.77 | 24 |
| 11 | 60 | 0 | 0.600 | 4.03 | 42 |
| 12 | 60 | 0 | 0.483 | 5.53 | 40 |

- 全体: `positions=720`・`excluded_budget=0`・`excluded_no_move=57`・`illegal_teacher=0`・`evaluated=663`・`best_match_rate=0.6818`・`wdl_match_rate=0.9095`・`regret_mean=2.92`・`regret_max=42`。厳密読みの合計は約 161 秒（24,257,958 ノード）、1局面の最大は約 5.8 秒。
- 残り空き 1〜4 の一致率が 1.000 なのは、合法手が少なく選択の余地が小さいためである（評価数が少ないことに注意）。

#### 強い教師と参照教師の並べた集計（同じ720局面・同じ seed）

強い教師は `--strong-depth 12 --strong-max-nodes 1000000` で評価した（局面ごとに、ノード上限に達するまで深さ1から最大12まで反復し、最後に完了した反復の最善手を使う）。

| 残り空き | 評価（参照・強い） | 参照: 一致率 | 参照: regret 平均 | 強い: 一致率 | 強い: regret 平均 |
|---|---|---|---|---|---|
| 1〜4 | 51・51 / 53・53 / 45・45 / 52・52 | 1.000 | 0.00 | 1.000 | 0.00 |
| 5 | 52・52 | 0.481 | 5.35 | 1.000 | 0.00 |
| 6 | 58・58 | 0.707 | 3.33 | 1.000 | 0.00 |
| 7 | 58・58 | 0.690 | 2.26 | 1.000 | 0.00 |
| 8 | 59・59 | 0.373 | 5.75 | 1.000 | 0.00 |
| 9 | 58・58 | 0.569 | 2.57 | 1.000 | 0.00 |
| 10 | 57・57 | 0.439 | 4.77 | 1.000 | 0.00 |
| 11 | 60・60 | 0.600 | 4.03 | 1.000 | 0.00 |
| 12 | 60・60 | 0.483 | 5.53 | 0.867 | 0.78 |

- 全体（参照 / 強い）: `evaluated=663` / `663`、`best_match_rate=0.681750` / `0.987934`、`wdl_match_rate=0.909502` / `1.000000`、`regret_mean=2.920060` / `0.070890`、`regret_max=42` / `9`。
- 教師の手が取れなかった局面（手番側の合法手が無い）は両者とも 57 件で、評価から外した。強い教師は、それ以外の局面で必ず教師の手を出した（`strong_no_completed_iteration=57` は合法手が無い局面と一致する）。
- 強い教師の完了した最後の深さは 9〜12（平均 11.97）。T1 の判定は `Accepted` が 609 件、`BestMoveUnstable` が 53 件（深さで最善手が反転した）、`DepthTooShallow` が 1 件（完了深さ 9）。
- 計算時間（作業データ、このラン1回の実測）: 参照教師の厳密読み 合計 約 24.3 秒・1局面の最大 約 0.85 秒（ノード数は前回の実測と同じ 24,257,958。前回の時間は別の負荷下の計測）。強い教師の探索 合計 約 75.6 秒（65,573,447 ノード）・1局面の最大 約 1.35 秒。
- 読み方: 強い教師は、この範囲の局面では厳密読みにほぼ一致する（12 空きでも 0.867）。これは深さと探索の強さの上限を示すもので、relabel の engine による教師の精度ではない。

### 既知の制限

- 評価した強い教師は、この節の反復深化探索（`run_iterative_deepening()`）だけである。relabel の engine の探索結果による教師（engine の manifest が要る）の精度は、この環境では測っていない。
- 教師の手を外部ファイルから読む経路は無い。強い教師の評価は、同じ BoardState を `kadoka_relabel_tool` に与えた結果から手を取り出す入口を追加して行う。
- 残り空き 13 以上は、1局面の厳密読みが数分かかるため評価していない。残り空き 14 は 1 局面で約 127 秒（1,870 万ノード）であった。
- 手番側に合法手が無い局面は、パスの扱いで評価から外す（57 件、約 8%）。

## 未実装（残件）

- relabel の engine 結果を深さごとに分けて `StrongSearchTrace` に書く経路。反復深化探索（`run_iterative_deepening()`）は作ったが、relabel の engine（既存の `RelabelEngineResult` は深さを1つ（`metrics.depth`）しか持たない）へは接続していない。
- relabel の engine 結果（engine の manifest が要る）による強い教師の exact holdout 評価は、この環境では未実施。教師の手を外部ファイルから読む入口も未実装（参照教師と反復深化の評価は「exact holdout による teacher 精度評価」の節）。
- 置換表（TT）を使う枝刈り・aspiration window は未実装。今回の反復深化は alpha-beta のみで、時間ではなくノード上限で止める。

## 関連コード

- `src/kadoka_othello/teacher_label.hpp` / `src/teacher_label.cpp`（T1 の判定 `judge_strong_search()` と割り当て `build_strong_teacher_label()` を含む）
- `src/kadoka_othello/holdout_eval.hpp` / `src/kadoka_othello/holdout_eval.cpp`（対局単位の分割・局面の再生・厳密読み・参照教師・照合と集計）
- `src/kadoka_othello/strong_search.hpp` / `src/kadoka_othello/strong_search.cpp`（決定的な反復深化探索 `run_iterative_deepening()`、固定深さ alpha-beta `negamax_fixed_depth()` と重み付き盤評価。参照教師と共有する）
- `src/tests/strong_search_tests.cpp`（`kadoka_strong_search_tests`。静的評価との一致・素朴な全探索との一致・全深さの厳密値との一致・深さごとの記録・予算打ち切りの記録・合法手なし・holdout 集計への接続）
- `src/tests/holdout_eval_tests.cpp`（`kadoka_holdout_eval_tests`。分割の決定性・範囲の両端・再生の ply・1手局面の厳密値・素朴な全探索との一致・予算の打ち切り・照合の一致と regret・集計）
- `src/tools/holdout_extract_tool.cpp`（`kadoka_holdout_extract_tool`）・`src/tools/holdout_eval_tool.cpp`（`kadoka_holdout_eval_tool`）
- `src/tests/teacher_label_tests.cpp`（`kadoka_teacher_label_tests`。T1 の採用・閾値の境界・反転・境界不完全・PV/ノード欠落・T0 優先・JSON 往復を検査する。探索の trace の変換（止まった反復・深さの欠け・完了が無い時）と、family 単位の書き出し（側の混入が無いこと・family_id 欠落の拒否）も検査する）
- `src/kadoka_othello/candidate_coverage.hpp` / `src/kadoka_othello/candidate_coverage.cpp`
- `src/tests/candidate_coverage_tests.cpp`（`kadoka_candidate_coverage_tests`。hard negative の枠・上限・決定性・不正入力を含む）
- `src/kadoka_othello/hard_negative.hpp` / `src/kadoka_othello/hard_negative.cpp`（危険そうな手の判定 `dangerous_looking_moves()`）
- `src/tests/hard_negative_tests.cpp`（`kadoka_hard_negative_tests`。角を開く手・既に開いた角・違法手・6x6 を検査する）
- `src/relabel.cpp` の `filter_coverage_candidates()`（relabel runner の coverage モード）
- `src/tests/relabel_tests.cpp`（既定の候補モード、coverage モードの接続、上限0の拒否）
- `src/kadoka_othello/canonical_family.hpp` / `src/kadoka_othello/canonical_family.cpp`
- `src/tests/canonical_family_tests.cpp`（`kadoka_canonical_family_tests`）
- `src/kadoka_othello/family_split.hpp` / `src/kadoka_othello/family_split.cpp`
- `src/tests/family_split_tests.cpp`（`kadoka_family_split_tests`）
- `src/kadoka_othello/family_label_merge.hpp` / `src/kadoka_othello/family_label_merge.cpp`（同一 family の重複ラベルの統合）
- `src/tests/family_label_merge_tests.cpp`（`kadoka_family_label_merge_tests`）
- `src/kadoka_othello/relabel_checkpoint.hpp` / `src/kadoka_othello/relabel_checkpoint.cpp`（work item key・budget 判定・checkpoint と再開の規則）
- `src/kadoka_othello/relabel_checkpoint_file.hpp` / `src/kadoka_othello/relabel_checkpoint_file.cpp`（checkpoint のファイルの読み込み・原子的な書き出し・FNV-1a の hash）
- `src/relabel.cpp` の `relabel_positions()`（checkpoint 付きの計画・上限確認・記録。`prepare_resumable_run()`・`decide_stop()`・`record_completed_work()` などの補助関数）
- `src/tests/relabel_tests.cpp` の `test_checkpoint_resume_suite()`（中断と再開・破損 checkpoint・別 run の拒否・重複 family の拒否・無効時の従来どおりの結果）
- `src/tests/relabel_checkpoint_tests.cpp`（`kadoka_relabel_checkpoint_tests`。key の一意性・checkpoint の JSON 往復・完了済みの再実行の抑止と二重計上の防止・上限超過の拒否・旧形式と不正入力の拒否を検査する）
- 正準化の土台: `src/kadoka_othello/position_identity.hpp`（`map_position_under_symmetry()` を含む）
- 入力: `src/kadoka_othello/relabel.hpp` の `RelabelRecord`
