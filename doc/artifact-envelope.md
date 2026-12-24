# Artifact Envelope

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

`ArtifactEnvelope` は、成果物（Dataset・Model・Book・AI package など）の provenance を表す。成果物の同一性は、semantic な項目だけから計算した fingerprint で決める。実装は `src/kadoka_othello/artifact_envelope.hpp` と `src/artifact_envelope.cpp` にある。`ArtifactRef` は共有の型で、この文書の `ArtifactRef`（種類・fingerprint・省略可能な locator）を、AI package の宣言・モデル記録の同一性などが使う。型の衝突を避けるため、別名の型は作らない（#457）。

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

## schema 移行

`migrate_envelope` は、移行元の envelope を変えずに、新しい版の envelope を作る。

- 移行元を唯一の親（種類と fingerprint）に持つ。移行元の親は引き継がない（連鎖をたどれば移行元の由来が分かる）。
- `schema_version` を新しい値にし、fingerprint を計算し直す。新しい版が移行元以下なら拒否する。
- 新しい `schema_id` を指定しなければ移行元の値を使う。
- 移行元が不正なら作らない。

旧い版の成果物は、読み込み用に残す。新旧は `check_provenance_graph` で一緒に検査できる。

## 系譜の問い合わせ（#399）

- `provenance_lineage`: 成果物の全ての祖先を、親が先に来る順序で返します。同じ祖先が複数の経路にあっても1回だけ返します。根は含みません。集合は先に `check_provenance_graph` で検査するため、欠けた親・循環・根の欠落は拒否します。
- `provenance_lineage_types`: 根と祖先の種類を、初めて現れた順に重複なく返します。promotion gate は、この結果に必要な種類（例: Dataset と Model）が含まれるかで系譜の完全性を確かめます。種類の要件の判断は呼び出し側が行います。
- `provenance_report`: 根から親へ字下げした、人が読める行の並びを返します。種類・fingerprint・規則・盤面の大きさを含み、場所（locator）があれば末尾に付けます。2 回目に現れる成果物は参照だけにします。

## 規則の混在の拒否（#389）

- `check_rules_compatibility`: 集合の中で親と子の `rules_identity`（`standard.v1` の形）が同じ文字列であることを確かめます。Standard と Misère の成果物の混在や、規則の版の違いを拒否します。規則は fingerprint の対象なので、規則が違う成果物は親子で結べません。

## 規則の同一性（RulesetIdentity・#457）

- `rules_identity` は `RulesetIdentity`（勝敗規則と規則の版）の一覧です。単独の成果物は1つ、複数の規則を扱う成果物（FullEngine・ModelPack）は複数を持ちます。
- `ruleset_identity_text` は1つの規則を `<規則>.v<版>` の文字列にします（例: `standard.v1`）。版が0の規則は拒否します。
- `rules_identity_text` は一覧を canonical な文字列にします。同じ規則は1つにまとめ、名前の昇順に並べて `+` で連ねます（例: `misere.v1+standard.v1`）。一覧が空なら空文字列で、記録では `null` になります。fingerprint にはこの文字列を入れるため、並びや重複の違いで fingerprint は変わりません。
- 記録からの読み込みでは、文字列を規則の一覧に戻し、`rules_identity_text` で書き直して元の文字列と一致することを確かめます。版の先頭の0・未知の勝敗規則・正規でない並び・空の要素は拒否します。
- 文字列の形は従来の値と同じです。そのため既存の成果物の fingerprint と記録は変わりません（golden と FullEngine のテストで確かめています）。

## promotion gate の系譜の完全性（#399）

- `missing_lineage_types`: 判定の根の系譜に無い、必要な種類を required の順に返します。
- `require_lineage_types`: 足りない種類が1つでもあれば、種類の名前を含めて拒否します。昇格判定の確認に使います。

## schema の互換性（#400）

- `SchemaSupport` は、読み手が扱える schema の版の範囲（両端を含む）です。
- `plan_schema_migrations` は、何も変えずに、移行が必要な成果物（範囲より古い）と読めない成果物（範囲より新しい）を分けて返します。移行ツールは、この計画を元に新しい成果物を作ります（移行の境界・#400）。
- `check_schema_supported` は、範囲の外の版を拒否します。古い版は読み替えず、移行ツール（`migrate_envelope`）で新しい成果物を作ります。新しい版は、知らない意味を推測せずに拒否します（fail-closed）。
- 移行しても元の成果物は残り、新しい成果物は新しい fingerprint になります。

## 昇格の2相（#398）

`PromotionTransaction` は、チャンピオンの切り替えを2相で行います。

- `prepare`: 判定の系譜が必要な種類を持ち、昇格の対象が判定で評価した候補と一致することを確かめて、準備済み（Prepared）にします。検査が失敗すれば段階は変えません。
- `commit`: 準備済みの時だけ、チャンピオンを候補に切り替えます。チャンピオンを変えるのはこの関数だけです。
- `abort`: 準備済みの時だけ、チャンピオンを変えずに取り消します。
- 段階は Idle → Prepared → Committed か Aborted の一方向だけです。確定や取り消しの後の再利用は拒否します。
- 確定したチャンピオンは `store_champion_atomically` で保存します。 保存が途中で止まった時は `recover_champion_store` が、残った一時ファイルを削除し、確定していた内容を返します。一時ファイルへ書いてから名前を変えるため、途中で止まっても古い内容か新しい内容のどちらかになります。`load_champion` は形式と fingerprint を確かめます。
- 読んだ時点のチャンピオンから更新する時は `compare_and_swap_champion` を使います。保存されている値が読んだ値と違えば、何も書かずに拒否します（古い読み取りによる上書きを防ぐ・#410）。
- 保存先の変更は `ChampionLock` の中で行います。鍵は `<保存先>.lock` を排他的に新規作成して得るため、同時に2つの昇格が保存先を変えることはありません。鍵の破棄で解放します。プロセスが途中で落ちて鍵が残った時は、自動では奪わず、人が確認して消します。

## 世代の鎖（#429）

学習や自己対局の世代は、`check_generation_chain` で次の規則を確かめます。

- 世代は集合に含まれ、重複しません。
- 2 番目以降の世代は、直前の世代を親に持ちます（世代を飛ばさない）。
- どの世代も、自分より後の世代や自分自身を親に持ちません（未来の世代を参照すると、自己教師の循環になるため）。
- 世代の外の成果物（データなど）を親に持つことは許します。

## 不変の登録簿と役割（#397）

`ArtifactRegistry` は、成果物を fingerprint で保持し、役割（champion・candidate など）を fingerprint への別名として持ちます。

- 成果物は登録したら変えません。同じ fingerprint の再登録は何もしません。
- 親は登録済みでなければ拒否します。
- 役割は登録済みの fingerprint だけを指します。切り替えは `set_alias` の1回で、直前の指す先を履歴に残します。
- `rollback_alias` は、役割を1つ前の fingerprint へ戻します。成果物の内容は変えません。
- `set_aliases` は、複数の役割（例: モデルと定石）を1回で切り替えます。どれか1つでも不正なら何も変えません（バンドル昇格・部分的な昇格を起こさない・#398）。
- `retained_fingerprints` は、役割が指す成果物とその系譜を返します。回収の候補を決める時の保持方針（#431）に使います。
- `check_record_environment` は、対局記録が参照する実行環境の fingerprint が、実際に使った環境と一致することを確かめます。未知（空）の記録は一致を確かめられないので拒否します（#402）。
- `resolve_league_references`（`src/kadoka_othello/league_resolution.hpp`）は、過去の対局記録の参加者と metrics の参照を、登録簿の成果物として辿ります。登録の無い参照は、黙って省かず拒否します。登録簿の基盤のヘッダは league に依存しないため、この関数は別のヘッダに置きます。
- `registry_snapshot_text` は、登録簿を保存用の行の並びにします（1 行目は役割の現在の指す先、以降は成果物の記録を親が先の順で）。`load_registry_snapshot` は、各記録を fingerprint で照合して登録し直します。親が欠けた記録や、改ざんされた記録は拒否します。

## 削除の方針（#397・#431）

- `ArtifactRegistry::collect` は、候補のうち保持されないものだけを登録簿から消します。 保持の根には、役割の現在の先に加えて、巻き戻し先（履歴）と `pin` で固定したものを含みます。巻き戻しが必ず成功するように、履歴の先は消しません。役割の先と、その系譜は消しません。
- 候補でない成果物は消しません。
- 保持される成果物を評価した昇格の判定は、根拠として一緒に保持します。残る成果物を評価していない判定は、保持の根にはなりません。
- 消した成果物は `deletion_audit_json` で監査の記録（1 行の JSON・削除の時刻と理由つき）にします。時刻は呼び出し側が渡します（この関数は時計を読みません）。
- 残る成果物が消す成果物を親に持つ時は、何も消さずに拒否します（親の参照を壊さないため）。

## 世代の確定（#410）
- `make_next_generation` は、基の世代を変えずに次の世代の envelope を作ります。基を先頭の親に持ち、設定の fingerprint を新しく入れます。設定が基と同じなら拒否します（同じ内容を別の世代にしないため）。


- `write_generation_atomically` は、成果物のディレクトリを一時のディレクトリ（`<名前>.staging`）へ書いてから、名前を変えて確定します。
- 書き込みが失敗すると、一時のディレクトリを消し、確定した場所は作りません。途中で止まった部分的な世代が、読める場所に現れることはありません。
- 既に確定した世代は上書きしません。
- 世代には `generation.json`（envelope の fingerprint と、各ファイルの sha256）を書けます（`write_generation_manifest`）。`verify_generation_manifest` は、記録と違うファイル・欠けたファイルを拒否します。ファイル名は単純な名前だけを許します（#410）。

## 蒸留の教師の固定（#429）

- `require_teacher_pin` は、蒸留で作った成果物が、教師モデルの fingerprint を親として持つことを確かめます。教師が親に無い時や、別の教師を固定している時は拒否します。教師を黙って差し替えないためです。
- 自己対局は、前の凍結したモデルを親に持つことで許されます（`check_generation_chain`）。

## 保持方針と昇格の対象（#431・#430）

- `protected_artifacts`: 残すと決めた根（チャンピオン・公開中のモデルなど）と、その全祖先を守る集合を返します。親を守るのは、子を残すとその由来を失わないためです。
- `collectable_artifacts`: 守られないものを入力の順に返します。何も削除しません。削除は呼び出し側が判断します。
- `retention_roots`: 保持方針の根です。役割の指す先と、世代の鎖の新しい方から `keep_last` 個を含みます。根の系譜は `protected_artifacts` で守られます。保存期間の既定値（`keep_last` の値）は運用で決めます。
- `check_promotion_target`: 昇格は、判定で評価した候補の fingerprint と完全に一致する成果物だけに許します。チャンピオンや、評価していない版は拒否します。

## 出所の情報（license・source）の保持（#399）

- `ArtifactProvenance` は、作成日時（UTC の RFC3339）・ライセンス・取得元を持ちます。fingerprint の対象ではありません。ライセンスや取得元を書き直しても、内容の同一性は変わりません。
- `validate_provenance` は、日時の形（`YYYY-MM-DDTHH:MM:SSZ`）・長さ（256 文字以下）・制御文字の無さを確かめます。
- `artifact_metadata_json` は、envelope の全項目（schema・種類・fingerprint・3 つの fingerprint・規則・盤面・親の参照）と出所の情報を、1行の JSON（`kadoka.artifact_record.v1`）にします。空の項目は `null` です。
- `parse_artifact_record_json` は、その JSON を読みます。読んだ内容から fingerprint を計算し直して照合するため、内容を書き換えた記録は拒否します。種類の名前が知らないもの、形式が違うもの、知らない項目（記録・親・出所のどこでも）も拒否します（fail-closed）。

## 固定値と移行（#400）

- 固定の入力から作る envelope の fingerprint（`fnv1a64:3a07e24be6eaf56d`）を golden として持ちます。schema の対象の項目・並び・版を変えると、この値が変わり、テストが失敗します。
- 移行（`migrate_envelope`）は元の envelope を変えません。移行後は新しい版・新しい fingerprint で、元を唯一の親に持ちます。

## 再ラベルの手順（#399）

- `make_relabel_recipe_envelope` は、再ラベルの予算（件数・エンジン呼び出し・ノード・時間・候補モード・top_k・終盤の正確計算）とエンジンの設定（seed・rating・search_config）から、種類 `dataset_recipe` の envelope を作ります。
- チェックポイントと計測の設定は含めません。再開や時間の測り方で、ラベルの内容は変わらないためです。
- エンジンの manifest のパスは含めません。エンジンの成果物は親の参照で示します。

## 旧形式からの変換

- 種類の名前（`model`・`book`・`tree` など、`artifact_type_name` が返す snake_case）は `artifact_type_from_name` で種類に戻す。知らない名前は空になり、呼び出し側が拒否する。
- AI package の `artifacts` は、旧来の `type`・`path`・`fingerprint` の JSON 形式を読み書きのまま保ち、読み込み後は `ArtifactRef`（`path` を `locator` に入れる）として扱う。`locator` は fingerprint の対象ではない。
- モデル記録の `model_fingerprint` は `model_artifact_ref` で Model の参照にする。空（未知）なら参照を作らない。

## adapter の対応状況（#457）

| 対象 | 状態 | 内容 |
| --- | --- | --- |
| AI package | 完了 | `artifacts` が `ArtifactRef` を使う。`verify_artifacts` は locator で内容を検証する |
| Model（モデル記録） | 完了 | `model_artifact_ref` で `model_fingerprint` を参照にする |
| ModelRecord（記録の1行） | 完了 | `make_model_record_envelope`。内容の fingerprint を config_fingerprint に入れ、先頭の親にモデルの参照を置く（`doc/model-data.md`）。種類は Dataset |
| Dataset | 完了 | `make_dataset_envelope`。`DatasetProvenance` は親の fingerprint を持たないため、親は呼び出し側が ArtifactRef で渡す。意味のある来歴を `dataset_provenance_fingerprint` で config_fingerprint にまとめ、created_at と license は対象外（`src/kadoka_othello/artifact_adapters.hpp`） |
| Decision（昇格判定） | 完了 | `make_promotion_decision_envelope`。対象は `PromotionDecision`。判定の根拠（結果・理由の順・盤面ごとの指標）を `promotion_decision_fingerprint` に含め、親は評価したモデル（種類 Model）だけ。`AIDecision`（手の判断）は対象外 |
| Book（定石の表） | 完了 | `make_opening_book_envelope`。config_fingerprint に表の fingerprint、規則と盤面は表から。親は呼び出し側が渡す（#399） |
| TrainingRun（simple_learning の学習 run） | 完了 | `make_training_run_envelope`。config_fingerprint は `training_run_fingerprint`（モデル・seed・件数・更新数・trainer の版・run の fingerprint）。親は学習に使った Dataset など（#399） |
| League 対局記録 | 完了 | `make_league_game_envelope`。内容の fingerprint（`league_game_fingerprint`）を config_fingerprint に入れ、親は両参加者と metrics_ref。種類は league_evaluation（`doc/ai-league.md`） |
| Relabel（再ラベルの手順） | 完了 | `make_relabel_recipe_envelope`。種類は dataset_recipe。結果に影響する設定だけを同一性に含める（#399） |
| FullEngine（フルエンジン） | 完了 | `make_full_engine_envelope`。識別名・版・パッケージ・設定・規則と盤面の fingerprint。親に元の AI パッケージを必ず持つ（#399）。宣言は `serialize_full_engine_manifest`・`parse_full_engine_manifest` で往復でき、パッケージとの整合は `require_full_engine_package` で確かめる（#109） |
| ModelPack（モデルパック） | 完了 | `make_model_pack_envelope`。正規の宣言（`serialize_model_pack_manifest`）から fingerprint を作る（#397） |
| League 指標 | 完了 | `LeagueGameRecord::metrics_ref` は共有の `ArtifactRef` を使う。種類は `artifact_type_name` の名前で書き、読み込みで種類と fingerprint の形式を検査する（`LeagueMetricsRef` は削除）（#447・#457） |

## 完了の範囲（#457）

- `RulesetIdentity` の型化（完了: envelope の `rules_identity` は `RulesetIdentity` の一覧にする。canonical な文字列は `rules_identity_text` で作る。詳しくは「規則の同一性」）。
- `LeagueMetricsRef` の `ArtifactRef` への統合（完了）。
- League の対局記録は `make_league_game_envelope` で envelope にする（#447）。
- 上の表の adapter（Dataset・Relabel・Training・Model・Book・FullEngine・ModelPack・League・Decision）は、いずれも envelope を作り、テストで確かめている。

## データの役割と隔離（#383）

- `DataRole` は、学習（training）・調整（tuning）・ベンチマーク（benchmark）・最終検証（final_holdout）を表します。
- `check_role_disjoint` は、役割の違う対局が同じ識別子を共有していないことを確かめます。
- `inherited_role` は、派生の成果物が親の中で最も厳しい役割を引き継ぐことを表します。
- `check_final_holdout_isolated` は、候補の学習・調整に使った対局と最終検証の対局が重ならないことを確かめます。

## 昇格の判定（統合）

- `evaluate_promotion_gate` は、昇格の確認を全部行い、失敗と警告を1つの報告にまとめます。確認は、対象（判定が候補を評価したこと）・系譜（必要な種類が揃うこと）・隔離（最終検証の対局が学習・調整に使われていないこと）・実行環境（fast profile では一致が必要）です。
- 1つの確認が失敗しても、他の確認は続けて行います。報告の `passed` は、失敗が1つも無い時だけ真です。
- `leakage_audit_json` は、役割ごとの件数と、役割の重なりの検査の結果（違反の内容を含む）を1行の監査の記録にします。違反があっても例外にせず、結果として記録します。時刻は呼び出し側が渡します（#383）。

