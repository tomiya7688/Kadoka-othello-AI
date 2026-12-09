# AI Instance Lifecycle

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: AI の1つの実体を、対局の単位で管理し、対局をまたいで状態が漏れないようにする。
- 状態: 段階と対局の境界、対局ごとの token を実装済み（`src/kadoka_othello/ai_instance_lifecycle.hpp`）。League のバッチでの隔離と、永続する学習状態の更新境界は後続。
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

- League のバッチで、実体同士が状態を共有しないことの検査（#409・#49 と整合させる）。
- 乱数や内部状態の対局ごとの再初期化の規約（現在は seed を記録するだけ）。
- 永続する学習状態（Slime・Tree）の更新の境界（#410 と整合させる）。
