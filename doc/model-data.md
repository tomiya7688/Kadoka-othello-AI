# Kadoka Model Record v2

## 要約

`ModelRecord` は AI 開発・Dataset 変換用の中立な1局面の記録です。Core の状態契約ではありません。v2 では、勝敗規則（variant）、AI の判断結果（decision）、スコアの意味（semantic・perspective・scale）、モデルとコードと設定の同一性（fingerprint）を加えました（#446）。書き出しは常に v2 です。v1 の記録は読み取り時に v2 へ移行します。

- 判断が Pass・Error のとき、手（`selected_move`）を捏造しません。
- 候補の評価は `ScoreValue` で型付きに持ちます。
- 同一性は内容の fingerprint で判定します。場所（locator）は持ちません。

## 目的

`ModelRecord` は AI development tool / dataset converter 用の internal neutral record です。Game Core の state contract ではありません。Core の入力は `kadoka.core_state.v1` です。

## v2 の項目

| 項目 | 型 | 意味 |
| --- | --- | --- |
| `format_version` | 文字列 | 書き出しは `kadoka.model_record.v2` |
| `model_id` / `game_id` | 文字列 | モデルと対局の識別名 |
| `ply` | 整数 | 手数。pass を含み、Game Record と同じ数え方（`Game::ply()`。下の「ply の数え方」を参照） |
| `board_size` / `player` / `board` | 整数・文字列 | 盤面の一辺、手番、盤面 |
| `ruleset` | オブジェクト | `game_variant`（`Standard` / `Misere`）と `rules_version` |
| `legal_moves` | 配列 | 手番の合法手（盤面から導く派生情報） |
| `decision` | オブジェクト | AI の判断結果。下の「判断結果」を参照 |
| `candidates` | 配列 | 候補。`move`・`value`・`policy`・`q` を持つ |
| `identity` | オブジェクト | モデル・コード・設定・特徴量の fingerprint と入力契約 |
| `diagnostics_schema_version` | 整数 | 診断の形式の版 |
| `diagnostics` | オブジェクト | 診断の key/value。未知の key もそのまま保持する |

`legal_moves` は Creator / Dataset 側で盤面から導く analysis field であり、Core API の入力ではありません。

## 盤面の表現

JSONL codec は整数を使います。

- `0`: 空
- `1`: 黒
- `2`: 白

internal representation を JSON に固定しません。

## 判断結果（decision）

`decision` は `kind` で種類を表します。種類ごとに持つ項目が決まります。

```json
{"kind":"Move","move":{"row":2,"col":3}}
{"kind":"Pass"}
{"kind":"Error","error":{"code":"model_unavailable","message":"model missing"}}
{"kind":"Timeout"}
{"kind":"Cancelled"}
```

- `Move` だけが `move` を持ちます。
- `Pass` は手を持ちません。手を捏造しません。
- `Error` は安定した `code` を持ちます。
- 書き出しと読み取りの両方で `validate_ai_decision` の不変条件を検査します。

## スコア（candidates）

各候補は次の形です。

```json
{
  "move": {"row": 2, "col": 3},
  "value": {"value": 0.25, "semantic": "Value", "perspective": "Black", "certainty": "Estimated", "scale_id": "ai.candidate.unspecified.v1"},
  "policy": 0.5,
  "q": null
}
```

- `value` と `q` は `ScoreValue`（[doc/score-value.md](score-value.md)）です。`semantic`・`perspective`・`certainty`・`scale_id` を持ちます。
- `policy` は 0 以上 1 以下の確率です。
- `q` を持たない候補は `null` です。
- 値は `make_model_record` で `candidate_value_score` と `candidate_q_score` から作ります。

## 同一性（identity）

```json
{
  "model_fingerprint": "fnv1a64:0123456789abcdef",
  "code_fingerprint": null,
  "config_fingerprint": null,
  "feature_fingerprint": null,
  "input_contract": "kadoka.core_state.v1",
  "move_encoding": "kadoka.move.row_col.v1"
}
```

- fingerprint の形式は `fnv1a64:<16桁>` です（[doc/artifact-envelope.md](artifact-envelope.md) の fingerprint と同じ）。
- 不明な fingerprint は `null` で書きます。空文字は書きません。
- fingerprint は同一性の判定だけに使います。一致しない時は別の成果物として扱います。
- `move_encoding` は手の表現の版です。現在は行と列の組（row/col）です。
- `input_contract` は盤面を読む契約です。現在は `kadoka.core_state.v1` です。

## 内容の fingerprint と envelope（#446・#457）

記録の同一性は、2 段で決めます。

1. `model_record_fingerprint` が、記録の意味のある内容から fingerprint を作ります。
   - 含むもの: `model_id`・`game_id`・`ply`・盤面の大きさと手番・盤面・規則（`ruleset`）・合法手・判断結果（種類と手、Pass・Error は種類だけ）・候補（手・型付きの value と Q・方策）・モデル／特徴量の fingerprint と入力契約・手の表現。
   - 候補と合法手は並べ替えてから書きます。書き出し順に依りません。
   - 含まないもの: `format_version`（v2 の検査だけに使う）・診断（`diagnostics`）・`code_fingerprint`（envelope の欄に置く）。
2. `make_model_record_envelope` が、その fingerprint を `config_fingerprint` に入れた ArtifactEnvelope を作ります。
   - 種類は `dataset`（記録は Dataset の1行として扱う）。`rules_identity` は `standard.v1` の形。`board_size` は記録の盤面の一辺。
   - 親は先頭にモデルの参照（種類 `model`）を置きます。モデルが未知（`model_fingerprint` が空）の時は置きません。
   - 呼び出し側の親（記録を含む Dataset など）を後ろに続けます。同じモデルを重ねて渡すと、`validate_envelope` が拒否します。

判断を決める理由は次のとおりです。

- 診断は表示用で、判断の意味を変えないため、同一性に含めません。
- 候補の並びは、評価の順ではなく内容で比べるため、並べ替えてから含めます。
- 未知のモデルを既知として扱わないため、親の参照は作りません。

## Dataset 内の規則（#389）

同じ Dataset に入れる ModelRecord は、全て同じ規則（勝敗規則と版）でなければなりません。`check_records_share_ruleset` は、違う規則の記録が1つでもあれば拒否します。空の集合は拒否しません。

## 学習の1例への変換（#389）

`record_to_training_example` は、ModelRecord を simple_learning の学習の1例にします。

- 記録の規則（variant と版）が、学習で期待する規則と一致しない記録は拒否します。Standard と Misère を1つの学習に混ぜないためです。結果の例は、規則を `ruleset` に保持します。
- 盤面は 10x10 だけを扱います（simple_learning の入力の大きさに合わせる）。
- Move は、その手が合法性マスクにある時だけ学習の正解にします。Pass は Pass の添字（100）にします。Error・Timeout・Cancelled は正解にしません。

## Pass の扱い

`ply` は pass を含みます。判断が Pass のとき、記録は `decision` の `kind` だけで Pass を表します。`selected_move` は v2 にありません。読み直しても手は生成されません。

### ply の数え方（#47）

`ply` は `Game::ply()` と同じ値です。次のように数えます。

- 合法な手（accepted move）: `ply` が1増える。
- pass: `ply` が1増える。
- 違法な手（illegal）: `ply` は増えない。

Game Record v1 の BoardState も同じ数え方です。そのため、`game_id + ply` で ModelRecord・Confidence sample・Relabel record を Game Record の BoardState と結びつけられます。

テスト（`kadoka_model_record_tests`）では、pass を含む対局で各手番の ModelRecord を作り、同じ `game_id + ply` の Confidence sample と Relabel 入力（`check_relabel_input` が通ること）が Game Record の BoardState と一致することを確かめます。ply がずれた Relabel 入力は拒否されます。

`ply` の値は `Game::history()` の件数ではありません。`history()` は合法な手だけを保存するので、最初の pass より後で値が1以上小さくなっていました。

読み込み互換: `ply` は v2 の整数のままで、項目の形式は変えていません。読み取り側は保存された `ply` をそのまま使います。修正前に書かれた記録は pass の位置を持たないため、読み取り時に補正しません。必要なら Game Record から再生成してください。

## codec

標準の codec は `kadoka.jsonl.v2` です。1 `ModelRecord` を 1 行に書きます。

書き出しの前に次を検査し、違反があれば書きません。

- 判断結果が種類ごとの不変条件を満たすこと
- 盤面の要素数が `board_size` の二乗と一致すること
- 候補の `value`・`q` のスコアが `validate_score` を満たすこと
- `policy` が 0 以上 1 以下の確率であること
- 空でない fingerprint が形式を満たすこと

## v1 からの移行

`parse_model_record` は v1 と v2 の両方を読みます。v1 の記録は次のように v2 へ移行します。

| v1 | v2 |
| --- | --- |
| 規則の情報なし | `ruleset` は `Standard`・`rules_version` 1 |
| `selected_move` が `legal_moves` に含まれる | `decision` は `Move` |
| `selected_move` が `legal_moves` に含まれない | `decision` は `Pass` |
| 候補の `value`（数値） | `Heuristic`・`SideToMove`・`Estimated`・`ai.candidate.unspecified.v1` の `ScoreValue` |
| 候補の `q`（数値） | `Q`・`SideToMove`・`Estimated`・`ai.candidate.unspecified.v1` の `ScoreValue` |
| 同一性の情報なし | `identity` の fingerprint は空（`null`）、入力契約は `kadoka.core_state.v1` |
| 診断の版なし | `diagnostics_schema_version` は 1 |

v1 は Pass を `selected_move` が `0,0` の手として書いていました。Pass の局面では手番側に合法手が無いため、`legal_moves` が空になります。移行では `selected_move` が合法手に含まれるかで判定するので、この Pass は正しく Pass になります。v1 の記録からは variant や候補の正確な意味を復元できないため、移行後も既定値のままです。

移行は読み取り時だけに行います。v1 の記録を書き換えることはしません。

## 版の上げ方

- `format_version` の版は、項目の意味が変わる時に上げます。
- v2 の書き出しは変えません。v3 へ上げる時は、v2 から v3 への移行を `parse_model_record` に加えます。
- 既存の記録は読み取り側で移行するため、一括の変換を必須にしません。

## 他 format

serialization は `IModelDataCodec` で internal record から分離します。

候補:

- CSV/TSV
- compact binary
- MessagePack / CBOR
- NumPy training data
- PyTorch tensor
- external Othello dataset
- legacy Kadoka format

converter は原則 external format -> `ModelRecord` -> requested codec の順で処理します。mapping の詳細は [doc/data-conversion.md](data-conversion.md) を参照してください。

## 関連

- [doc/score-value.md](score-value.md): `ScoreValue`・`ScoreSemantic`・`ScorePerspective`
- [doc/artifact-envelope.md](artifact-envelope.md): artifact の fingerprint
- [doc/ai-protocol.md](ai-protocol.md): `AIInspection` と判断結果の契約
- [doc/data-conversion.md](data-conversion.md): format の変換 mapping
