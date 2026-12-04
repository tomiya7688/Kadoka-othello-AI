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
7. 役割が `Player` で盤面の一辺が 10 の時は、規則が標準であること（10x10 のプレイヤーは標準規則だけ）。

リーグの判定（`Benchmark`）は、手順 6・7 を受けない。

実行資源（CPU・GPU・メモリ）は、ここには含めない。`RuntimeRequirements` として別に表す。

## 10x10 の許可一覧（#153）

10x10 は Standard の `board_size=10` 対応として扱い、プレイヤーが選べる AI を許可一覧で限定する。判定は上の `check_compatibility` と同じ規則で行い、許可一覧は宣言の作り方（読み込み時）に効かせる。

- 許可一覧（`src/capability.cpp` の内部）は AI の id で持つ。現在は `kadoka.obake_kadoka` と `kadoka.obake_maru`。Evaluate Learning と Simple Learning は package 化された時点で追加する。
- v1 の移行（`migrate_v1_capability`）は、許可一覧に無い AI の選択可能盤面から 10 を外す。対応盤面（`supported_board_sizes`）からは外さないため、Benchmark・Teacher などの内部用途では 10x10 を使える。
- v2 の宣言で、許可一覧に無い AI が 10 を選択可能にすると、読み込みで `invalid_argument` にして拒否する（安全側の既定値）。
- プレイヤーの 10x10 は標準規則だけ。ミゼールの 10x10 プレイヤーは `not_player_selectable_variant` で拒否する。
- `check_compatibility` は AI の id を見ない。id による制限は、宣言の作り方で一度だけ適用する。

| AI | 10x10 のプレイヤー | 10x10 の内部用途 |
| --- | --- | --- |
| `kadoka.obake_kadoka`・`kadoka.obake_maru` | 許可（標準規則） | 許可 |
| `kadoka.random`（許可一覧に無い） | 拒否（`not_player_selectable`） | 宣言の対応盤面に従う |

## テスト

`src/tests/capability_tests.cpp`（CTest 名 `kadoka_capability_tests`）で、対応する組み合わせの通過、各拒否理由、未知の宣言の版の拒否、役割の判定、10x10 のプレイヤーの規則と許可一覧を確認する。`src/tests/package_manifest_tests.cpp` で、v1 の移行と v2 の許可一覧の拒否を確認する。

## マニフェスト・リーグへの接続（#456）

- マニフェスト v2（#445）の `capability` は、`AIPackageManifest::capability` として読み込まれる。v1 は `migrate_v1_capability` で標準規則・全役割の宣言へ移行する。
- リーグ（`src/league.cpp`）は、参加者の読み込み時と `run_league_schedule` の開始時に `check_compatibility` を呼ぶ。役割は評価用の `Benchmark`、規則は `Standard` とする。
- 拒否は対局の前に起こり、理由の名前（例: `unsupported_role`）を含む `invalid_argument` を投げる。一手も打たれない。
- 判定の対象はリーグの盤面の一辺・規則・役割だけで、実行資源は含めない。

## 未対応（#456・#153 の残り）

- Evaluate Learning と Simple Learning の package を許可一覧へ追加する（#155・#310 の後続）。
- 選択経路（UI・CLI）での `Player` の判定は、まだ接続していない（#311）。現在の判定経路はリーグの `Benchmark` だけである。
- 規則の判定は盤面ごとではなく AI 全体の `supported_variants` で行う。10x10 の別規則を盤面ごとに宣言する形は、必要になった時に決める。
