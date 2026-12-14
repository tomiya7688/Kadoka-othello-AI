# ScoreValue

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`ScoreValue` は、スコアの数値と、その意味（semantic）・符号の基準（perspective）・確からしさ（certainty）・尺度ID（scale_id）をまとめて保持する共有型である。裸の `double` で value・Q・石差を受け渡さないための型で、実装は `src/kadoka_othello/score_value.hpp` と `src/score_value.cpp` にある。

## 目的

value / Q / 勝敗 / 石差を裸の `double` で渡すと、符号の基準や意味を取り違えても型検査で検出できない。ScoreValue は、意味と視点を値の一部として運ぶことで、色反転や尺度の混同を防ぐ。

## 型

| 型 | 値 |
| --- | --- |
| `ScoreSemantic` | `Heuristic` / `Value` / `Q` / `WinDrawLoss` / `DiscDifference` |
| `ScorePerspective` | `SideToMove` / `Black` / `White` / `RootPlayer` / `None` |
| `ScoreCertainty` | `Estimated` / `Exact` |

`ScoreValue` のフィールドは `value`、`semantic`、`perspective`、`certainty`、`scale_id` の 5 つである。

## 規則

- `RootPlayer` は探索の根のプレイヤーを指す。根の識別と一緒にのみ解釈する。
- 正規化された値（`Value` / `Q` / `WinDrawLoss`）は `[-1, 1]` に収まる。
- `DiscDifference`（石数差）は整数値である。盤面サイズに依存する値域は検査しない。
- 石数差を正規化された値へ暗黙に変換しない。
- `scale_id` は空にしない。
- `None` は符号の基準を持たない値（手番やプレイヤーに依存しない値）を表す。他の視点への変換は拒否する（同じ `None` への変換だけ許す）。Obake の2つの producer は、色対称の評価なので `None` を使う（#450）。

## 操作

| 関数 | 役割 |
| --- | --- |
| `validate_score` | 有限性・値域・整数性・`scale_id` の空でないことを検査する |
| `convert_perspective` | 視点を付け替える。解決後の絶対プレイヤーが異なる時だけ符号を反転する。`None` と他の視点の間は `invalid_argument` にする |
| `negate_for_negamax` | ネガマックス探索で値の符号だけを反転する。視点は変えない |
| `to_string` / `parse_*` | 列挙値と文字列を相互変換する。文字列は artifact・inspect の境界だけで使う |

`SideToMove` は局面の手番、`RootPlayer` は根のプレイヤーで、絶対プレイヤー（黒・白）へ解決してから比較する。

## 適用状況

- `AICandidate`: 読み取り関数 `candidate_value_score` と `candidate_q_score` で `ScoreValue` を得られる（#450）。格納の型は `double` のまま。scale_id は仮の `ai.candidate.unspecified.v1`。
- Relabel: 原本ラベル・候補評価・導出ラベルの `value` を `std::optional<ScoreValue>` にした。完全読みの値は `DiscDifference` / `Exact` / `SideToMove`（`scale_id` は `relabel.exact_disc_difference.v1`）。engine 由来の値は `AICandidate` の既定契約（`Heuristic` / `SideToMove`）を引き継ぎ、確かさは `Estimated`（`scale_id` は `relabel.engine_value.v1`）。JSON 出力の数値は従来と同じ。

## 未適用（後続）

Issue #453 の完了条件のうち、次は未対応である。

- Candidate / Tree / ML / Fusion の各 adapter
- `AICandidate` の producer ごとの意味と尺度の確定（#450）。外部 AI・パッケージ・script evaluator は `doc/ai-protocol.md` の表で「未確定」のまま、既定値を仮定として使う

## テスト

- `None` の文字列往復、`None` と他の視点の間の変換の拒否（`test_none_perspective_contract`）。

`src/tests/score_value_tests.cpp`（CTest 名 `kadoka_score_value_tests`）で次を検査する。

- 列挙と文字列の往復変換、未知の文字列の拒否
- 値域・有限性・石数差の整数性・`scale_id` の境界
- 色反転・`SideToMove` の解決・`RootPlayer` の解決・変換の対称性
- negamax の符号反転
