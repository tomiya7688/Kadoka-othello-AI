# Capability Descriptor

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`CapabilityDescriptor` は、AI が対応する盤面の大きさ・勝敗規則・役割を宣言する。`check_compatibility` は、対局の要求（`MatchRequest`）と宣言を照らし、拒否の理由を構造化した値で返す。実装は `src/kadoka_othello/capability.hpp` と `src/capability.cpp` にある。Issue #456 の共有の型と判定の部分である。

## 型

| 型 | 内容 |
| --- | --- |
| `AIRole` | `Player`・`Benchmark`・`Teacher`・`Relabeler`・`TrainerSupport` |
| `CapabilityDescriptor` | 対応する盤面の一辺、プレイヤーが選べる一辺、対応する規則、使ってよい役割、宣言の版（現在は 1） |
| `MatchRequest` | 盤面の一辺・規則・役割 |
| `CapabilityError` | 拒否の理由（`None` 以外は拒否） |

## 判定の順序

1. 宣言の版が 1 であること。
2. 盤面の一辺が偶数で 4 以上であること（リーグの制約と同じ）。
3. 盤面の一辺が対応の一覧に入っていること。
4. 規則が対応の一覧に入っていること。
5. 役割が許されていること。
6. 役割が `Player` の時は、盤面の一辺がプレイヤーの選択可能な一覧に入っていること。

リーグの判定（`Benchmark`）は、手順 6 を受けない。

実行資源（CPU・GPU・メモリ）は、ここには含めない。`RuntimeRequirements` として別に表す。

## テスト

`src/tests/capability_tests.cpp`（CTest 名 `kadoka_capability_tests`）で、対応する組み合わせの通過、各拒否理由、未知の宣言の版の拒否、役割の判定を確認する。

## マニフェスト・リーグへの接続（#456）

- マニフェスト v2（#445）の `capability` は、`AIPackageManifest::capability` として読み込まれる。v1 は `migrate_v1_capability` で標準規則・全役割の宣言へ移行する。
- リーグ（`src/league.cpp`）は、参加者の読み込み時と `run_league_schedule` の開始時に `check_compatibility` を呼ぶ。役割は評価用の `Benchmark`、規則は `Standard` とする。
- 拒否は対局の前に起こり、理由の名前（例: `unsupported_role`）を含む `invalid_argument` を投げる。一手も打たれない。
- 判定の対象はリーグの盤面の一辺・規則・役割だけで、実行資源は含めない。

## 未対応（#456 の残り）

- #153 の 10x10 の許可一覧との対応（#153 の完了後に接続する）。
