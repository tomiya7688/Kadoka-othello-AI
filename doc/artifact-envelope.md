# Artifact Envelope

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`ArtifactEnvelope` は、成果物（Dataset・Model・Book・AI package など）の provenance を表す。成果物の同一性は、semantic な項目だけから計算した fingerprint で決める。実装は `src/kadoka_othello/artifact_envelope.hpp` と `src/artifact_envelope.cpp` にある。Issue #457 の第 1 段階（型・fingerprint・親参照の検証・循環の検査）である。

## fingerprint の対象

対象に含むもの: `schema_id`・`schema_version`・`type`・親の参照（種類と fingerprint）・`code_fingerprint`・`config_fingerprint`・`rules_identity`・`board_size`。

対象に含まないもの:

- envelope 自身の `fingerprint`（計算結果を入れる欄のため）
- 親参照の `locator`（場所の情報にすぎない。変えても同一性は変わらない）
- `created_at`・`name`・`version`・`license` などの表示や provenance 用の項目（metadata extension に置く）

## 算法と版

- 算法は FNV-1a 64 bit で、版は `fnv1a64-v1`。canonical な文字列の先頭に版を書く。
- 値は長さを付けて書くため、区切り文字を含む値でも別の envelope と混ざらない。
- 親は種類と fingerprint の順に並べて書くため、親の順序は同一性に影響しない。
- `schema_version` が上がると fingerprint も変わる。schema の移行は、既存の成果物を書き換えず新しい成果物を作る。

FNV は改ざんに対する暗号学的な保証を持たない。参照の取り違えと破損の検出が目的である。

## 検査

- `validate_envelope`: fingerprint が計算値と一致し、`schema_id` が空でなく、親の形式が正しく、自己参照と重複が無いことを確かめる。
- `check_provenance_graph`: 集合内で fingerprint が重複しないこと、各 envelope が妥当なこと、親が必ず集合に存在することを確かめ、親から子への DFS で循環を探す。

循環は、内容から計算した fingerprint の性質上、整合した集合では作れない。循環の検出は、宣言の食い違いを防ぐための防御的な検査である。

## テスト

`src/tests/artifact_envelope_tests.cpp`（CTest 名 `kadoka_artifact_envelope_tests`）で、親の順序と locator が同一性に影響しないこと、内容と schema の版で変わること、不正な envelope の拒否、親の欠落の拒否を確認する。

## 未対応（#457 の残り）

- schema 移行の変換関数（新しい成果物を作る手順）。
- package・dataset・model・decision の各 adapter。
- `RulesetIdentity` の型化（現在は文字列）。
