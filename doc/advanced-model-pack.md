# Advanced Model Pack（資源・配布・選択の基盤）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 同梱の Standard AI と、外部から導入する重い Advanced model を、同じ宣言・検証・選択の仕組みで扱えるようにする（親 #173）。Advanced は強さの保証ではなく、資源を多く使う別の区分であることを、宣言と表示で分けて示す。
- 状態: 2026-12-05 時点で、#334（manifest の resource/capability schema）・#335（registry・catalog）・#336（導入・削除）・#337（checksum・版・署名 hook）を実装し、ctest で検査した。残りの項目は各節の「未完了」に書く。
- 最終確認日: 2026-12-05
- 関連文書: [Capability Descriptor](capability.md)（#456）、[Artifact Envelope](artifact-envelope.md)（#457 の `ModelPack` 種類）、[AI Package仕様](ai-package.md)（#445）。
- 範囲: model pack の宣言（schema v1）、正規の JSON 化と fingerprint、Standard/Advanced の区分、対応（盤面・規則・役割）の互換判定、導入済みと利用可能の一覧。
- 対象外: 実モデルの学習と配布、GPU・VRAM の実測、実際の release upload、署名方式の実装（#337 は hook のみ）、ネットワーク取得の実装（#336 は取得 hook のみ）。

## 目的と位置づけ

Advanced model は重みファイルが大きく、導入・資源・選択の条件が Standard AI と違う。そのため、宣言（`ModelPackManifest`）に区分と資源の要求を持たせ、対応の判定は既存の `check_compatibility`（[Capability Descriptor](capability.md)）に任せる。資源の要求は対応（盤面・規則・役割）に混ぜない。

## 宣言の schema（#334）

`kadoka.model_pack` の schema v1 を使います。実装は `src/kadoka_othello/model_pack_manifest.hpp` と `src/model_pack_manifest.cpp` にあります。

| キー | 必須 | 内容 |
| --- | --- | --- |
| `schema_id` / `schema_version` | はい | 識別名と版。版が 1 以外、識別名が違う宣言は拒否する |
| `id` / `version` | はい | pack の id（小文字・数字・`.` `_` `-`）と版 |
| `model_class` | はい | `standard` または `advanced` |
| `model_type` | はい | モデルの種類 |
| `capability` | はい | 対応盤面・選択可能盤面・規則・役割・宣言の版 |
| `resources` | いいえ | `ram_mb`・`vram_mb`・`gpu`・`threads`・`expected_move_ms`。省略は「未宣言」 |
| `artifacts` | はい | 成果物の `path`・`size_bytes`・`sha256`。Standard は空、Advanced は 1 件以上 |
| `license` / `training_version` | はい | ライセンスと学習の版 |
| `strength_estimate` | いいえ | 強さの目安の説明。資源の区分とは別の項目 |

規則:

- 未知のキーと未知の版は読み込みで拒否する（厳密な JSON として読む）。
- 盤面の一辺は偶数で 4 以上。選択可能な盤面は対応の部分集合。
- 成果物のパスは pack フォルダの内側の相対パスだけを許す（絶対パス・`..`・`\`・ドライブ名を拒否）。
- `sha256` は `sha256:` と 64 桁の小文字 16 進数の形式。
- `serialize_model_pack_manifest` の出力を読み直すと同じ宣言になる（round-trip）。

## 登録と一覧（#335）

実装は `src/kadoka_othello/model_pack_catalog.hpp` と `src/model_pack_catalog.cpp` にあります。

- `ModelPackCatalog::add` は登録時に宣言を検証し、正規の文字列から `fnv1a64:` の fingerprint を作る。
- 同じ id と版で fingerprint が同じ宣言は `DuplicateIgnored`（導入済みの印だけ合わせる）。fingerprint が違えば `VersionConflict` で拒否し、先の宣言を残す。
- `list` は区分・導入済み・対応の条件で絞り込み、id と版の順に返す。
- 利用できない理由は構造化して返す。未導入は `not_installed`、互換しない時は `CapabilityError` の名前（例: `not_player_selectable`）を入れる。

## 検証（#337）

実装は `src/kadoka_othello/sha256.hpp`・`src/sha256.cpp`（SHA-256。分割入力に対応）と `src/kadoka_othello/model_pack_verify.hpp`・`src/model_pack_verify.cpp` にあります。

- `verify_model_pack` は、期待する版（`expected_version`）、各成果物の存在と通常ファイルであること、バイト数、sha256 の順に確かめ、最初の失敗で止める。
- 失敗の理由は `PackVerifyError` で返す（`missing_artifact`・`size_mismatch`・`checksum_mismatch`・`version_mismatch`・`signature_rejected`・`read_failed`）。利用者向けの文（`message`）と、失敗した成果物の相対パス（`path`）を付ける。
- 署名・attestation は `SignatureVerifier` の hook で受ける。引数は宣言と正規の文字列。hook が無ければ署名は確かめない。署名方式そのものは未実装である。
- シンボリックリンクの成果物は拒否する。pack の外のファイルを読ませないためである。

## 導入・削除（#336）

実装は `src/kadoka_othello/model_pack_store.hpp` と `src/model_pack_store.cpp` にあります。

- 保存先は `root/packs/<id>/<version>/`（宣言 `model_pack.json` と成果物）。導入の途中の一時フォルダは `root/staging/` に作る。Standard の同梱物と、保存先の外のファイルには触れない。
- `install` の手順: 宣言を検証する → id と版がフォルダ名として安全か確かめる → 成果物を一時フォルダへコピーする → `verify_model_pack` で確かめる → 最終位置へ rename する。途中で失敗した導入は一時フォルダを消し、最終位置には何も残さない。
- 同じ版の再導入は `already_installed` で拒否する。
- `uninstall` は参照中の版を `in_use` で拒否する。参照の有無は `PackReferenceGuard` の hook で受ける（#338 の lifetime manager と結ぶ予定）。消すのはその版のフォルダだけで、同じ id の別の版は残る。
- `recover_interrupted` は起動時に中断された導入の一時フォルダを消す。
- 取得は `download_pack_asset`。取得 hook（`PackDownloader`）が `destination.part` へ書き、サイズと sha256 を確かめてから `destination` へ改名する。失敗すれば `.part` を消し、`destination` は現れない。

## テスト

- `src/tests/model_pack_catalog_tests.cpp`（ctest 名 `kadoka_model_pack_catalog_tests`）。round-trip、未知の版・キー、区分と成果物の規則、値の制約、パスと sha256 の形式、一覧の絞り込み、重複と衝突、fingerprint の内容依存を確かめる。
- `src/tests/model_pack_store_tests.cpp`（ctest 名 `kadoka_model_pack_store_tests`）。SHA-256 の既知のベクタと分割入力、検証の各失敗、取得の検証後の配置、導入・再導入・欠落と改変時の後始末、中断からの回復、参照中の削除拒否、Standard の同梱物の不変を確かめる。

## 未完了（保留）

- #338 lazy load、#339 資源検出、#340 benchmark、#341 UI 表示、#342 CI/release は後続で扱う。
- 実際のネットワーク取得、実際の release からの導入、署名方式の決定と実装は保留（実データと配布先が必要）。

## 判断記録

- 資源の要求は `ModelResourceRequirements` に置き、`CapabilityDescriptor` と混ぜない。`check_compatibility` の判定を変えないため（[Capability Descriptor](capability.md) の補足に従う）。
- 省略された資源は「要求なし」ではなく「未宣言」として扱う。資源の検査で未宣言の項目を勝手に 0 とみなさないためである。
- checksum は SHA-256 とする。既存の fingerprint（fnv1a64）は同一性の識別に使い、改変の検出は暗号学的ハッシュで行う（fnv1a64 は改変の検出に使わない）。
