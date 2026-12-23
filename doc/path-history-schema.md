# 経路（PathHistory）の schema・pass と手数の意味・直列化（#249）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 経路（着手と pass の列）を、盤面の大きさに依らず同じ形で持ち、版付きの文字列に書き出して読み戻せるようにする。同じ最終局面でも経路が違えば区別できるようにする。
- 状態: 実装済み（`src/simple_learning/path_history.{hpp,cpp}`）。テスト `kadoka_simple_learning_path_history_tests`（合成の局面のみ。盤面の一辺は 4・6・8・10）。学習データ・artifact・学習 CLI への接続は未対応。
- 親: [転置局面 consistency と State / Path 分離 head（#137）](path-state-separation.md)。関連: [Simple Learning 10x10 軽量モデル（mlp10）](simple-learning.md)、[局面の同一性](position-identity.md)。
- 最終確認日: 2026-12-23

## 目的と範囲

- 対象: 経路の schema（`PathHistoryRecord`）、pass と手数の意味、版付きの直列化と読み戻し、経路の同一性（route identity）の hook。
- 対象外: `encode_state_input` の経路の特徴（#137 の 4 次元）の変更、学習への配線、artifact の形式変更。既存の `PathHistory`（policy 添字の `std::vector<size_t>`）は変えない。

## schema

| フィールド | 内容 |
| --- | --- |
| `board_size` | 盤面の一辺。偶数で 4 以上 32 以下（`is_valid_board_size`） |
| `root_side` | 経路の最初の手番（添字 0 を指す側） |
| `steps` | 着手順の列。各 step は `pass`（真偽）と `position`（行・列） |

- 既存の `PathHistory` は policy 添字（pass は `kPassIndex = 100`）で 10x10 専用だった。新しい schema は座標で持つので、盤面の一辺が違っても同じ形で扱える。
- 各 step の座標は、着手では盤面の内側、pass では `{0, 0}` に揃える。

## pass と手数の意味

- 手番は交互。添字 `i` の手は、`i` が偶数なら `root_side`、奇数なら相手が指す。pass も 1 手として数え、交互の規則に含める。
- 手数（ply）は `steps` の長さ（pass を含む）。pass の数は `path_pass_count` で別に求める。
- pass は「その側に合法手が無い」ことを表す明示の手。`replay_path_history` は、着手が合法（`is_legal_move`）かと、pass の時に合法手が無い（`has_legal_move` が false）かを確かめる。違えば例外にする。

## 直列化（版付き）

- 形式: `{"schema":"kadoka.simple_learning.path_history.v1","board_size":8,"root_side":"black","steps":[{"player":"black","pass":false,"row":2,"col":3},{"player":"white","pass":true}]}`
- 版は `kPathHistorySchemaV1`。`parse_path_history` は別の版を拒否する。
- 各 step の `player` は手番の検査に使う。書かれた手番が `step_player` と違えば拒否する（交互でない経路を読まない）。
- 同じ経路なら必ず同じ文字列になる。`parse(serialize(r)) == r` が成り立つ（pass を含む）。

## 経路の見方と同一性（route identity）

- 見方（`RouteIdentityOptions`）は 2 種類。`kFull` は全手、`kLastN` は直近 N 手（pass を含む）。N が経路の手数以上なら全手と同じ。
- `route_identity` は、盤面の一辺・根の手番・見方の手の列を、リトルエンディアンの FNV-1a（64 bit）で求める。盤面の内容は入れない。
- 同じ最終局面でも、全手の見方では経路が違えば値が違う。直近 N 手の見方では、N 手より前の違いは値に入らない（見方の定義どおり）。
- hook: `RouteIdentityHook`（`std::function`）。`make_route_identity_hook` は見方を値で持つ関数を返すので、呼び出し元の変数を変えても hook の結果は変わらない。
- 安定性: 固定の入力に対する値はテストで固定している（バイト順かハッシュ規則が変わると失敗する）。

## 検証（テスト）

- 空の経路（empty history）: 4・6・8・10 の各盤面で、手数 0 のまま検査と round-trip が通る。
- pass の round-trip: pass を含む経路が `serialize → parse` で同じになる。再度書き出しても同じ文字列になる。
- pass の意味: 白だけが打てる 4x4 の局面で、黒の pass は通り、白の着手は通る。合法手がある側の pass と、非合法な着手は拒否される。
- 合法手だけで進めた合成の対局（4・6・8・10）: 途中の pass を含む経路を読み戻し、指し直すと同じ最終局面になる。
- 同じ盤面・違う経路: 4x4 で深さ 6 までの全経路を列挙し、同じ最終局面に至る異なる 2 経路を探す。経路（schema・文字列・route identity）は区別される。
- 見方: 直近 2 手だけが同じ経路は、全手の同一性は違い、直近 2 手の同一性は同じ。
- 不正な入力（盤面の一辺・座標の範囲・pass の座標・版・手番の交互・フィールド欠落）は `std::invalid_argument`。

## 未対応と残り

- `encode_state_input` の history-aware 表現は、引き続き #137 の 4 次元の経路特徴を使う。この schema の全体・直近 N 手を入力に使う接続は未実施。
- 学習例（`PathExample`）の生成元（棋譜や教師からの経路）への接続、artifact・学習 CLI への配線は未実施。
- 盤面の一辺 4・6・8・10 でテストしている。32 までの全値の検査は行っていない。
