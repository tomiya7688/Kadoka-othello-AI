# Advanced Model 配布方式（重量級モデルの保存・取得・検証）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 重量級の Advanced model の重み（成果物）を、標準ソースパッケージ（Git の追跡ファイル）の外に置き、利用者が選んだ時だけ取得して検証する配布方式を決める（親 #173）。
- 決定: 重みは **GitHub Release asset（pack 単位の `tar.gz` と `SHA256SUMS`）** で配る。Git には重みを入れない。Git LFS は採用しない。取得は明示操作の時だけ行い、標準インストールには含めない。
- 既存の仕組み（宣言 `model_pack.json`、成果物ごとの `sha256`、`verify_model_pack`、`download_pack_asset`、`model_pack_release.py`、`check-source`）に接続する。新しい配布の型は増やさない。
- 状態: 方式は決定した。Release への upload、配布 index、署名方式、サイズ上限の自動検査は未実装（[未解決事項](#未解決事項)）。
- 最終確認日: 2026-12-20
- 関連文書: [Advanced Model Pack](advanced-model-pack.md)（親。宣言・導入・検証の実装）、[AI Package仕様](ai-package.md)（標準 package の同梱）。

## 目的

Advanced model は、学習済みの重みや大きな局面 DB が数百 MB 以上になりうる。これを標準ソースに入れると、次の問題が起きる。

- clone と CI の容量・時間が増える。
- 重みの版を上げるたびに Git の履歴が肥大する。
- 標準配布（同梱）の重さが、使わない利用者にも乗る。

この文書は、その重みをどこに置き、どう取得し、どう確かめるかを決める。

## 範囲と対象外

範囲:

- 重み（推論に必要な成果物）の保存場所、サイズの目安、checksum、取得の方式。
- 標準ソースに重みを入れないための方針と既存の検査。
- 標準 package（同梱）と Advanced pack（導入）の関係。

対象外:

- モデルの学習と、学習データの配布（学習データは配らない。推論に必要な成果物だけを配る）。
- 署名方式の決定と実装（hook のみ。[Advanced Model Pack](advanced-model-pack.md) の #337）。
- 実際の Release への upload と、CI での自動公開（後続）。

## 配布の全体像

```text
学習・評価（リポジトリの外）
   ↓ 承認された成果物（weights/...）
tools/model_pack_release.py pack
   ↓ model_pack.json（sha256・size_bytes を実体から計算）
   ↓ <id>-<version>.tar.gz
   ↓ SHA256SUMS
GitHub Release（pack 単位の asset）
   ↓ 利用者が明示的に選ぶ（標準インストールには含まれない）
download_pack_asset（.part へ取得）
   ↓ サイズと sha256 を確かめる
packs/<id>/<version>/ へ導入（install）
   ↓ verify_model_pack（読み込み前にも再検証）
読み込み（ModelLifetimeManager・遅延ロード）
```

## 設計

### 1. 置き場所: Release asset（pack 単位）

- 重みは pack 単位で、1 つの `<id>-<version>.tar.gz` に固める。`model_pack_release.py pack` が出力する形式をそのまま使う。
- Release には、アーカイブと `SHA256SUMS` を付ける。宣言 `model_pack.json` は pack の中にも外にも同じ内容を置く（取得前に宣言を読めるよう、外側にも置く）。

### 2. Git に入れないもの・入れるもの

| 区分 | 扱い | 根拠 |
| --- | --- | --- |
| 重み（`.bin` `.onnx` `.pt` `.safetensors` など） | Git に入れない。Release asset で配る | `check-source` が拡張子と 1 MiB 超を検出して失敗させる |
| 学習データ・局面 DB・ログ | Git に入れない。配布もしない | 推論に不要。配布すると標準外の容量と権利の確認が増える |
| 宣言（`model_pack.json` の雛形）・生成スクリプト・小さいテスト用の合成 fixture | Git に入れてよい | 1 MiB 以下で、重みではない |
| 実測の benchmark 結果（JSON） | 小さい要約だけ Git に入れてよい。生データは入れない | 比較の根拠を残すため。生データは容量が大きい |

`check-source` の判定（重みらしい拡張子・1 MiB 超）は、標準ソースの追跡ファイルに対して行う。LFS ポインタのような抜け道を作らないため、Git LFS は採用しない。

### 3. サイズの目安

- 1 pack（tar.gz 1 個）の目安は **1 GiB 以下**とする。GitHub Release の 1 asset の上限（2 GiB）に余裕を持たせるための値である。
- 1 GiB を超える成果物は、同じ id の別 pack に分けるか、別の id の pack として出す。
- 展開後のサイズは宣言の `artifacts[].size_bytes` の合計で表す。メモリ使用量は `resources.ram_mb` で別に宣言し、サイズと混ぜない。
- 宣言の `size_bytes` は 64 bit で扱う（テスト `test_large_advanced_artifact_size_is_preserved` が 3 GiB の値を読み書きで保つことを確かめる）。
- 上限は設計の目安であり、現時点では自動検査しない（[未解決事項](#未解決事項)）。

### 4. checksum と検証

- 成果物ごとに `sha256` を宣言に持つ（必須。Advanced は 1 件以上の成果物が必要）。
- `SHA256SUMS` は pack の `tar.gz` 全体の sha256 を持つ（取得の完全性）。宣言の `sha256` は成果物ごとの値を持つ（導入後の完全性）。両方を確かめる。
- 取得時は `download_pack_asset` が `destination.part` へ書き、サイズと sha256 を確かめてから `destination` へ改名する。失敗したら `.part` を消し、`destination` は現れない。
- 導入時に `verify_model_pack` を通す。読み込み前の再検証は、読み込みの経路に組み込む方針である。ただし実モデルの読み込み本体は未実装のため、現時点では接続していない（[未解決事項](#未解決事項)）。再検証で改変を見つけた場合は `checksum_mismatch` で読み込みを拒否する。
- `fingerprint`（`fnv1a64`）は同一性の識別にだけ使い、改変の検出には使わない。

### 5. 取得の方式

- 取得は利用者の明示操作の時だけ行う。起動時や標準インストールでは取得しない。
- 取得元の URL は **宣言（`model_pack.json`）に入れない**。理由は、取得元（ミラー・Release の移動）を変えても fingerprint と宣言の同一性が変わらないようにするためである。取得元は配布 index（後続で決める）に置く。
- 取得の途中で止まっても、導入先には中途半端なファイルが残らない（`.part` と `staging/` の後始末。`recover_interrupted` が起動時に片付ける）。

### 6. 標準 package との関係

- Standard（同梱）は従来どおり標準ソースに置く。Standard の宣言は成果物を持たない（`artifacts` は空）。
- Advanced は導入先 `packs/<id>/<version>/` に置き、同梱物（Standard の成果物）には触れない（テスト `model_pack_store_tests` が確かめる）。
- 区分は宣言の `model_class` で判定する。コードに Standard / Advanced を直接書かない。

### 7. CI と Release

- `model_pack_release.py pack` は、同じ入力から同じバイト列を作る（再現性）。`selftest` が再現性と sha256 の一致を確かめ、ctest（CI で実行される）から走る。
- ソースツリー（`src`・`tools`・`doc`）への出力は拒否する。重みがソースに紛れ込まないためである。
- Release への upload は、この文書の範囲外（後続の Issue）。

## 判断記録

| 判断 | 採用 | 却下した案と理由 |
| --- | --- | --- |
| 重みの置き場所 | GitHub Release asset | 直接 Git: 標準ソースの容量と履歴が増える。Git LFS: 容量・帯域の枠に依存し、LFS ポインタが `check-source` の検査を抜けやすい。外部 registry: 新しい運用アカウントと認証情報が増える（秘密の扱いが増えるため今は採らない） |
| 配布の単位 | pack（id と版の 1 組）ごとの 1 アーカイブ | 成果物ごとに配る: 導入と検証の単位が増え、宣言と asset の対応が崩れやすい |
| 取得 URL の置き場所 | 配布 index（宣言の外） | 宣言に入れる: 取得元の変更で fingerprint と同一性が変わる |
| 改変検出 | sha256（取得時と読み込み前） | fnv1a64: 改変の検出には弱い。同一性の識別だけに使う |
| サイズの目安 | 1 pack 1 GiB 以下（自動検査は後続） | 上限なし: Release asset の上限に当たった時に作り直しになる |
| 取得のタイミング | 利用者の明示操作の時だけ | 起動時に全部取得: 標準インストールが重くなる（Advanced の目的に反する） |

## 既存 AI Issue との責務境界

| 領域 | 担当 | この文書の範囲 |
| --- | --- | --- |
| 探索・評価の統合（#152 Kadoka Best） | 各 AI の Issue | 対象外 |
| Monte Carlo 基盤（#139・#74・#75） | 各 AI の Issue | 対象外。高予算 profile は #347 の候補として扱う |
| 学習（#79・#101・#128・#158） | 各 AI の Issue | 対象外。学習済みの成果物を配る方式だけを決める |
| 重みの配布・取得・検証 | Advanced Model 基盤（本文書と [Advanced Model Pack](advanced-model-pack.md)） | 対象 |

## 未解決事項

- 配布 index の形式と置き場所（取得元 URL と pack の対応）。
- 署名方式の決定と実装（`SignatureVerifier` の hook のみ実装済み）。
- サイズ上限（1 GiB）の自動検査。`model_pack_release.py pack` で警告または失敗にするかを決める。
- Release への upload と、CI での自動公開（#342 の後続）。
- 実機での取得の計測（取得時間・失敗時の再試行の扱い）。

## 検証

- 宣言の大きい成果物サイズ（3 GiB）が読み書きで保たれることを、`src/tests/model_pack_catalog_tests.cpp`（ctest 名 `kadoka_model_pack_catalog_tests`）で確かめる。
- 標準ソースに重みが無いことは、既存の ctest `model_pack_standard_source_has_no_weights` が確かめる。
- 取得・検証・導入の経路は、既存の ctest `kadoka_model_pack_store_tests` が確かめる。
