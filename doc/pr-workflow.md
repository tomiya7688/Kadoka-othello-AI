# PR workflow（自動commitの範囲）

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: `pull_request.bat` が、作業ツリーにある未レビューの変更を無条件に commit して push しないための規則と操作手順を定める。
- 状態: 実装済み（Issue #30）。`--include` で明示した対象だけを commit し、対象外の変更があれば停止する。
- 最終確認日: 2026-12-23
- 関連文書: [Build](build.md)、[設計書の目次](README.md)

## 適用範囲と対象外

- 適用: `pull_request.bat`（`finish_pr.bat` から呼ばれる）と、その本体 `tools/pull_request.py`。
- 対象外: Issue の作成（`next_issue.bat`）、GitHub 側の PR 設定、CI の内容。

## 規則

1. 自動で `git add -A` や作業ツリー全体の stage をしない。
2. 作業ツリーに変更（追跡済みの変更・未追跡ファイル・既に stage 済みの変更）がある時、各パスは `--include PATH` で明示されていなければならない。
3. 明示されていない変更が1つでもあれば、commit・push・PR 作成の前に停止する。停止時は対象外のパスを一覧にする。
4. `--include` はファイルまたはディレクトリを指定できる。ディレクトリは配下の全パスを対象にする（`tools` は `tools/a.py` を含み、`toolsx/` は含まない）。
5. 既存の commit だけがある時（作業ツリーが clean）は、その commit を使う。
6. 対象の commit は、表示された対象ファイル一覧を確認してから作られる。push 前に、commit 対象と `main...HEAD` の PR diff のファイル一覧を表示する。

## 操作手順

1. 変更を確認する: `git status --short`
2. 判定だけを行う（commit・push・PR 作成をしない）: `python tools\pull_request.py --dry-run --include <PATH> ...`
3. 対象外の変更が無いことを確かめてから実行する: `pull_request.bat --include <PATH> ...`
4. 対象外の変更が見つかった時は、そのパスを `--include` に加えるか、commit せずに退避・削除してから再実行する。

`--dry-run` は build を行わず、何も stage しない。`main` 上で実行した時は、`git switch -c` も行わない。

## 判断記録

- 2026-12-23: 「作業ツリー全体を stage する」方式をやめ、明示した対象だけを stage する方式にした。理由: 未レビューの変更・個人データ・生成物が Issue の branch に混入し、push されるため。
- 却下案: 対象外があれば警告だけ出して続行する方式。理由: 警告を読み飛ばすと同じ混入が起きるため。
- 却下案: `--all` のような一括許可の指定。理由: Issue の完了条件「無条件に全体を stage しない」に反するため。

## 検証

- 単体検査: `python3 -m unittest tools/test_pull_request.py`（解釈・対象の一致判定・一時リポジトリでの dry-run）。
- 文書検査: `python3 tools/check_docs.py` と `python3 tools/check_links.py doc/*.md`。
