# Capability Descriptor

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`CapabilityDescriptor` は、AI が対応する盤面の大きさ・勝敗規則・役割を宣言する。`check_compatibility` は、対局の要求（`MatchRequest`）と宣言を照らし、拒否の理由を構造化した値で返す。`check_mode_selection` は、その上に AI の id による製品上の許可一覧（ModePolicy）を重ねる。対局の開始前の判定は `require_ai_admission` が行い、Headless の CLI（`kadoka_othello_headless`）が使う。実装は `src/kadoka_othello/capability.hpp`・`src/capability.cpp`・`src/kadoka_othello/package.hpp`・`src/package.cpp` にある。Issue #456 の共有の型と判定、#310 の許可一覧の判定、#311 の開始前の判定である。

## 型

| 型 | 内容 |
| --- | --- |
| `AIRole` | `Player`・`Benchmark`・`Teacher`・`Relabeler`・`TrainerSupport` |
| `CapabilityDescriptor` | 対応する盤面の一辺、プレイヤーが選べる一辺、対応する規則、使ってよい役割、宣言の版（現在は 1） |
| `MatchRequest` | 盤面の一辺・規則・役割 |
| `CapabilityError` | 拒否の理由（`None` 以外は拒否）。許可一覧による拒否は `mode_policy_denied` |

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

## ModePolicy の判定（#310）

`check_mode_selection(ai_id, capability, request)` は、次の順に判定する。

1. `check_compatibility` で技術上の対応を確かめる。拒否なら、その理由（例: `unsupported_board_size`・`not_player_selectable`）をそのまま返す。
2. 役割が `Player` で盤面が 10x10 の時、AI の id が許可一覧に入っているかを確かめる。入っていなければ `mode_policy_denied` で拒否する。

宣言の `player_selectable_board_sizes` が 10 を含んでいても、id が一覧に無ければ拒否する。package 自身の自己申告だけでは 10x10 のプレイヤーに公開しない。`check_compatibility` は id を見ないため、id を使う判定は `check_mode_selection` だけで行う。

## 開始前の判定（#311）

通常の対局（`Player`）は、AI の読み込み・モデルの読み込み・プロセスの起動より前に判定する。

```text
引数の解析（盤面の一辺・役割）
 -> manifest の読み込み（宣言だけ。実体は作らない）
 -> 黒と白の両方を check_ai_admission で判定（片方でも拒否なら終了）
 -> 出力ファイルを開く
 -> load_ai_package と対局の実体の作成
 -> 対局
```

- 拒否の理由は固定の形で出す。CLI は `reject=<理由> side=<black|white> ai=<id> board_size=<n> role=<役割>` を標準エラーへ 1 行で書き、終了コード 2 で終える。`require_ai_admission` は同じ内容を `invalid_argument` で投げる。
- 理由の名前は `capability_error_name` の値である。UI・CLI は文言を作ってよいが、分岐は理由の名前で行う。
- manifest を省いた時の組み込みのランダム AI（`kadoka.random`）も、同じ判定を通す。
- CLI の第 9 引数で役割を指定する（`player`・`benchmark`・`teacher`・`relabeler`・`trainer_support`）。省略時は `player`。内部用途（ベンチマーク・教師データ作成）は役割を明示する。
- Benchmark・Teacher などの内部用途は、許可一覧を受けない。リーグの判定（`run_league_schedule`）は、従来どおり `Benchmark` で行う。
- この C++ リポジトリに選択用の UI は無い。UI の一覧や選択を追加する時も、この `require_ai_admission`（または `check_ai_admission`）と同じ判定を通す。UI が独自の判定を持ってはならない。

## 10x10 の許可一覧（#153）

- `kadoka.simple_learning` の package は、manifest の `board_sizes` に 10 以外があれば model を読む前に `simple_learning.unsupported_board` で拒否する（#316。`src/package_loader.cpp`）。model 側の盤面サイズの検査は `doc/simple-learning.md` の「識別子と名前空間」を参照。

10x10 は Standard の `board_size=10` 対応として扱い、プレイヤーが選べる AI を許可一覧で限定する。判定は上の `check_compatibility` と同じ規則で行い、許可一覧は宣言の作り方（読み込み時）に効かせる。

- 許可一覧（`src/capability.cpp` の内部）は AI の id で持つ。現在は `kadoka.obake_kadoka`・`kadoka.obake_maru`・`kadoka.simple_learning`（#315）。Evaluate Learning は package 化された時点で追加する。
- v1 の移行（`migrate_v1_capability`）は、許可一覧に無い AI の選択可能盤面から 10 を外す。対応盤面（`supported_board_sizes`）からは外さないため、Benchmark・Teacher などの内部用途では 10x10 を使える。
- v2 の宣言で、許可一覧に無い AI が 10 を選択可能にすると、読み込みで `invalid_argument` にして拒否する（安全側の既定値）。
- プレイヤーの 10x10 は標準規則だけ。ミゼールの 10x10 プレイヤーは `not_player_selectable_variant` で拒否する。
- `check_compatibility` は AI の id を見ない。id による制限は、宣言の作り方で一度だけ適用する。

| AI | 10x10 のプレイヤー | 10x10 の内部用途 |
| --- | --- | --- |
| `kadoka.obake_kadoka`・`kadoka.obake_maru` | 許可（標準規則） | 許可 |
| `kadoka.simple_learning`（#315） | 許可（標準規則） | 許可 |
| `kadoka.random`（許可一覧に無い） | 拒否（`not_player_selectable`） | 宣言の対応盤面に従う |

6x6・8x8 のプレイヤーは、許可一覧の影響を受けない（宣言の選択可能盤面に従う）。

## テスト

`src/tests/capability_tests.cpp`（CTest 名 `kadoka_capability_tests`）で、対応する組み合わせの通過、各拒否理由、未知の宣言の版の拒否、役割の判定、10x10 のプレイヤーの規則と許可一覧、id による `mode_policy_denied`、役割の名前を確認する。`src/tests/package_manifest_tests.cpp` で、v1 の移行、v2 の許可一覧の拒否、開始前の判定（10x10 のプレイヤーの拒否と内部用途・6x6・8x8 の通過）を確認する。CLI は CTest の `kadoka_obake_10x10_player_smoke`（許可一覧の AI 同士は通る）・`kadoka_random_10x10_player_reject_smoke`（random は `reject=not_player_selectable` で拒否される）で確認する。

## マニフェスト・リーグへの接続（#456）

- マニフェスト v2（#445）の `capability` は、`AIPackageManifest::capability` として読み込まれる。v1 は `migrate_v1_capability` で標準規則・全役割の宣言へ移行する。
- リーグ（`src/league.cpp`）は、参加者の読み込み時と `run_league_schedule` の開始時に `check_compatibility` を呼ぶ。役割は評価用の `Benchmark`、規則は `Standard` とする。
- 拒否は対局の前に起こり、理由の名前（例: `unsupported_role`）を含む `invalid_argument` を投げる。一手も打たれない。
- 判定の対象はリーグの盤面の一辺・規則・役割だけで、実行資源は含めない。

## 未対応（#456・#153 の残り）

- Evaluate Learning と Simple Learning の package を許可一覧へ追加する（#155・#310 の後続）。
- 規則の判定は盤面ごとではなく AI 全体の `supported_variants` で行う。10x10 の別規則を盤面ごとに宣言する形は、必要になった時に決める。
