# Random AI

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: Random AI（`kadoka.random`）を、合法手の一様 sampler として固定し、他の character AI と比べる基準（control）にする（Parent #83）。
- 状態: 合法手だけから一様に選ぶ `RandomAI`（`src/ai.cpp`）を再利用する。#291 で、合法性・固定 seed の再現・6/8/10 盤面の回帰をテストで固定した。
- 最終確認日: 2026-12-23（#83 の完了条件を証跡で確認）

## Parent #83 の完了条件と証跡

| 完了条件 | 固定している場所 |
| --- | --- |
| uniformity statistical test | `kadoka_random_uniformity_tests`（カイ二乗、#292） |
| fixed seed replay | `kadoka_random_ai_tests` の `test_fixed_seed_replays_same_game` |
| legal-only | `kadoka_random_ai_tests` の `test_legal_only_on_all_board_sizes` |
| 3 board size（6・8・10） | 上の 2 件の両方で 6・8・10 を回す |
| benchmark/control package の固定 | `kadoka_control_profile_tests`（#293）と `official/packages/random/manifest.json` |
| AI Catalog の基準個体としての versioning | control profile の version `0.1.0` と fingerprint `fnv1a64:a2c2b188e7685651` |

ctest は Linux の Release build で 243 件すべて通過した。

## 目的

Random AI は他の AI の強さの下限と、character の距離を測る基準になる。そのため次の性質を変えないことを目的とする。

- 手は必ず盤面の合法手から選ぶ。
- feature・評価関数・定石・探索を使わない。
- 同じ seed なら同じ局になる（explicit seed）。

## 範囲

| 項目 | 内容 |
| --- | --- |
| 手の生成 | `rules::legal_moves` で合法手を作り、`std::mt19937_64` の出力を合法手の数で割った余りで 1 手を選ぶ。分布クラスは処理系で結果が違うため使わない（64bit の剰余の偏りは無視できる）。Windows と POSIX で同じ手になる |
| 乱数 | コンストラクタの explicit seed を `std::mt19937_64` に渡す。0 は OS の乱数を使う既存規約 |
| 対応盤面 | 6・8・10（manifest の `board_sizes`） |
| 合法手が無い時 | `think` は `std::invalid_argument` を投げる。pass は Game が扱い、AI は手を返さない |
| 使わないもの | feature、evaluator、opening book、探索 |

## テスト

`src/tests/random_ai_tests.cpp`（`kadoka_random_ai_tests`）で次を固定する。

- 6・8・10 の盤面で、Game を最後まで指し、RandomAI の手が毎手 `legal_moves` に含まれる（legal-only）。
- 同じ seed の 2 局は手の列が一致し、別の seed の局は一致しない（fixed seed）。
- 空きマスが無く合法手が無い盤面では `think` が `std::invalid_argument` を投げる。

## 一様性検定（#292）

`src/tests/random_uniformity_tests.cpp`（`kadoka_random_uniformity_tests`）は、カイ二乗検定で一様性を検査する。

| 項目 | 内容 |
| --- | --- |
| 代表局面 | 6・8・10 の初期局面と、先頭の合法手を選んで 6 手進めた局面（合法手 2 手以上）。乱数を使わず作る |
| 抽出数 | 1 seed あたり 6000 回。seed は固定（3 組・5 組）なので結果は毎回同じになり、flaky にならない |
| 棄却限界 | 自由度（手の数 - 1）の Wilson-Hilferty 近似で、片側 p=0.001（z=3.09）を使う |
| 検出力 | 先頭の手を確率 0.5 で選ぶ偏ったサンプラーは、すべての代表局面で棄却される |

RandomAI は代表局面すべてで棄却されない。検定の結果（統計量と限界）は標準出力に出す。

regression artifact は `src/tests/fixtures/random/uniformity-artifact-001.json`（スキーマ `random-uniformity-artifact-v1`）に置く。
代表局面ごとに、RandomAI と偏ったサンプラーの `chi2`・`critical`・`uniform` を小数 3 桁で書く。テストは生成結果を fixture と一字一句比べ、差があれば生成結果を標準エラーに出して失敗する。
fixture を更新するのは、統計の計算や代表局面を意図して変えた時だけにする。

## Control profile と fingerprint（#293）

Random AI は他の character AI の比較基準（control）なので、strategy と版を固定し、強化されていないことを監査できるようにする。

| 項目 | 内容 |
| --- | --- |
| 型 | `ControlProfile`（`src/kadoka_othello/control_profile.hpp`）。id・version・strategy・uses_legal_moves・declared_inputs |
| 既定の profile | `random_control_profile()`。id `kadoka.random`、version `0.1.0`、strategy `uniform_legal_sample`、合法手を使う、入力は board・side_to_move・legal_moves |
| 正準な文字列 | `kadoka.control.v1\|id=...\|version=...\|strategy=...\|legal=1\|inputs=...`。値に `\|` `=` `,` と改行を含めることは拒否する |
| fingerprint | 正準な文字列を `fingerprint_bytes`（FNV-1a 64 bit）へ渡した `fnv1a64:` の値。版 0.1.0 の値は `fnv1a64:a2c2b188e7685651` で固定する |
| 監査 | `audit_no_strengthening` は、戦略名に feature・eval・book・search・minimax・mcts・rollout を含むこと、合法手の前提を外すこと、既定外の入力を宣言することを違反にする |
| 観測の監査 | `audit_observed_inputs` は、実行時に観測した入力が宣言の外にあれば違反にする。意図しない特徴量への依存を検出する |

テストは `src/tests/control_profile_tests.cpp`（`kadoka_control_profile_tests`）。正準な文字列と fingerprint を固定し、版を変えると fingerprint が変わること、強化した profile と宣言外の入力が監査で拒否されること、区切り文字を含む値が拒否されることを確かめる。

### 未完了（保留）

- League の baseline 登録（完了）: 6 盤面・seed 9301 で `registry-add`（role `standard`、checkpoint `random-control-0.1.0`、manifest `official/packages/random/manifest.json`）を行い、participant `kadoka.random@0.1.0:b6:s9301:h7d30aacfffa87f59` を得た。
  - 同じ registry に比較相手（`official/packages/obake_kadoka/manifest.json`）を登録し、`registry-run round_robin 6 2 9301` で自己対局 4 局を行った。`registry-check` は両方を利用可能と判定した。
  - registry と対局記録は一時ディレクトリに残し、リポジトリへはコミットしない（データは置かない）。
  - 手順: `kadoka_ai_league registry-add <registry.jsonl> standard 6 9301 - random-control-0.1.0 official/packages/random/manifest.json`。

## 処理系に依らない乱数（#502）

- 合法手の選択（`RandomAI`、`src/ai.cpp`）は、上の表のとおり `std::mt19937_64` の出力の剰余で決める。
- League の対局順（`src/league_scheduler.cpp` の `repeat_shuffled_pairs`）は、`std::mt19937_64` の出力による Fisher-Yates で並べ替える。`std::shuffle` は処理系で結果が違う。
- obake 系（`official/src/obake_maru.cpp`・`official/src/obake_kadoka.cpp`）の重み付き選択は `std::uniform_real_distribution` を使わず、`rng() >> 11` を 2^-53 倍して [0, 1) の値を作り、重みの合計を掛ける。53bit の変換は処理系に依らない。
- この変更の後も、Linux のローカル ctest（218 件）は全件通過し、既存の fixture（`regression_10x10` の obake、`src/tests/fixtures/slime/strength-band-artifact-001.json`）は再生成していない。
- Windows の差分が obake の乱数だったかは、Windows の CI で `kadoka_slime_band_matches_fixture` が通るかで確かめる。通らなければ原因は別にある。
- 失敗時は `tools/compare_text_files.py` が fixture との差分を標準エラーに出す（Windows の CI で何が違うかを読むため）。

## Windows の参加者 ID の差分（#502）

- Windows の slime 帯の fixture の差分は、obake の乱数ではなく、参加者 ID の `:h` 部分（package の内容の fingerprint）だった。CI の差分では、kadoka.random を含む全参加者の `h` が変わり、勝敗・局数は同じだった。
- 原因は、Windows の checkout で AI package の manifest（JSON）が CRLF になり、バイト列の FNV が変わること。`.gitattributes` で `official/packages/**/*.json` を LF に固定した。Linux の checkout は LF のままなので、Linux の ID は変わらない。
- 外部 AI の応答上限のテストは、ヘルパーの標準出力を `_O_BINARY` にして、LF が CRLF にならないようにした（上限ちょうどの応答が超過扱いになっていた）。
