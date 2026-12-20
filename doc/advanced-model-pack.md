# Advanced Model Pack（資源・配布・選択の基盤）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 同梱の Standard AI と、外部から導入する重い Advanced model を、同じ宣言・検証・選択の仕組みで扱えるようにする（親 #173）。Advanced は強さの保証ではなく、資源を多く使う別の区分であることを、宣言と表示で分けて示す。
- 状態: 2026-12-05 時点で、#334（manifest の resource/capability schema）・#335（registry・catalog）・#336（導入・削除）・#337（checksum・版・署名 hook）・#338（lazy load・lifetime）・#339（資源検出・選択ガード）・#340（benchmark artifact）・#341（UI 表示）・#342（release の生成と検査）を実装し、ctest で検査した。実モデルと実機が要る部分は保留（各節の「未完了」）。
- 最終確認日: 2026-12-05
- 関連文書: [Advanced Model 配布方式](advanced-model-distribution.md)（重みの置き場所・取得・checksum の設計）、[Capability Descriptor](capability.md)（#456）、[Artifact Envelope](artifact-envelope.md)（#457 の `ModelPack` 種類）、[AI Package仕様](ai-package.md)（#445）。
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

## 読み込みと解放（#338）

実装は `src/kadoka_othello/model_pack_runtime.hpp` と `src/model_pack_runtime.cpp` にあります（`ModelLifetimeManager`）。

- 起動時は `register_model` で登録するだけで、読み込まない。Advanced を全部読むことはしない。
- `select` は選んだモデルを読み込み、成功したら選択を切り替える。前のモデルは使用中でなければ解放する。同じモデルを選び直しても読み直さない。
- 読み込みに失敗したら、読み込み済みの前の選択を維持する（`ok=false`、`selected` は前のモデル）。前の選択が無ければ、代わりのモデル（`fallback_key`、Standard を想定）を読み、`fallback_used` を立てる。要求が通らなかったことは `ok=false` で示す。
- `acquire` と `release` で使用中の数を数える。使用中のモデルは選択から外れても解放されず、使用が終わると解放される。
- 読み込みの時間と成否は `metrics()` に残す（`load_ms` は steady_clock で計測）。
- 単一スレッドで使う前提。

## 資源の検出と選択ガード（#339）

- `detect_hardware_profile` は CPU のスレッド数を標準ライブラリから取る。メモリと VRAM・GPU の有無は `ResourceProbe` の hook から受ける。hook が無ければ、メモリ・VRAM は不明、GPU は無しとする（安全側）。
- `decide_selection` は、宣言された資源（`ModelResourceRequirements`）と環境を照らし、`SelectionDecision` を返す。
  - GPU 必須（`gpu_required`）で GPU が無ければ、方針によらず止める（`gpu_required_without_gpu`）。
  - GPU 推奨で GPU が無ければ警告にする。
  - メモリ・VRAM・スレッドが不足すれば、方針 `Reject` は止め、`WarnOnly` は警告にする。
  - 利用可能量が不明なら止めず、不明である警告を出す。
  - VRAM は GPU を使う時だけ確かめる。未宣言の資源は確かめない（0 とはみなさない）。
- 止める理由と警告は別の項目で返す。

## 性能の記録（#340）

実装は `src/kadoka_othello/model_pack_benchmark.hpp` と `src/model_pack_benchmark.cpp` にあります。

- 計測の成果物（`kadoka.model_pack_benchmark` v1、機械可読な JSON）は、機械情報（CPU・スレッド数・メモリ・GPU・VRAM・OS）と、モデルごとの計測の一覧を持つ。
- 計測の項目: 成果物サイズ、読み込み時間、ピークのメモリと VRAM、1 手の時間、ノード数と playout 数の毎秒、rating（リンク用）。
- 状態は `cold`（読み込み直後の 1 回目）と `warm`（読み込み済みで繰り返した時）で分ける。比較は状態が同じ記録どうしだけ行う。
- 未計測の項目は `null` と書く。0 と混同させない。
- `compare_benchmarks` は、前回と今回を同じ id と状態で比べ、許容（例: 20%）を超えた悪化だけを返す。時間とメモリは増えたら悪化、ノード数は減ったら悪化。
- `is_same_benchmark_hardware` は、機械構成が同じかを判定する。不明な項目は同じとみなさない。機械が違う計測は比べない。

## 表示（#341）

実装は `src/kadoka_othello/model_pack_view.hpp` と `src/model_pack_view.cpp` にあります（`build_model_pack_view`）。

- 区分（標準・Advanced）と強さの目安（`strength_estimate`、無ければ「未評価」）は別の項目にする。Advanced の表示には、資源の区分であり強さの保証ではない旨（`kAdvancedNotice`）を付ける。
- 資源（メモリ・VRAM・GPU の扱い・CPU スレッド・想定時間）は、宣言された項目だけを書く。未宣言は「未宣言」と書き、0 と表示しない。
- 未導入の Advanced は「取得が必要」（`download_required`）と示す。選べない理由の文は `UnavailableLabelHook` で作れる。hook が空の文を返せば既定の文を使う。

## Release の生成と検査（#342）

実装は `tools/model_pack_release.py`（標準ライブラリのみ）にあります。

- `pack`: metadata（区分・対応・資源・成果物の相対パス・ライセンス）と、build の出力先の成果物から、宣言（`model_pack.json`、サイズと sha256 は実体から計算）、アーカイブ（`<id>-<version>.tar.gz`）、`SHA256SUMS` を出力先に作る。
- 再現性: 同じ入力から同じバイト列を作る。アーカイブの entry は名前順、gzip の mtime・tar の mtime・uid・gid を 0 に固定する。タイムスタンプや実行環境は入れない。
- ソースとビルドの分離: 成果物（重み）は build の出力から読み、出力先が `src`・`tools`・`doc` の中なら拒否する。
- `check-source`: 標準ソースパッケージ（git の追跡ファイル）に、重みらしい拡張子（`.bin`・`.onnx`・`.pt` など）や 1 MiB を超えるファイルが無いことを確かめる。違反があれば失敗する。
- `selftest`: 一時フォルダで、生成の再現性、宣言の sha256 と実体の一致、ソースツリーへの出力の拒否、重みの検出を確かめる。
- ctest には `model_pack_release_selftest` と `model_pack_standard_source_has_no_weights` を登録した。CI（ctest を実行する workflow）でも走る。
- install と load の smoke は、C++ の `kadoka_model_pack_store_tests` と `kadoka_model_pack_runtime_tests` が、導入・検証・読み込みの経路を偽の読み込み器で通している。

## Advanced 候補の定義と登録の門（#343〜#347）

実装は `src/kadoka_othello/advanced_candidate.hpp` と `src/advanced_candidate.cpp` にあります。

- 5 件の候補（大型盤面評価 #343、large policy/value #344、large history/path #345、heavy endgame #346、高予算の並列 MC profile #347）の定義を持つ。
- 各定義は資源の目安（全項目を宣言する）、比較対象の Standard 側の説明、未完了の完了条件（`pending_checks`）を持つ。資源の値は未計測の設計値であり、実測値ではない。
- MC profile（#347）はモデルではなく探索の設定である。標準 MC の core を再利用し（`standard_core_id` 必須）、標準の profile と別の識別名を持つ（`validate_high_budget_mc_profile`）。
- `register_advanced_pack` は、Advanced 以外・資源の未宣言・成果物（重み）の欠落・ハッシュ不一致の時は登録せず、全て通った時だけ導入済みとしてカタログに追加する。偽の重みを本物として登録させない門である。
- テストは `src/tests/advanced_candidate_tests.cpp`（ctest 名 `kadoka_advanced_candidate_tests`）。合成 fixture（実モデルではない固定のバイト列）で、門の拒否と通過を確かめる。

## 未完了（候補ごと・保留）

完了条件は `pending_checks` に残し、未実施のものはチェックしない。実データ（自己対戦・League・厳密読みラベル）から学習して重みを作る作業は、次の単位で行う。

## テスト

- `src/tests/model_pack_catalog_tests.cpp`（ctest 名 `kadoka_model_pack_catalog_tests`）。round-trip、未知の版・キー、区分と成果物の規則、値の制約、パスと sha256 の形式、一覧の絞り込み、重複と衝突、fingerprint の内容依存を確かめる。
- `src/tests/model_pack_store_tests.cpp`（ctest 名 `kadoka_model_pack_store_tests`）。SHA-256 の既知のベクタと分割入力、検証の各失敗、取得の検証後の配置、導入・再導入・欠落と改変時の後始末、中断からの回復、参照中の削除拒否、Standard の同梱物の不変を確かめる。
- `src/tests/model_pack_runtime_tests.cpp`（ctest 名 `kadoka_model_pack_runtime_tests`）。起動時に読まないこと、切り替えの繰り返しと解放、使用中の保護、読み込み失敗時の維持と fallback、GPU 必須・資源不足・VRAM・未宣言の判定を確かめる。
- `src/tests/model_pack_benchmark_tests.cpp`（ctest 名 `kadoka_model_pack_benchmark_tests`）。計測の JSON の round-trip と null、不正な識別名・状態・負の値の拒否、機械構成の同一性、cold・warm を混ぜない悪化の検出を確かめる。
- `src/tests/model_pack_view_tests.cpp`（ctest 名 `kadoka_model_pack_view_tests`）。強さと区分の分離、未宣言の表示、取得の表示と理由の hook、標準の表示を確かめる。
- `tools/model_pack_release.py selftest` と `check-source`（ctest 名 `model_pack_release_selftest`・`model_pack_standard_source_has_no_weights`）。

## 未完了（保留）

- 実モデルの学習と実際の重みの生成（実データが必要）。
- 実際のネットワーク取得、release への upload（release upload の hook は後続）、署名方式の決定と実装（hook のみ）。
- 実機の資源検出（メモリ・VRAM・GPU の実値）と、実機での benchmark の計測（cold・warm の実測、ピークメモリの採取）。前回の計測（baseline）の保存先の決定。比較の関数は実装済み。
- 実モデルの読み込み関数（重みを読む本体）。lifetime manager は hook 経由で動く。
- 生成した宣言を C++ の `parse_model_pack_manifest` で読み直す CI の段（現在は Python 側の検証と C++ 側の別の検証が同じ規則を持つ）。

## 判断記録

- 資源の要求は `ModelResourceRequirements` に置き、`CapabilityDescriptor` と混ぜない。`check_compatibility` の判定を変えないため（[Capability Descriptor](capability.md) の補足に従う）。
- 省略された資源は「要求なし」ではなく「未宣言」として扱う。資源の検査で未宣言の項目を勝手に 0 とみなさないためである。
- checksum は SHA-256 とする。既存の fingerprint（fnv1a64）は同一性の識別に使い、改変の検出は暗号学的ハッシュで行う（fnv1a64 は改変の検出に使わない）。
