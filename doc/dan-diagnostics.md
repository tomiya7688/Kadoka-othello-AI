# 有段者型AI の候補単位 diagnostics と human-style fixture

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 有段者型AIが「なぜその手を選んだか」を候補ごとに検証できる trace（diagnostics）と、勝率ではなく特徴の関係で退行を捕まえる human-style fixture を定める（Issue #332）。
- 状態: 候補単位の trace（`inspect_dan`）、診断の key 形式（`dan.*`）、fixture の読み込みと relation assertion（9 種）、性質の検査（色反転・決定性・合法手のみ・有限値・副作用なし・転置対称・seed の多様性）、fast/extended の ctest 登録は実装済み。`think()` への接続、定石・parity 特徴・終盤の fixture、behavior diff report、#387 の共通 envelope への接続は未実装（下の「完了条件の状況」を参照）。
- 最終確認日: 2026-12-05
- 関連文書: [Phase Profile](phase-profile.md)（phase と blend）、[中盤評価器](midgame-evaluator.md)、[偶数理論 / parity evaluator](parity-evaluator.md)、[終盤評価器](late-evaluator.md)、[候補手の randomizer](candidate-randomizer.md)、[ScoreValue](score-value.md)。
- 範囲: 8x8 盤面で、手番側の合法手ごとに各評価器の結果を集め、合成 score・選択確率・対象外の理由を候補単位の trace にすること。fixture は盤面・設定・relation assertion の検査まで。
- 対象外: `think()` の経路（hot path）に trace の構築を入れること、League の強さ判定、人間の段位認定、Game Record 本体への diagnostics の混入、定石の表を使う fixture（後続）。

## 目的と基本フロー

有段者型AIの判断は、phase・中盤・偶数理論・終盤・候補選択の段階を経る。勝率だけの回帰では「解放度を使わなくなった」「石数 greedy へ戻った」「parity を無視した」を見逃すため、候補単位の trace と特徴の関係の検査を持つ。

```text
盤面・手番
  -> phase（phase_input_from_board・detect_phase）
  -> 合法手ごとの評価（midgame を常に、parity と late は重みが有効な時だけ）
  -> 候補ごとの合成 score（blend の重みの和）
  -> randomizer::select_candidate（確率・対象判定・選択）
  -> DanTrace（inspect 専用）-> dan_trace_diagnostics（key と value）
```

`think()` は selected move と最小限の計測値だけを返し、trace は作らない。trace は `inspect_dan` だけが作る。

## trace の構造

| 要素 | 内容 |
| --- | --- |
| `DanTrace` | phase・候補の一覧・選ばれた手・選択 profile の名前と fingerprint・乱数の消費数 |
| `DanCandidateTrace` | 手・合成 score・blend・raw feature（`midgame.raw.*`）・重み付き寄与・評価器の診断・対象判定・確率・選択・対象外の理由 |
| 対象外の理由 | `absolute_gap`・`relative_gap`・`candidate_limit` のどれか。対象なら空 |

候補は `rules::legal_moves` の順に並ぶ。評価器が呼ばれなかった成分（重みが 0 の parity・late）は診断に入らない。

## 合成 score（暫定）

候補の合成 score は、各評価器の score を blend の重みで足したものである。

```text
total = midgame_weight * mid_score
      + parity_weight * parity_score   （parity_weight > 0 の時だけ）
      + late_weight * late_score       （late_weight > 0 の時だけ）
```

評価器ごとに score の尺度（scale_id）が違うため、この合成値の尺度は暫定であり、`kDanCompositionScaleId`（`dan.blend.provisional.v1`）で示す。尺度の統一は #384 の contract で行い、その後にこの式を置き換える。合成値を使う randomizer の閾値（gap）も、この暫定尺度に依存する。

## 診断の key

| key | 内容 |
| --- | --- |
| `dan.trace.schema_id` / `dan.trace.schema_version` | trace の形式（`kadoka.dan_trace.v1`・版 1） |
| `dan.section.phase` など | 各 section の版（`dan.phase.v1`・`dan.midgame.v1`・`dan.parity.v1`・`dan.late.v1`・`dan.selection.v1`） |
| `phase.*` | `phase_diagnostics` の出力をそのまま使う |
| `dan.selection.*` | 選択 profile の名前・fingerprint・乱数の消費数・選ばれた手・添字 |
| `dan.candidate.<手>.total` など | 候補の合成 score・対象判定・確率・選択・対象外の理由 |
| `dan.candidate.<手>.midgame.*` | `midgame_diagnostic_fields` の出力（raw feature・寄与・mid_score） |
| `dan.candidate.<手>.parity.*` | `parity_diagnostics` の出力（parity 重みが有効な時だけ） |
| `dan.candidate.<手>.late.*` | `late_diagnostics` の出力（late 重みが有効な時だけ） |

手の記号は列 a-h・行 1-8（例: `d6`）。数値は小数点以下 6 桁の固定書式にする。各評価器の診断は、その評価器の関数をそのまま使い、重複して実装しない。

## relation-based fixture

fixture は JSON で、盤面と設定と assertion の列を持つ。exact な手ではなく、score の大小・特徴の大小・候補の対象判定・phase の関係を検査する。

### 形式

| 項目 | 内容 |
| --- | --- |
| `id` / `tier` / `fixture_version` | 識別子（英数字・`-`・`_`）、`fast` か `extended`、版 |
| `provenance` | `source_kind`（`artificial`・`human_lesson`・`game_record`）、`created_by`、`expected_theory` |
| `phase_profile` / `selection_profile` / `seed` | builtin の phase profile、選択 profile（`deterministic`・`dan_like_standard`・`low_variance`）、root seed |
| `side` / `board` | 手番（`B` か `W`）、8 行の盤面（`.` 空き・`B` 黒・`W` 白） |
| `assertions` | relation assertion の列 |

盤面は canonical CoreState ではなく行の文字列で持つ。CoreState 形式への移行は後続とする。

### assertion の種類（実装済み 9 種）

| 種類 | 意味 |
| --- | --- |
| `phase_is` | 代表 phase が指定の値（OPENING・MIDGAME・PARITY・LATE） |
| `phase_weight_range` | blend の成分（opening・midgame・parity・late）が範囲内 |
| `score_gt` | 候補 a の合成 score が候補 b より大きい |
| `feature_lt` / `feature_gt` | 候補の raw feature（`midgame.raw.` を除いた名前）の大小 |
| `candidate_eligible` | 候補が randomizer の対象かどうか |
| `forbidden_move` | 候補が合成 score の最上位ではない |
| `preferred_any_of` | 合成 score の最上位が指定の手のどれか |
| `selected_score_gap_max` | 選ばれた手と最上位の差が上限以下 |

未実装の種類（`book_hit`・`book_miss`・`parity_region_size`・`parity`・`terminal_semantic` など）は読み込み時に拒否する（fail closed）。実装するまで fixture には書けない。

### 性質の検査

fixture ごとに次を検査する。

| 性質 | 内容 | tier |
| --- | --- | --- |
| 合法手のみ | 候補が `rules::legal_moves` と一致する | fast |
| 有限値・確率 | 合成 score が有限で、確率が 0 以上 1 以下 | fast |
| 副作用なし | 盤面を変えない | fast |
| 決定性 | 同じ入力から同じ trace と診断になる | fast |
| 色反転 | 黒白と手番を入れ替えても、合成 score が変わらない | fast |
| 転置対称 | 転置した局面で、合成 score が手の位置だけ入れ替わる | extended |
| seed の多様性 | seed を 200 通り変えると、対象が 2 件以上ある時に 2 手以上を選ぶ | extended |

## 実行と CI の階層

| ctest 名 | 内容 |
| --- | --- |
| `kadoka_dan_diagnostics_fast` | 単体の検査と tier が fast の fixture、性質の検査（通常 CI） |
| `kadoka_dan_diagnostics_extended` | 全 fixture と、転置対称・seed の多様性（拡張 CI） |

League の千局規模の対局は、この単体 CI に混ぜない。

## fixture の一覧

| id | tier | 検査している理論 | 主な assertion |
| --- | --- | --- | --- |
| `mid-corner-001` | fast | 角が取れる局面では角を取る手が最上位 | `preferred_any_of` a1 |
| `mid-x-square-001` | fast | 角が空のまま X 打ち（b2）は最上位にしない | `forbidden_move` b2 |
| `mid-openness-001` | fast | 解放度 0〜1 の静かな手は、4 以上の大量返しより優先 | `feature_lt`・`score_gt` |
| `phase-parity-001` | fast | 空き 14 で parity の weight が 1.0、代表は PARITY | `phase_is`・`phase_weight_range` |
| `phase-parity-ramp-001` | fast | 空き 16 は parity と midgame の weight が両方とも途中 | `phase_weight_range` |
| `phase-late-001` | fast | 空き 6 は late の weight が 1.0、代表は LATE | `phase_is`・`phase_weight_range` |
| `phase-midgame-001` | fast | 空き 30 は midgame の weight が 1.0、代表は MIDGAME | `phase_is`・`phase_weight_range` |
| `selection-deterministic-001` | fast | deterministic 選択は合成 score の最上位を選ぶ | `selected_score_gap_max` 0 |
| `mid-corner-ext-001` | extended | 角 a8 は corner_gain を持つ（f7 より高い特徴） | `feature_gt` |

### 既知のギャップ

`mid-corner-ext-001` の局面では、角 a8 の合成 score（-16.3）が静かな手 f7（-13.4）より低い。a8 は `corner_gain=1` だが、着手で開放度が 5 と大きいため、現在の中盤の重み（#328）では f7 が最上位になる。このため fixture は「角の特徴が立つ」ことだけを検査し、最上位の preference は検査しない。角の価値と開放度の釣り合いは、重みの調整（#333・#441）で決める。

## 完了条件の状況

Issue #332 の完了条件に対する現時点の状況を示す。未達の項目は理由を書いて未チェックのまま残す。

| 完了条件 | 状況 | 理由・残件 |
| --- | --- | --- |
| #387 envelope integration | 未達 | #387 が open のため、既存の `AIDiagnostic`（key と value）の形式で接続した。envelope への接続は #387 後に行う |
| component schema versions | 達成 | `dan.section.*` と `dan.trace.schema_version` を出す |
| relation-based fixture format | 達成（一部） | 9 種の assertion を実装。残りの種類は未実装のため拒否する |
| opening fixtures | 保留 | 定石の表（#326 の lookup）を fixture で使う接続が未実装。人間の定石の実データが必要 |
| openness/mobility fixtures | 一部 | `mid-openness-001` のみ。相手の mobility の fixture は未作成 |
| X/C/corner fixtures | 一部 | 角（2 件）と X（1 件）。C・corner concession の fixture は未作成 |
| parity/pass/reverse fixtures | 未達 | phase の ramp のみ検査。parity の特徴の relation（領域・pass・逆 parity）は未作成 |
| late fixtures | 一部 | late の phase のみ。exact terminal・確定石の fixture は未作成 |
| randomizer fixtures | 一部 | deterministic の選択と seed の多様性。固定 seed の replay の fixture は未作成 |
| symmetry/color property tests | 一部 | 色反転（fast）と転置（extended）。残りの D4 対称は未実装 |
| fast/extended CI | 達成 | ctest に fast と extended を登録した |
| behavior diff report | 未達 | 変更前後の差分を出す仕組みは未実装 |
| think hot path regression | 未達 | 有段者型AI は `IAIEngine` に接続されていない。接続後に、think の結果が trace の有無で変わらないことを検査する |

人間の対局記録（`human_lesson`・`game_record`）を使う fixture は、出典と利用条件の確認が必要なため保留とする。現時点の fixture はすべて `artificial` である。

## 判断記録

- 候補の合成 score は暫定とする。評価器の尺度が未統一（#384）のため、閾値の意味を固定しない。
- trace は `inspect_dan` だけが作り、`think()` の経路には入れない。hot path の計算を増やさないため。
- 評価器の診断は、評価器の関数の出力をそのまま使う。同じ項目を再実装しない。
- 盤面は行の文字列で持つ。canonical CoreState への移行は、定石や parity の fixture を増やす時に行う。

## テスト

- 実装: `src/kadoka_othello/dan_diagnostics.{hpp,cpp}`、`src/kadoka_othello/dan_fixture.{hpp,cpp}`
- テスト: `src/tests/dan_diagnostics_tests.cpp`（引数 `fast` か `extended`）
- fixture: `src/tests/fixtures/dan/*.json`
- 実行: `ctest -R kadoka_dan_diagnostics -j1`
