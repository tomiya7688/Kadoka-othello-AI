# AI Instance Lifecycle

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: AI の1つの実体を、対局の単位で管理し、対局をまたいで状態が漏れないようにする。
- 状態: 段階と対局の境界、対局ごとの token、バッチ内で実体が重複しないことの検査を実装済み（`src/kadoka_othello/ai_instance_lifecycle.hpp`）。永続する学習状態の更新境界と、乱数の再初期化は後続。
- 最終確認日: 2026-12-09

## 段階

- Created → Ready ⇄ InMatch → Released の順にだけ進みます。
- `start_match` は、Created か Ready の時だけ始めます。対局ごとに epoch を1つ進め、対局の seed を記録します。
- `end_match` は、対局を終えて Ready に戻します。seed を消します。
- `release` は、対局中は拒否します。先に `end_match` が必要です。解放の後は使えません。

## token

- 対局中だけ `issue_token` で、実体の識別名と epoch を持つ token を作れます。
- `require_current` は、token が今の対局のものかを確かめます。前の対局の token は、次の対局では無効です。別の実体の token も拒否します。

## 後続

- 内部状態の対局ごとの再初期化の規約（乱数は対局ごとの流れを `match_rng` で持つ）。
- 永続する学習状態（Slime・Tree）の更新の境界（#410 と整合させる）。

## バッチの隔離（#409）

- `check_batch_isolation` は、バッチの中の AI の実体の識別名が空でなく、重複しないことを確かめます。
- 同じ実体を2つの対局に使うと、状態が対局の間で漏れます。そのバッチは拒否します。

## 対局の乱数（#409）

- `match_rng` は、対局の seed・実体の識別名・epoch を文脈にして乱数の流れを作ります（`seed_context` の導出を使う）。
- 同じ対局の中では何度作っても同じ流れです。次の対局では epoch が進むので、同じ seed でも別の流れになります。
- 対局の外では作れません。

## パッケージから対局の実体を作る（#444）

- `AIMatchFactory` は、AI パッケージの不変の識別情報（識別名と fingerprint）を持ちます。パッケージ自体は状態を持ちません。
- `begin_match` は、対局番号つきの一意な識別名の実体を作り、対局を始めます。実体の状態は、その対局の間だけ有効です。
- 同じパッケージでも、対局ごとに別の実体になり、前の対局の token は使えません。

